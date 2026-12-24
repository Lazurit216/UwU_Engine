#include "uwupch.h"
#include "SceneSerializer.h"

#include "Engine/ECS/Components.h"
#include "Engine/Renderer/MeshGeometry.h"
#include "Engine/Profiling.h"

#include <nlohmann/json.hpp>

namespace UwU_Engine
{
    struct SceneDocument
    {
        nlohmann::json entities;
        std::vector<ScriptComponent> scripts;
    };

    namespace
    {
        using Json = nlohmann::json;

        std::string NarrowPath(const std::wstring& value)
        {
            const auto utf8 = std::filesystem::path(value).u8string();
            return {utf8.begin(), utf8.end()};
        }

        std::wstring WidenPath(const std::string& value)
        {
            return std::filesystem::u8path(value).wstring();
        }

        PrimitiveType PrimitiveFromString(const std::string& value)
        {
            for (const auto& option : kEmbeddedPrimitives)
                if (value == option.name) return option.type;
            if (value == "CustomMesh") return PrimitiveType::CustomMesh;
            return PrimitiveType::Triangle;
        }

        const char* ColliderTypeToString(ColliderType type)
        {
            switch (type)
            {
            case ColliderType::Sphere: return "Sphere";
            case ColliderType::Box:
            default:                   return "Box";
            }
        }

        ColliderType ColliderTypeFromString(const std::string& value)
        {
            if (value == "Sphere") return ColliderType::Sphere;
            return ColliderType::Box;
        }

        const Json* FindMember(const Json& object, const char* key)
        {
            if (!object.is_object())
                return nullptr;

            const auto it = object.find(key);
            return it == object.end() ? nullptr : &(*it);
        }

        float ReadFloat(const Json& object, const char* key, float fallback)
        {
            const Json* value = FindMember(object, key);
            return value && value->is_number() ? value->get<float>() : fallback;
        }

        EntityId ReadEntityId(const Json& object, const char* key, EntityId fallback)
        {
            const Json* value = FindMember(object, key);
            if (!value)
                return fallback;
            if (!value->is_number())
                return kInvalidEntity;
            const double id = value->get<double>();
            if (id < 1 || id > std::numeric_limits<EntityId>::max() || std::trunc(id) != id)
                return kInvalidEntity;
            return static_cast<EntityId>(id);
        }

        bool ReadBool(const Json& object, const char* key, bool fallback)
        {
            const Json* value = FindMember(object, key);
            return value && value->is_boolean() ? value->get<bool>() : fallback;
        }

        std::string ReadString(const Json& object, const char* key, const std::string& fallback = "")
        {
            const Json* value = FindMember(object, key);
            return value && value->is_string() ? value->get<std::string>() : fallback;
        }

        float ReadArrayFloat(const Json& array, size_t index, float fallback)
        {
            if (!array.is_array() || index >= array.size() || !array[index].is_number())
                return fallback;

            return array[index].get<float>();
        }

        Color4 ReadColor(const Json& value, Color4 fallback = {})
        {
            if (!value.is_array() || value.size() < 4)
                return fallback;

            return Color4{
                ReadArrayFloat(value, 0, fallback.r),
                ReadArrayFloat(value, 1, fallback.g),
                ReadArrayFloat(value, 2, fallback.b),
                ReadArrayFloat(value, 3, fallback.a)
            };
        }

        Json WriteVector3(const Vector3& value)
        {
            return Json::array({ value.x, value.y, value.z });
        }

        Vector3 ReadVector3(const Json& value, Vector3 fallback = {})
        {
            if (!value.is_array() || value.size() < 3)
                return fallback;

            return Vector3{
                ReadArrayFloat(value, 0, fallback.x),
                ReadArrayFloat(value, 1, fallback.y),
                ReadArrayFloat(value, 2, fallback.z)
            };
        }

        Json WriteTransform(const TransformComponent& transform)
        {
            return Json{
                { "x", transform.x },
                { "y", transform.y },
                { "z", transform.z },
                { "rotationX", transform.rotationX },
                { "rotationY", transform.rotationY },
                { "rotationZ", transform.rotationZ },
                { "scaleX", transform.scaleX },
                { "scaleY", transform.scaleY },
                { "scaleZ", transform.scaleZ }
            };
        }

        TransformComponent ReadTransform(const Json& value)
        {
            TransformComponent transform;
            transform.x = ReadFloat(value, "x", 0.0f);
            transform.y = ReadFloat(value, "y", 0.0f);
            transform.z = ReadFloat(value, "z", 0.0f);
            transform.rotationX = ReadFloat(value, "rotationX", 0.0f);
            transform.rotationY = ReadFloat(value, "rotationY", 0.0f);
            transform.rotationZ = ReadFloat(value, "rotationZ", 0.0f);
            transform.scaleX = ReadFloat(value, "scaleX", 1.0f);
            transform.scaleY = ReadFloat(value, "scaleY", 1.0f);
            transform.scaleZ = ReadFloat(value, "scaleZ", 1.0f);
            return transform;
        }

        std::string ResolveSceneAssetPath(const std::string& scenePath, const std::string& assetPath)
        {
            if (assetPath.empty())
                return {};

            std::filesystem::path path(assetPath);
            if (path.is_absolute() || std::filesystem::exists(path))
                return path.string();

            std::filesystem::path sceneFile(scenePath);
            sceneFile = sceneFile.lexically_normal();

            std::filesystem::path sourcePrefix;
            for (const auto& part : sceneFile)
            {
                if (part == "Assets")
                    break;

                sourcePrefix /= part;
            }

            if (!sourcePrefix.empty())
            {
                std::filesystem::path sourceAssetPath = sourcePrefix / path;
                if (std::filesystem::exists(sourceAssetPath))
                    return sourceAssetPath.string();
            }

            std::filesystem::path sceneRelativePath = sceneFile.parent_path() / path;
            if (std::filesystem::exists(sceneRelativePath))
                return sceneRelativePath.string();

            return path.string();
        }

        ScriptComponent ReadScript(const Json& node)
        {
            ScriptComponent script;
            script.module = node.at("module").get<std::string>();
            const std::filesystem::path path(script.module);
            if (path.has_root_path() || path.extension() != ".lua" || path.lexically_normal().generic_string() != script.module
                || *path.begin() != "Scripts")
                throw std::runtime_error("expected an Assets-relative Scripts/*.lua module: " + script.module);
            if (auto fields = node.find("fields"); fields != node.end())
            {
                if (!fields->is_object()) throw std::runtime_error("script fields must be an object");
                for (const auto& [name, value] : fields->items())
                {
                    if (value.is_number()) script.fields[name] = value.get<double>();
                    else if (value.is_boolean()) script.fields[name] = value.get<bool>();
                    else if (value.is_string()) script.fields[name] = value.get<std::string>();
                    else throw std::runtime_error(script.module + ": invalid field " + name);
                }
            }
            return script;
        }

        // Scenes retain their historical defaults. A prefab is a single spawn transaction,
        // so diagnose misspelled components and malformed values before it enters the queue.
        void ValidatePrefabNode(const Json& node)
        {
            if (!node.is_object()) throw std::runtime_error("prefab entity must be an object");
            if (node.contains("hierarchy")) throw std::runtime_error("single-entity prefab cannot contain hierarchy links");
            using Keys = std::unordered_set<std::string>;
            static const std::unordered_map<std::string, Keys> members = {
                {"tag", {"name"}},
                {"audioListener", {"active"}},
                {"directionalLight", {"direction","color","intensity"}},
                {"audioSource", {"clip","bus","volume","radius","priority","spatial","loop","stream","autoPlay","duck"}},
                {"transform", {"x","y","z","scaleX","scaleY","scaleZ","rotationX","rotationY","rotationZ"}},
                {"meshRenderer", {"primitive","meshPath","texturePath","materialPath","shaderPath","color","autoCenter"}},
                {"camera", {"primary","orthographic","zoom","viewHalfWidth","viewHalfHeight","fovYRadians",
                    "nearPlane","farPlane","moveSpeed","zoomSpeed","rotateSpeed"}},
                {"rigidbody", {"velocity","acceleration","mass","useGravity","isStatic","linearDamping"}},
                {"collider", {"type","halfExtents","radius","offset","isTrigger","bounciness","friction"}},
                {"playerController", {"moveSpeed","jumpSpeed"}},
                {"script", {"module","fields"}}
            };
            static const Keys strings{"name","primitive","meshPath","texturePath","materialPath","shaderPath","type","module","clip","bus"};
            static const Keys flags{"primary","orthographic","useGravity","isStatic","isTrigger","active","spatial","loop","stream","autoPlay","duck","autoCenter"};
            static const Keys vectors{"color","direction","velocity","acceleration","halfExtents","offset"};
            auto numeric = [](const Json& n) { return n.is_number() && std::isfinite(n.get<float>()); };
            for (const auto& [component, values] : node.items())
            {
                if (component == "id") continue;
                auto membersIt = members.find(component);
                if (membersIt == members.end() || !values.is_object())
                    throw std::runtime_error("invalid prefab component: " + component);
                if (component == "script" && !values.contains("module"))
                    throw std::runtime_error("prefab requires script.module");
                for (const auto& [key, value] : values.items())
                {
                    bool valid = membersIt->second.contains(key);
                    if (valid)
                    {
                        if (strings.contains(key)) valid = value.is_string();
                        else if (flags.contains(key)) valid = value.is_boolean();
                        else if (vectors.contains(key))
                            valid = value.is_array() && value.size() == (key == "color" && component == "meshRenderer" ? 4 : 3)
                                && std::all_of(value.begin(), value.end(), numeric);
                        else if (key == "fields") valid = value.is_object();
                        else valid = numeric(value);
                    }
                    if (!valid) throw std::runtime_error("invalid prefab property: " + component + "." + key);
                    if (component == "directionalLight")
                    {
                        if (key == "intensity" && value.get<float>() < 0)
                            throw std::runtime_error("negative light intensity");
                        if (key == "color" && std::any_of(value.begin(), value.end(),
                            [](const Json& channel) { return channel < 0 || channel > 1; }))
                            throw std::runtime_error("light color must be RGB in [0,1]");
                    }
                }
                if (component == "meshRenderer" && values.contains("primitive"))
                {
                    const auto name = values.at("primitive").get<std::string>();
                    if (name != PrimitiveToString(PrimitiveFromString(name)))
                        throw std::runtime_error("unknown mesh primitive: " + name);
                }
                if (component == "collider" && values.contains("type"))
                {
                    const auto name = values.at("type").get<std::string>();
                    if (name != ColliderTypeToString(ColliderTypeFromString(name)))
                        throw std::runtime_error("unknown collider type: " + name);
                }
            }
            if (!node.contains("transform")) throw std::runtime_error("prefab requires a transform");
        }

        Json ReadPrefabRoot(const std::filesystem::path& path)
        {
            std::ifstream file(path);
            if (!file) throw std::runtime_error("cannot open prefab file");

            // JSON normally keeps only the last occurrence, hiding accidental duplicate overrides.
            std::vector<std::unordered_set<std::string>> keys;
            auto checkKeys = [&keys](int, Json::parse_event_t event, Json& value)
            {
                if (event == Json::parse_event_t::object_start) keys.emplace_back();
                else if (event == Json::parse_event_t::object_end) keys.pop_back();
                else if (event == Json::parse_event_t::key && !keys.back().insert(value.get<std::string>()).second)
                    throw std::runtime_error("duplicate prefab key: " + value.get<std::string>());
                return true;
            };
            Json root = Json::parse(file, checkKeys);
            if (!root.is_object()) throw std::runtime_error("prefab root must be an object");
            for (const auto& [key, value] : root.items())
            {
                if (key == "version")
                {
                    if (!value.is_number_integer() || value != 1)
                        throw std::runtime_error("unsupported prefab version (expected 1)");
                }
                else if (key != "entities") throw std::runtime_error("unknown prefab key: " + key);
            }
            const auto entities = root.find("entities");
            if (entities == root.end() || !entities->is_array() || entities->size() != 1)
                throw std::runtime_error("prefab must contain exactly one entity in 'entities'");
            ValidatePrefabNode(entities->front());
            return root;
        }

        void ApplyComponents(World& world, EntityId entity, const Json& node, const std::wstring& fallbackShaderPath)
        {
            if (node.contains("script"))
                world.AddComponent<ScriptComponent>(entity, ReadScript(node.at("script")));
            const Json* tag = FindMember(node, "tag");
            if (tag && tag->is_object())
                world.AddComponent<TagComponent>(entity, TagComponent{ ReadString(*tag, "name", "Entity") });

            const Json* transform = FindMember(node, "transform");
            if (transform && transform->is_object())
                world.AddComponent<TransformComponent>(entity, ReadTransform(*transform));

            const Json* meshRenderer = FindMember(node, "meshRenderer");
            if (meshRenderer && meshRenderer->is_object())
            {
                const Json* colorValue = FindMember(*meshRenderer, "color");
                const Color4 color = colorValue ? ReadColor(*colorValue) : Color4{};
                PrimitiveType primitive = PrimitiveFromString(
                    ReadString(*meshRenderer, "primitive", "Triangle"));
                const std::string meshPath = ReadString(*meshRenderer, "meshPath");
                if (meshPath.empty() && primitive == PrimitiveType::CustomMesh)
                    primitive = PrimitiveType::Box;
                const std::string texturePath = ReadString(*meshRenderer, "texturePath");
                const std::string materialPath = ReadString(*meshRenderer, "materialPath");

                MaterialDesc material;
                material.baseColor = color;
                material.texturePath = texturePath;

                const std::string shaderPath = ReadString(*meshRenderer, "shaderPath");
                material.shaderPath = shaderPath.empty() ? fallbackShaderPath : WidenPath(shaderPath);

                auto& component = world.AddComponent<MeshRendererComponent>(
                    entity,
                    MeshRendererComponent{ MeshFactory::CreatePrimitive(primitive), std::move(material) });
                component.meshResourcePath = meshPath;
                component.materialResourcePath = materialPath;
                component.autoCenter = ReadBool(*meshRenderer, "autoCenter", false);
            }

            if (const auto* a = FindMember(node, "audioSource"))
            {
                AudioSourceComponent source;
                source.clip = ReadString(*a, "clip");
                source.bus = ReadString(*a, "bus") == "Music" ? AudioBus::Music : AudioBus::SFX;
                source.volume = ReadFloat(*a, "volume", 1);
                source.radius = ReadFloat(*a, "radius", 30);
                source.priority = static_cast<int>(ReadFloat(*a, "priority", 50));
                source.spatial = ReadBool(*a, "spatial", true);
                source.autoPlay = ReadBool(*a, "autoPlay", true);
                source.loop = ReadBool(*a, "loop", false);
                source.stream = ReadBool(*a, "stream", false);
                source.duck = ReadBool(*a, "duck", false);
                world.AddComponent<AudioSourceComponent>(entity, source);
            }
            if (const auto* listener = FindMember(node, "audioListener"))
                world.AddComponent<AudioListenerComponent>(entity, AudioListenerComponent{ReadBool(*listener, "active", true)});

            if (const auto* light = FindMember(node, "directionalLight"))
            {
                auto& component = world.AddComponent<DirectionalLightComponent>(entity);
                if (const auto* direction = FindMember(*light, "direction"))
                    component.direction = ReadVector3(*direction, component.direction);
                if (const auto* color = FindMember(*light, "color"))
                    component.color = ReadVector3(*color, component.color);
                component.intensity = ReadFloat(*light, "intensity", component.intensity);
            }

            const Json* camera = FindMember(node, "camera");
            if (camera && camera->is_object())
            {
                CameraComponent component;
                component.primary = ReadBool(*camera, "primary", true);
                component.orthographic = ReadBool(*camera, "orthographic", true);
                component.zoom = std::clamp(ReadFloat(*camera, "zoom", 1.0f), 0.05f, 20.0f);
                component.viewHalfWidth = ReadFloat(*camera, "viewHalfWidth", 1.8f);
                component.viewHalfHeight = ReadFloat(*camera, "viewHalfHeight", 1.0f);
                component.fovYRadians = ReadFloat(*camera, "fovYRadians", 1.04719755f);
                component.nearPlane = ReadFloat(*camera, "nearPlane", 0.001f);
                component.farPlane = ReadFloat(*camera, "farPlane", 1000.0f);
                world.AddComponent<CameraComponent>(entity, component);
            }

            const Json* rigidbody = FindMember(node, "rigidbody");
            if (rigidbody && rigidbody->is_object())
            {
                RigidbodyComponent component;
                if (const Json* velocity = FindMember(*rigidbody, "velocity"))
                    component.velocity = ReadVector3(*velocity);
                if (const Json* acceleration = FindMember(*rigidbody, "acceleration"))
                    component.acceleration = ReadVector3(*acceleration);
                component.mass = ReadFloat(*rigidbody, "mass", 1.0f);
                component.useGravity = ReadBool(*rigidbody, "useGravity", true);
                component.isStatic = ReadBool(*rigidbody, "isStatic", false);
                component.linearDamping = ReadFloat(*rigidbody, "linearDamping", 0.0f);
                world.AddComponent<RigidbodyComponent>(entity, component);
            }

            const Json* collider = FindMember(node, "collider");
            if (collider && collider->is_object())
            {
                ColliderComponent component;
                component.type = ColliderTypeFromString(ReadString(*collider, "type", "Box"));
                if (const Json* halfExtents = FindMember(*collider, "halfExtents"))
                    component.halfExtents = ReadVector3(*halfExtents, Vector3{ 0.5f, 0.5f, 0.5f });
                component.radius = ReadFloat(*collider, "radius", 0.5f);
                if (const Json* offset = FindMember(*collider, "offset"))
                    component.offset = ReadVector3(*offset);
                component.isTrigger = ReadBool(*collider, "isTrigger", false);
                component.bounciness = ReadFloat(*collider, "bounciness", 0.0f);
                component.friction = ReadFloat(*collider, "friction", 0.2f);
                world.AddComponent<ColliderComponent>(entity, component);
            }

            const Json* playerController = FindMember(node, "playerController");
            if (playerController && playerController->is_object())
            {
                PlayerControllerComponent component;
                component.moveSpeed = ReadFloat(*playerController, "moveSpeed", 1.4f);
                component.jumpSpeed = ReadFloat(*playerController, "jumpSpeed", 3.0f);
                world.AddComponent<PlayerControllerComponent>(entity, component);
            }
        }

        void RebuildHierarchyChildren(World& world)
        {
            std::vector<std::pair<EntityId, EntityId>> links;

            world.ForEach<HierarchyComponent>(
                [&links, &world](EntityId entity, HierarchyComponent& hierarchy)
                {
                    hierarchy.children.clear();

                    if (hierarchy.parent == kInvalidEntity || !world.IsAlive(hierarchy.parent))
                        return;

                    links.emplace_back(hierarchy.parent, entity);
                });

            for (const auto& [parent, child] : links)
            {
                auto* parentHierarchy = world.GetComponent<HierarchyComponent>(parent);
                if (!parentHierarchy)
                    parentHierarchy = &world.AddComponent<HierarchyComponent>(parent);

                parentHierarchy->children.push_back(child);
            }
        }
    }

    static SceneDocument SerializeWorld(const World& world)
    {
        SceneDocument document;
        document.entities = Json::array();
        const auto entities = world.GetEntities();
        for (EntityId entity : entities)
        {
            Json node;
            node["id"] = entity;
            if (const auto* script = world.GetComponent<ScriptComponent>(entity))
            {
                document.scripts.push_back(*script);
                Json fields = Json::object();
                for (auto& [name, value] : script->fields)
                    std::visit([&](const auto& v) { fields[name] = v; }, value);
                node["script"] = { { "module", script->module }, { "fields", std::move(fields) } };
            }

            if (const auto* tag = world.GetComponent<TagComponent>(entity))
                node["tag"] = Json{ { "name", tag->name } };

            if (const auto* transform = world.GetComponent<TransformComponent>(entity))
                node["transform"] = WriteTransform(*transform);

            if (const auto* mesh = world.GetComponent<MeshRendererComponent>(entity))
            {
                const Color4 color = mesh->material.baseColor;
                node["meshRenderer"] = Json{
                    { "primitive", PrimitiveToString(mesh->embeddedPrimitive) },
                    { "meshPath", mesh->meshResourcePath },
                    { "autoCenter", mesh->autoCenter },
                    { "materialPath", mesh->materialResourcePath },
                    { "shaderPath", NarrowPath(mesh->material.shaderPath) },
                    { "texturePath", mesh->textureFromMesh ? "" : mesh->material.texturePath },
                    { "color", Json::array({ color.r, color.g, color.b, color.a }) }
                };
            }

            if (const auto* hierarchy = world.GetComponent<HierarchyComponent>(entity))
            {
                node["hierarchy"] = Json{
                    { "parent", hierarchy->parent },
                    { "children", hierarchy->children }
                };
            }

            if (const auto* a = world.GetComponent<AudioSourceComponent>(entity))
                node["audioSource"] = {
                    {"clip",a->clip}, {"bus",a->bus == AudioBus::Music ? "Music" : "SFX"},
                    {"volume",a->volume}, {"radius",a->radius}, {"priority",a->priority},
                    {"spatial",a->spatial}, {"loop",a->loop}, {"stream",a->stream},
                    {"autoPlay",a->autoPlay}, {"duck",a->duck}
                };
            if (const auto* listener = world.GetComponent<AudioListenerComponent>(entity))
                node["audioListener"] = {{"active", listener->active}};
            if (const auto* light = world.GetComponent<DirectionalLightComponent>(entity))
                node["directionalLight"] = {
                    {"direction", WriteVector3(light->direction)}, {"color", WriteVector3(light->color)},
                    {"intensity", light->intensity}
                };
            if (const auto* camera = world.GetComponent<CameraComponent>(entity))
            {
                node["camera"] = Json{
                    { "primary", camera->primary },
                    { "orthographic", camera->orthographic },
                    { "zoom", camera->zoom },
                    { "viewHalfWidth", camera->viewHalfWidth },
                    { "viewHalfHeight", camera->viewHalfHeight },
                    { "fovYRadians", camera->fovYRadians },
                    { "nearPlane", camera->nearPlane },
                    { "farPlane", camera->farPlane }
                };
            }

            if (const auto* rigidbody = world.GetComponent<RigidbodyComponent>(entity))
            {
                node["rigidbody"] = Json{
                    { "velocity", WriteVector3(rigidbody->velocity) },
                    { "acceleration", WriteVector3(rigidbody->acceleration) },
                    { "mass", rigidbody->mass },
                    { "useGravity", rigidbody->useGravity },
                    { "isStatic", rigidbody->isStatic },
                    { "linearDamping", rigidbody->linearDamping }
                };
            }

            if (const auto* collider = world.GetComponent<ColliderComponent>(entity))
            {
                node["collider"] = Json{
                    { "type", ColliderTypeToString(collider->type) },
                    { "halfExtents", WriteVector3(collider->halfExtents) },
                    { "radius", collider->radius },
                    { "offset", WriteVector3(collider->offset) },
                    { "isTrigger", collider->isTrigger },
                    { "bounciness", collider->bounciness },
                    { "friction", collider->friction }
                };
            }

            if (const auto* controller = world.GetComponent<PlayerControllerComponent>(entity))
            {
                node["playerController"] = Json{
                    { "moveSpeed", controller->moveSpeed },
                    { "jumpSpeed", controller->jumpSpeed }
                };
            }

            document.entities.push_back(std::move(node));
        }
        return document;
    }

    SceneAsset SceneSerializer::Capture(const World& world)
    {
        SceneAsset scene;
        scene.document = std::make_shared<SceneDocument>(SerializeWorld(world));
        return scene;
    }

    bool SceneSerializer::Matches(const World& world, const SceneAsset& snapshot)
    {
        return snapshot.document && SerializeWorld(world).entities == snapshot.document->entities;
    }

    bool SceneSerializer::Save(World& world, const std::string& filePath) const
    {
        const std::filesystem::path path(filePath);
        std::error_code error;
        if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), error);
        if (error)
        {
            UWU_ENGINE_ERROR("[SceneSerializer] Cannot create directory for '{}': {}", filePath, error.message());
            return false;
        }

        Json root;
        root["version"] = 1;
        root["entities"] = SerializeWorld(world).entities;
        const std::string json = root.dump(2);
        std::ofstream out(filePath, std::ios::trunc);
        if (!out.is_open())
        {
            UWU_ENGINE_WARN("[SceneSerializer] Cannot open '{}' for writing", filePath);
            return false;
        }

        out << json << '\n';
        out.close();
        if (!out) { UWU_ENGINE_ERROR("[SceneSerializer] Failed to write {}", filePath); return false; }
        UWU_ENGINE_INFO("[SceneSerializer] Saved scene to '{}'", filePath);
        return true;
    }

    static bool ReadDocument(Json root, const std::string& filePath, SceneAsset& scene, std::string& error)
    {
        auto entities = root.is_object() ? root.find("entities") : root.end();
        if (entities == root.end() || !entities->is_array())
        {
            error = "scene has no entities array";
            return false;
        }

        using PathCache = std::unordered_map<std::string, std::string>;
        PathCache meshes, textures, materials, shaders;
        std::unordered_set<EntityId> ids;
        std::vector<ScriptComponent> scripts;
        for (Json& entity : *entities)
        {
            const auto id = ReadEntityId(entity, "id", static_cast<EntityId>(ids.size() + 1));
            if (!entity.is_object() || id == kInvalidEntity || !ids.insert(id).second)
            {
                error = "scene contains an invalid or duplicate entity ID";
                return false;
            }
            if (entity.contains("directionalLight"))
            {
                try
                {
                    ValidatePrefabNode({{"transform", Json::object()}, {"directionalLight", entity.at("directionalLight")}});
                }
                catch (const std::exception& e)
                {
                    error = std::format("directional light on entity {}: {}", id, e.what());
                    return false;
                }
            }
            if (entity.contains("audioSource") || entity.contains("audioListener"))
            {
                try
                {
                    // Reuse the prefab property schema for scene files too.
                    Json audio = {{"transform", Json::object()}};
                    if (entity.contains("audioListener")) audio["audioListener"] = entity.at("audioListener");
                    if (entity.contains("audioSource"))
                    {
                        const auto& a = entity.at("audioSource");
                        audio["audioSource"] = a;
                        const auto bus = ReadString(a, "bus", "SFX");
                        const auto volume = ReadFloat(a, "volume", 1);
                        const auto radius = ReadFloat(a, "radius", 30);
                        const auto priority = ReadFloat(a, "priority", 50);
                        if ((bus != "Music" && bus != "SFX") || !(volume >= 0 && volume <= 1) ||
                            !(radius > 0) || !(priority >= 0 && priority <= 100 && priority == std::floor(priority)))
                            throw std::runtime_error("invalid audioSource bus, volume, radius or priority");
                    }
                    ValidatePrefabNode(audio);
                }
                catch (const std::exception& e)
                {
                    error = std::format("audio on entity {}: {}", id, e.what());
                    return false;
                }
            }
            if (entity.contains("script"))
            {
                try { scripts.push_back(ReadScript(entity.at("script"))); }
                catch (const std::exception& e) { error = e.what(); return false; }
            }
            entity["id"] = id;
            auto mesh = entity.find("meshRenderer");
            if (mesh == entity.end() || !mesh->is_object())
                continue;

            auto resolve = [&](const char* key, PathCache& cache, std::vector<std::string>& paths)
            {
                const auto path = ReadString(*mesh, key);
                if (path.empty())
                    return;
                auto [entry, inserted] = cache.try_emplace(path);
                if (inserted)
                {
                    entry->second = ResolveSceneAssetPath(filePath, path);
                    paths.push_back(entry->second);
                }
                (*mesh)[key] = entry->second;
            };
            resolve("meshPath", meshes, scene.meshes);
            resolve("texturePath", textures, scene.textures);
            resolve("materialPath", materials, scene.materials);
            resolve("shaderPath", shaders, scene.shaders);
        }
        scene.document = std::make_shared<SceneDocument>(SceneDocument{ std::move(*entities), std::move(scripts) });
        return true;
    }

    bool SceneSerializer::Read(const std::string& filePath, SceneAsset& scene, std::string& error)
    {
        UWU_PROFILE_ZONE("Read and parse scene");
        std::ifstream file(filePath);
        if (!file)
        {
            error = "cannot open scene file";
            return false;
        }
        return ReadDocument(Json::parse(file), filePath, scene, error);
    }

    const std::vector<ScriptComponent>& SceneSerializer::Scripts(const SceneAsset& scene)
    {
        return scene.document->scripts;
    }

    SceneAsset SceneSerializer::ReadPrefab(const std::filesystem::path& path, std::optional<ScriptComponent>& script)
    {
        SceneAsset scene;
        std::string error;
        if (!ReadDocument(ReadPrefabRoot(path), path.string(), scene, error)) throw std::runtime_error(error);
        if (!scene.document->scripts.empty()) script = scene.document->scripts.front();
        else script.reset();
        return scene;
    }

    void SceneSerializer::SavePrefab(const std::filesystem::path& path, const SceneAsset& initial, const SceneAsset& edited)
    {
        if (!initial.document || initial.document->entities.size() != 1
            || !edited.document || edited.document->entities.size() != 1)
            throw std::runtime_error("prefab must contain exactly one entity");
        const auto& before = initial.document->entities.front();
        const auto& after = edited.document->entities.front();
        ValidatePrefabNode(after);

        // Compare two ECS snapshots, but apply only edited properties to the source JSON.
        // This preserves the source ID, omitted defaults, path spelling and numeric precision.
        auto root = ReadPrefabRoot(path);
        auto& node = root.at("entities").front();
        for (const auto& [name, component] : before.items())
            if (!after.contains(name)) node.erase(name);
        for (const auto& [name, component] : after.items())
        {
            if (name == "id") continue;
            const auto previous = before.find(name);
            for (const auto& [key, value] : component.items())
            {
                if (previous != before.end() && previous->contains(key) && previous->at(key) == value)
                    continue;
                if (name == "meshRenderer" && key.ends_with("Path"))
                {
                    const std::filesystem::path asset = value.get<std::string>();
                    if (asset.empty())
                    {
                        if (node.contains(name)) node.at(name).erase(key);
                        continue;
                    }
                    const auto relative = asset.lexically_relative(std::filesystem::absolute(path).parent_path());
                    node[name][key] = relative.empty() ? asset.generic_string() : relative.generic_string();
                }
                else node[name][key] = value;
            }
        }
        ValidatePrefabNode(node);
        if (node.contains("script")) ReadScript(node.at("script"));
        const auto json = root.dump(2);
        auto temp = path;
        temp += std::format(".{}.tmp", std::chrono::steady_clock::now().time_since_epoch().count());
        try
        {
            std::ofstream out(temp, std::ios::trunc);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out << json << '\n';
            out.close();
            std::filesystem::rename(temp, path);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            throw;
        }
    }

    void SceneSerializer::ApplyPrefab(World& world, EntityId reserved, const SceneAsset& prefab,
        const std::wstring& fallbackShaderPath)
    {
        try
        {
            ApplyComponents(world, reserved, prefab.document->entities.front(), fallbackShaderPath);
            world.ActivateReserved(reserved);
        }
        catch (...)
        {
            world.DestroyEntity(reserved);
            throw;
        }
    }

    bool SceneSerializer::Apply(World& world, const SceneAsset& scene, const std::wstring& fallbackShaderPath) const
    {
        UWU_PROFILE_ZONE("Apply scene to ECS");
        if (!scene.document)
            return false;

        const auto& entities = scene.document->entities;

        world.Clear();

        std::unordered_map<EntityId, EntityId> remap;
        remap.reserve(entities.size());
        for (const auto& node : entities)
        {
            const auto oldId = node.at("id").get<EntityId>();
            remap[oldId] = world.CreateEntity();
        }

        for (const auto& node : entities)
        {
            const auto oldId = node.at("id").get<EntityId>();
            const EntityId entity = remap.at(oldId);

            ApplyComponents(world, entity, node, fallbackShaderPath);
        }

        for (const auto& node : entities)
        {
            const Json* hierarchy = FindMember(node, "hierarchy");
            if (!hierarchy || !hierarchy->is_object())
                continue;

            const auto oldId = node.at("id").get<EntityId>();
            const EntityId entity = remap.at(oldId);
            auto& component = world.AddComponent<HierarchyComponent>(entity);

            const auto oldParent = ReadEntityId(*hierarchy, "parent", kInvalidEntity);
            auto parentIt = remap.find(oldParent);
            component.parent = parentIt != remap.end() ? parentIt->second : kInvalidEntity;
        }

        RebuildHierarchyChildren(world);
        UWU_ENGINE_INFO("[SceneSerializer] Applied scene ({} entities)", world.EntityCount());
        return true;
    }
}
