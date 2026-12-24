#include "uwupch.h"
#include "ScriptSystem.h"
#include "ScriptModule.h"
#include "Engine/ECS/Components.h"
#include "Engine/ECS/SceneSerializer.h"
#include "Engine/Input/InputManager.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Physics/PhysicsSystem.h"
#include "Engine/Profiling.h"

namespace UwU_Engine
{
    using namespace Scripting;
    namespace fs = std::filesystem;

    namespace
    {
        struct Prepared
        {
            std::map<std::string, std::string> sources;
            std::string readError;
            std::string error;
            bool unchanged = false;
        };

        void Prepare(const fs::path& root, Prepared& result, const Prepared* previous)
        {
            UWU_PROFILE_ZONE("Lua reload prepare");
            try
            {
                const auto directory = root / "Scripts";
                if (fs::exists(directory))
                {
                    for (const auto& item : fs::recursive_directory_iterator(directory))
                    {
                        if (!item.is_regular_file() || item.path().extension() != ".lua") continue;
                        const auto path = item.path().lexically_relative(root).generic_string();
                        std::ifstream file(item.path(), std::ios::binary);
                        if (!file) throw std::runtime_error("cannot open " + path);
                        std::string source(std::istreambuf_iterator<char>(file), {});
                        result.sources.emplace(path, std::move(source));
                    }
                }
            }
            catch (const std::exception& e) { result.readError = e.what(); }
            result.unchanged = previous && result.sources == previous->sources && result.readError == previous->readError;
            if (result.unchanged || !result.readError.empty()) return;
            try
            {
                sol::state compiler;
                for (const auto& [path, source] : result.sources)
                {
                    auto chunk = compiler.load(source, "@" + path, sol::load_mode::text);
                    if (!chunk.valid()) throw std::runtime_error(chunk.get<sol::error>().what());
                }
            }
            catch (const std::exception& e) { result.error = e.what(); }
        }

        sol::table WriteVector(sol::state& lua, const Vector3& value)
        {
            return lua.create_table_with("x", value.x, "y", value.y, "z", value.z);
        }

        Vector3 ReadVector(sol::table value)
        {
            Vector3 p{value.get<float>("x"), value.get<float>("y"), value.get<float>("z")};
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                throw std::runtime_error("expected a finite x, y, z vector");
            return p;
        }

        void RemoveEntity(World& world, EntityId id)
        {
            if (auto* h = world.GetComponent<HierarchyComponent>(id))
            {
                if (auto* parent = world.GetComponent<HierarchyComponent>(h->parent)) std::erase(parent->children, id);
                for (auto child : h->children)
                    if (auto* link = world.GetComponent<HierarchyComponent>(child)) link->parent = kInvalidEntity;
            }
            world.DestroyEntity(id);
        }
    }

    struct ScriptSystem::Impl
    {
        struct Spawn { EntityId id; SceneAsset prefab; Vector3 position; };
        fs::path root;
        std::wstring shader;
        std::unique_ptr<Runtime> active;
        World* world = nullptr;
        AudioSystem* audio = nullptr;
        const InputManager* input = nullptr;
        const PhysicsSystem* physics = nullptr;
        uint64_t generation = 1;
        std::unordered_set<EntityId> spawned;
        std::vector<Spawn> spawns;
        std::vector<EntityId> removals;
        std::string status, gameText;

        // The job owns only its result and a root path. Replacing this pointer invalidates
        // the old request, even if that job finishes after a scene change or shutdown.
        std::shared_ptr<Prepared> pending;
        std::shared_ptr<const Prepared> lastRead;
        std::chrono::steady_clock::time_point nextPoll;
        JobSystem::Handle job;
        bool preserve = true;

        void QueueReload(JobSystem* jobs, bool preserveState, bool automatic)
        {
            preserve = preserveState;
            pending = std::make_shared<Prepared>();
            nextPoll = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            if (!automatic) status = "Preparing " + (root / "Scripts").string();
            auto task = [dir = root, result = pending, previous = automatic ? lastRead : nullptr] {
                Prepare(dir, *result, previous.get());
            };
            if (jobs) job = jobs->Submit(std::move(task));
            else { job.reset(); task(); }
        }

        bool Alive(Handle handle) const
        {
            return world && generation == handle.generation && world->IsAlive(handle.id);
        }

        PlayerControllerComponent* Controller(Handle h) const
        {
            if (!Alive(h) || !world->HasComponent<TransformComponent>(h.id)) return nullptr;
            const auto* body = world->GetComponent<RigidbodyComponent>(h.id);
            return body && !body->isStatic ? world->GetComponent<PlayerControllerComponent>(h.id) : nullptr;
        }

        void Bind(Runtime& runtime)
        {
            auto& ctx = runtime.context;
            ctx.set_function("is_alive", [this](Handle h) { return Alive(h); });
            ctx.set_function("play_audio", [this](Handle h) -> AudioHandle {
                return audio && Alive(h) ? audio->Play(h.id) : 0;
            });
            ctx.set_function("stop_audio", [this](AudioHandle handle) {
                return audio && audio->Stop(handle);
            });
            ctx.set_function("play_one_shot", [this](const std::string& clip, sol::table position,
                sol::optional<bool> duck) -> AudioHandle {
                if (!audio || !world) return 0;
                AudioPlayParams p;
                p.clip = clip;
                p.duck = duck.value_or(false);
                p.priority = p.duck ? 100 : 80;
                return audio->PlayOneShot(p, ReadVector(position));
            });
            ctx.set_function("set_bus_volume", [this](const std::string& bus, float gain) {
                if (!audio || !(gain >= 0 && gain <= 1) || (bus != "Music" && bus != "SFX"))
                    throw std::runtime_error("expected Music or SFX and volume in [0,1]");
                audio->SetBusVolume(bus == "Music" ? AudioBus::Music : AudioBus::SFX, gain);
            });
            ctx.set_function("get_position", [this](Handle h) -> sol::object {
                auto& lua = active->lua;
                auto* t = Alive(h) ? world->GetComponent<TransformComponent>(h.id) : nullptr;
                if (!t) return sol::make_object(lua, sol::nil);
                return WriteVector(lua, t->position);
            });
            ctx.set_function("set_position", [this](Handle h, sol::table position) {
                auto* t = Alive(h) ? world->GetComponent<TransformComponent>(h.id) : nullptr;
                if (!t) return false;
                auto p = ReadVector(position);
                t->x = p.x; t->y = p.y; t->z = p.z;
                return true;
            });
            ctx.set_function("get_rotation", [this](Handle h) -> sol::object {
                auto& lua = active->lua;
                const auto* t = Alive(h) ? world->GetComponent<TransformComponent>(h.id) : nullptr;
                if (!t) return sol::make_object(lua, sol::nil);
                return WriteVector(lua, t->rotation);
            });
            ctx.set_function("set_rotation", [this](Handle h, sol::table rotation) {
                auto* t = Alive(h) ? world->GetComponent<TransformComponent>(h.id) : nullptr;
                if (!t) return false;
                t->rotation = ReadVector(rotation);
                return true;
            });
            ctx.set_function("add_velocity", [this](Handle h, sol::table delta) {
                auto* body = Alive(h) ? world->GetComponent<RigidbodyComponent>(h.id) : nullptr;
                if (!body || body->isStatic) return false;
                body->velocity += ReadVector(delta);
                return true;
            });
            ctx.set_function("get_sphere_radius", [this](Handle h) {
                if (!Alive(h)) return 0.f;
                const auto* t = world->GetComponent<TransformComponent>(h.id);
                const auto* c = world->GetComponent<ColliderComponent>(h.id);
                return t && c && c->type == ColliderType::Sphere ? PhysicsSystem::ComputeWorldSphereRadius(*t, *c) : 0.f;
            });
            ctx.set_function("move", [this](Handle h, double x, double z) {
                auto* controller = Controller(h);
                if (!controller) return false;
                const double length = std::hypot(x, z);
                if (!std::isfinite(length)) throw std::runtime_error("invalid move direction");
                const double scale = (std::max)(1.0, length);
                controller->moveInput = { static_cast<float>(x / scale), 0.f, static_cast<float>(z / scale) };
                return true;
            });
            ctx.set_function("is_grounded", [this](Handle h) {
                return Alive(h) && physics && physics->IsGrounded(h.id);
            });
            ctx.set_function("jump", [this](Handle h) {
                auto* controller = Controller(h);
                if (!controller || controller->jumpRequested || !physics || !physics->IsGrounded(h.id))
                    return false;
                controller->jumpRequested = true;
                return true;
            });
            ctx.set_function("mouse_delta", [this]() {
                return std::make_tuple(input ? input->GetLookDeltaX() : 0.f,
                                       input ? input->GetLookDeltaY() : 0.f);
            });
            ctx.set_function("input_down", [this](const std::string& action) {
                return input && input->IsActionDown(action);
            });
            ctx.set_function("input_pressed", [this](const std::string& action) {
                return input && input->IsActionPressed(action);
            });
            ctx.set_function("find_nearby", [this](sol::table origin, double radius, const std::string& tag) {
                const auto p = ReadVector(origin);
                if (!(radius >= 0) || !std::isfinite(radius)) throw std::runtime_error("invalid query radius");
                std::vector<std::pair<double, EntityId>> hits;
                world->ForEach<TagComponent, TransformComponent>([&](EntityId id, const TagComponent& t, const TransformComponent& pos) {
                    if (t.name != tag) return;
                    const double x = pos.x - p.x, y = pos.y - p.y, z = pos.z - p.z;
                    const double distance = x*x + y*y + z*z;
                    if (distance <= radius*radius) hits.emplace_back(distance, id);
                });
                std::sort(hits.begin(), hits.end());
                auto list = active->lua.create_table();
                for (const auto& hit : hits) list.add(Handle{hit.second, generation});
                return list;
            });
            ctx.set_function("spawn_prefab", [this](const std::string& name, sol::table position) -> sol::object {
                const auto p = ReadVector(position);
                try
                {
                    fs::path path(name);
                    if (path.empty() || path.has_root_path() || *path.begin() != "Prefabs"
                        || path.lexically_normal() != path || path.extension() != ".json")
                        throw std::runtime_error("expected Prefabs/*.json");
                    std::optional<ScriptComponent> script;
                    auto prefab = SceneSerializer::ReadPrefab(root / path, script);
                    if (script) active->Validate(*script);
                    const auto id = world->ReserveEntity();
                    spawns.push_back({id, std::move(prefab), p});
                    return sol::make_object(active->lua, Handle{id, generation});
                }
                catch (const std::exception& e)
                {
                    UWU_ENGINE_ERROR("[Lua] prefab '{}': {}", name, e.what());
                    return sol::make_object(active->lua, sol::nil);
                }
            });
            ctx.set_function("destroy", [this](Handle h) {
                const bool reserved = h.generation == generation && std::any_of(spawns.begin(), spawns.end(),
                    [&](const Spawn& s) { return s.id == h.id; });
                if (!Alive(h) && !reserved) return false;
                removals.push_back(h.id);
                return true;
            });
            ctx.set_function("set_text", [this](const std::string& text) { gameText = text; });
        }

        void Flush()
        {
            for (const auto& s : spawns)
            {
                SceneSerializer::ApplyPrefab(*world, s.id, s.prefab, shader);
                auto& t = *world->GetComponent<TransformComponent>(s.id);
                t.x = s.position.x; t.y = s.position.y; t.z = s.position.z;
                spawned.insert(s.id);
            }
            for (auto id : removals)
            {
                RemoveEntity(*world, id);
                spawned.erase(id);
            }
        }

        void Tick(EntityId id, const ScriptComponent& script, float dt)
        {
            auto [it, added] = active->instances.try_emplace(id);
            auto& instance = it->second;
            if (instance.disabled) return;
            try
            {
                if (added) instance = active->MakeInstance(script, {id, generation});
                auto& module = active->modules.at(instance.module);
                auto result = instance.started ? module.update(active->context, instance.self, dt)
                    : module.start(active->context, instance.self);
                if (!result.valid()) throw std::runtime_error(result.get<sol::error>().what());
                instance.started = true;
                Flush();
            }
            catch (const std::exception& e)
            {
                instance.disabled = true;
                UWU_ENGINE_ERROR("[Lua] {} entity {} disabled: {}", script.module, id, e.what());
            }
            spawns.clear();
            removals.clear();
        }

        void Publish(World* scene)
        {
            UWU_PROFILE_ZONE("Lua reload apply");
            auto result = std::move(pending);
            job.reset();
            if (result->unchanged) return;
            lastRead = result;
            std::string path;
            try
            {
                if (!result->readError.empty()) throw std::runtime_error(result->readError);
                if (!result->error.empty()) throw std::runtime_error(result->error);
                auto candidate = std::make_unique<Runtime>();
                for (const auto& [name, source] : result->sources)
                {
                    path = name;
                    candidate->Load(name, source);
                }
                Bind(*candidate);
                if (scene) scene->ForEach<ScriptComponent>([&](EntityId id, const ScriptComponent& script) {
                    path = script.module;
                    if (world && !preserve && spawned.contains(id)) return;
                    candidate->Validate(script);
                    if (!world || !preserve) return;
                    const auto old = active->instances.find(id);
                    if (old == active->instances.end()) return;
                    auto next = candidate->MakeInstance(script, {id, generation});
                    if (old->second.module == script.module)
                        candidate->Migrate(next, old->second, active->modules.at(script.module));
                    candidate->instances.emplace(id, std::move(next));
                });
                if (world && !preserve)
                {
                    UWU_ENGINE_INFO("[Lua] restart: removing {} spawned entities", spawned.size());
                    for (auto id : spawned) RemoveEntity(*world, id);
                    spawned.clear();
                    ++generation;
                    gameText.clear();
                }
                active.swap(candidate);
                status = std::format("Loaded {} modules from {}", active->modules.size(), (root / "Scripts").string());
                UWU_ENGINE_INFO("[Lua] {}", status);
            }
            catch (const std::exception& e)
            {
                status = std::format("Reload failed in {} ({}): {}", (root / "Scripts").string(), path, e.what());
                UWU_ENGINE_ERROR("[Lua] {}", status);
            }
        }
    };

    ScriptSystem::ScriptSystem() = default;
    ScriptSystem::~ScriptSystem() = default;

    void ScriptSystem::Initialize(const fs::path& root, const std::wstring& shader, AudioSystem* audio)
    {
        m_impl = std::make_unique<Impl>();
        m_impl->audio = audio;
        m_impl->root = fs::absolute(root).lexically_normal();
        m_impl->shader = shader;
        m_impl->active = std::make_unique<Runtime>();
        RequestReload(nullptr);
        m_impl->Publish(nullptr);
    }

    void ScriptSystem::CancelReload()
    {
        if (m_impl->pending) m_impl->status = "Reload cancelled";
        m_impl->pending.reset();
        m_impl->job.reset();
    }

    void ScriptSystem::Shutdown() { m_impl.reset(); }

    void ScriptSystem::EndPlay()
    {
        CancelReload();
        m_impl->active->instances.clear();
        m_impl->spawned.clear();
        m_impl->gameText.clear();
        m_impl->world = nullptr;
        ++m_impl->generation;
    }

    bool ScriptSystem::ValidateScene(const SceneAsset& scene, std::string* error) const
    {
        try
        {
            for (const auto& script : SceneSerializer::Scripts(scene)) m_impl->active->Validate(script);
            return true;
        }
        catch (const std::exception& e)
        {
            if (error) *error = e.what();
            else UWU_ENGINE_ERROR("[Lua] Invalid scene behavior: {}", e.what());
            return false;
        }
    }

    void ScriptSystem::BeginPlay(World& world)
    {
        m_impl->world = &world;
    }

    void ScriptSystem::Update(World& world, const InputManager* input, float dt, const PhysicsSystem* physics)
    {
        UWU_PROFILE_ZONE("Lua tick");
        if (m_impl->world != &world) return;
        // Movement is sampled each frame and held across any intervening physics steps.
        world.ForEach<PlayerControllerComponent>([](EntityId, PlayerControllerComponent& controller) {
            controller.moveInput = { 0.f, 0.f, 0.f };
        });
        if (!world.ComponentCount<ScriptComponent>())
        {
            m_impl->active->instances.clear();
            return;
        }
        m_impl->input = input;
        m_impl->physics = physics;
        std::vector<EntityId> ids;
        world.ForEach<ScriptComponent>([&](EntityId id, const auto&) { ids.push_back(id); });
        std::sort(ids.begin(), ids.end());
        for (auto id : ids)
            if (const auto* script = world.GetComponent<ScriptComponent>(id)) m_impl->Tick(id, *script, dt);
        std::erase_if(m_impl->active->instances, [&](const auto& item) { return !world.HasComponent<ScriptComponent>(item.first); });
        m_impl->input = nullptr;
        m_impl->physics = nullptr;
    }

    void ScriptSystem::RequestReload(JobSystem* jobs, bool preserveState)
    {
        m_impl->QueueReload(jobs, preserveState, false);
    }

    void ScriptSystem::PollReload(World& world, JobSystem* jobs)
    {
        if (!m_impl->pending && std::chrono::steady_clock::now() >= m_impl->nextPoll)
            m_impl->QueueReload(jobs, true, true);
        ApplyPendingReload(world);
    }

    void ScriptSystem::ApplyPendingReload(World& world)
    {
        if (m_impl->pending && JobSystem::IsComplete(m_impl->job)) m_impl->Publish(&world);
    }

    const ScriptSchema* ScriptSystem::Schema(const std::string& module) const
    {
        auto it = m_impl->active->modules.find(module);
        return it == m_impl->active->modules.end() ? nullptr : &it->second.fields;
    }

    const std::string& ScriptSystem::Status() const { return m_impl->status; }
    const std::string& ScriptSystem::GameText() const { return m_impl->gameText; }
}
