#include "uwupch.h"
#include "AudioInternal.h"
#include "Engine/ECS/TransformHierarchy.h"
#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

namespace UwU_Engine
{
    namespace
    {
        struct Wall
        {
            EntityId entity;
            Matrix4 worldToLocal;
            Aabb bounds;
        };

        bool Intersects(const Vector3& ear, const Vector3& source, const Wall& wall)
        {
            // Test the segment in collider space, where the box is axis-aligned.
            const Vector3 start{ wall.worldToLocal * Vector4{ ear, 1.0f } };
            const Vector3 end{ wall.worldToLocal * Vector4{ source, 1.0f } };
            const auto& box = wall.bounds;
            float nearT = 0, farT = 1;
            const auto lo = box.Min(), hi = box.Max(), d = end - start;
            for (int i = 0; i < 3; ++i)
            {
                if (std::abs(d[i]) < 1e-6f)
                {
                    if (start[i] < lo[i] || start[i] > hi[i]) return false;
                    continue;
                }
                float a = (lo[i] - start[i]) / d[i], b = (hi[i] - start[i]) / d[i];
                nearT = std::max(nearT, std::min(a, b));
                farT = std::min(farT, std::max(a, b));
                if (nearT > farT) return false;
            }
            return true;
        }

        bool Finite(Vector3 v)
        {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

    }

    struct AudioSystem::Impl
    {
        JobSystem* jobs = nullptr;
        World* world = nullptr;
        std::filesystem::path root;
        std::unique_ptr<Audio::Graph> graph;
        std::vector<std::shared_ptr<Audio::Buffer>> buffers;
        std::unordered_set<EntityId> seen;
        std::vector<Wall> walls;
        AudioStats stats;
        AudioHandle next = 1;
        float music = 0.8f, sfx = 1, duck = 1, hold = 0, wallTimer = 0;
        bool offline = false, sync = false, paused = false, echo = true, compressor = true;
        bool warnedMissing = false, warnedMultiple = false;

        void Error(const std::string& message)
        {
            ++stats.errors;
            UWU_ENGINE_ERROR("[Audio] {}", message);
        }

        bool EnsureGraph()
        {
            if (stats.deviceFailed) return false;
            if (graph) return true;
            graph = std::make_unique<Audio::Graph>();
            if (!graph->Init(offline))
            {
                graph.reset();
                stats.deviceFailed = true;
                Error("Cannot initialize playback graph or audio device. Retry with Play.");
                return false;
            }
            graph->music.target = music;
            graph->sfx.target = sfx;
            graph->echo.target = echo ? 1.f : 0.f;
            graph->compressor.target = compressor ? 1.f : 0.f;
            graph->paused = paused;
            return true;
        }

        void Reap(bool drain)
        {
            // Buffers remain owned here until the worker returns, even across a scene swap.
            for (auto& b : buffers)
            {
                if (b.use_count() == 1) b->cancelled = true;
                if (b->job && (drain || JobSystem::IsComplete(b->job)))
                {
                    try { jobs->Wait(b->job); }
                    catch (const std::exception& e) { b->error = e.what(); }
                    b->job.reset();
                    if (!b->cancelled)
                    {
                        stats.maxDecodeMs = std::max(stats.maxDecodeMs, b->decodeMs);
                        if (!b->error.empty()) Error(b->label + ": " + b->error);
                    }
                }
            }
            std::erase_if(buffers, [this](const auto& b) {
                if (!b->cancelled || b->job) return false;
                stats.underruns += b->underruns.load();
                return true;
            });
        }

        void Fill()
        {
            for (auto& b : buffers)
            {
                if (!b->NeedsData()) continue;
                auto decode = [p = b.get()] {
#ifdef TRACY_ENABLE
                    ZoneScopedN("Audio.Decode");
#endif
                    const auto t = std::chrono::steady_clock::now();
                    p->Decode();
                    p->decodeMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t).count();
                };
                try
                {
                    if (sync && b->stream)
                    {
                        decode();
                        stats.maxDecodeMs = std::max(stats.maxDecodeMs, b->decodeMs);
                    }
                    else b->job = jobs->Submit(decode, JobPriority::Background);
                }
                catch (const std::exception& e)
                {
                    b->error = e.what();
                    Error(b->label + ": " + b->error);
                }
            }
        }

        AudioHandle Start(const AudioPlayParams& p, EntityId owner, Vector3 position)
        {
            if (!world) return 0;
            ++stats.requests;
            auto reject = [&]() -> AudioHandle { ++stats.rejected; return 0; };
            std::filesystem::path path;
            try { path = std::u8string(p.clip.begin(), p.clip.end()); }
            catch (const std::exception&) { Error("Invalid UTF-8 audio path"); return reject(); }
            if (path.empty() || path.has_root_path() || p.clip.find(':') != std::string::npos ||
                p.clip.find('\0') != std::string::npos || std::find(path.begin(), path.end(), "..") != path.end() ||
                !(p.volume >= 0 && p.volume <= 1 && p.radius > 0 && std::isfinite(p.radius)) ||
                !Finite(position) || p.priority < 0 || p.priority > 100 ||
                (p.bus != AudioBus::Music && p.bus != AudioBus::SFX))
            {
                Error("Invalid clip, position, volume, priority, bus or radius: " + p.clip);
                return reject();
            }
            if (!EnsureGraph()) return reject();

            Audio::Voice* slot = nullptr;
            Audio::Voice* victim = nullptr;
            for (auto& v : graph->voices)
            {
                if (!v.handle) { slot = &v; break; }
                if (v.params.bus == AudioBus::Music) continue;
                if (p.bus != AudioBus::Music && v.params.priority >= p.priority) continue;
                if (!victim || std::tie(v.params.priority, v.handle) < std::tie(victim->params.priority, victim->handle))
                    victim = &v;
            }
            if (!slot && !victim) return reject();

            std::shared_ptr<Audio::Buffer> buffer;
            if (!p.stream)
                for (auto& b : buffers)
                    if (!b->cancelled && !b->stream && b->path == path) { buffer = b; break; }
            if (!buffer)
            {
                // Cap both live and retired work when scripts rapidly replace sounds.
                if (buffers.size() >= VoiceLimit * 2) return reject();
                buffer = std::make_shared<Audio::Buffer>();
                buffer->root = root;
                buffer->path = path;
                buffer->label = p.clip;
                buffer->stream = p.stream;
                buffer->loop = p.loop;
                buffers.push_back(buffer);
            }
            if (!slot)
            {
                slot = victim;
                graph->Release(*slot);
                ++stats.stolen;
            }
            slot->params = p;
            slot->owner = owner;
            slot->position = position;
            slot->data = std::move(buffer);
            slot->occluded = false;
            slot->handle = next++;
            return slot->handle;
        }

        EntityId Listener(Vector3& position, Vector3& right)
        {
            EntityId id = 0;
            int count = 0;
            world->ForEach<AudioListenerComponent, TransformComponent>(
                [&](EntityId e, const AudioListenerComponent& a, const TransformComponent&) {
                    if (a.active) { ++count; if (!id || e < id) id = e; }
                });
            if (count > 1 && !warnedMultiple)
            {
                warnedMultiple = true;
                UWU_ENGINE_WARN("[Audio] Multiple listeners. Using entity {}", id);
            }
            if (!id)
                world->ForEach<CameraComponent, TransformComponent>(
                    [&](EntityId e, const CameraComponent& c, const TransformComponent&) {
                        if (!id && c.primary) id = e;
                    });
            if (id)
            {
                const auto t = BuildWorldTransform(*world, id, *world->GetComponent<TransformComponent>(id));
                position = t.position;
                right = TransformDirection(RotationMatrix(t.rotation), Vector3{1,0,0});
                if (!Finite(position) || !Finite(right)) return 0;
            }
            return id;
        }

        void CollectWalls()
        {
            walls.clear();
            world->ForEach<ColliderComponent, TransformComponent>(
                [&](EntityId e, const ColliderComponent& c, const TransformComponent& local) {
                    const auto* body = world->GetComponent<RigidbodyComponent>(e);
                    if (c.type != ColliderType::Box || c.isTrigger || (body && !body->isStatic)) return;
                    const auto model = BuildWorldTransformMatrix(*world, e, local);
                    if (std::abs(glm::determinant(model)) < 1e-12f) return;
                    walls.push_back({ e, glm::inverse(model), { c.offset, c.halfExtents } });
                });
        }

        void Mix(float dt)
        {
            if (!graph) return;
            Vector3 ear{}, right{};
            const EntityId listener = Listener(ear, right);
            wallTimer -= dt;
            const bool probe = wallTimer <= 0;
            if (probe) { CollectWalls(); wallTimer = 0.05f; }
            bool ducking = false;
            for (auto& v : graph->voices)
            {
                if (!v.handle) continue;
                auto& b = *v.data;
                if ((v.attached && v.finished) || !b.error.empty() ||
                    (v.owner && !world->HasComponent<AudioSourceComponent>(v.owner)))
                {
                    graph->Release(v);
                    continue;
                }
                if (v.owner)
                {
                    const auto* t = world->GetComponent<TransformComponent>(v.owner);
                    if (t) v.position = BuildWorldTransform(*world, v.owner, *t).position;
                    else if (v.params.spatial) { graph->Release(v); continue; }
                }
                float gain = v.params.volume, pan = 0;
                if (v.params.spatial)
                {
                    if (!listener || !Finite(v.position))
                    {
                        if (!warnedMissing) Error("No valid listener or transform. Spatial audio muted.");
                        warnedMissing = true;
                        gain = 0;
                    }
                    else
                    {
                        const Vector3 delta = v.position - ear;
                        const float distance = Length(delta);
                        pan = std::clamp(glm::dot(delta, right) / std::max(0.01f, distance), -1.f, 1.f);
                        gain *= std::max(0.f, 1.f - distance / v.params.radius);
                        if (probe || !v.attached)
                            v.occluded = std::any_of(walls.begin(), walls.end(), [&](const auto& wall) {
                                return wall.entity != listener && wall.entity != v.owner && Intersects(ear, v.position, wall);
                            });
                        if (v.occluded) gain *= 0.32f;
                    }
                }
                v.left = gain * std::sqrt(1 - pan);
                v.right = gain * std::sqrt(1 + pan);
                v.filter = v.occluded ? 0.075f : 1.f;
                if (!v.attached && (b.eof || (b.stream && b.written >= 2 * Audio::Block)))
                {
                    if (!graph->Attach(v))
                    {
                        Error("Cannot attach " + v.params.clip);
                        graph->Release(v);
                        continue;
                    }
                }
                if (v.attached && v.params.duck) ducking = true;
            }
            hold = ducking ? 0.18f : std::max(0.f, hold - dt);
            duck += ((hold > 0 ? 0.24f : 1.f) - duck) * (1 - std::exp(-dt * (hold > 0 ? 35.f : 4.f)));
            graph->music.target = music * duck;
            graph->sfx.target = sfx;
        }
    };

    AudioSystem::AudioSystem() : m(std::make_unique<Impl>()) {}
    AudioSystem::~AudioSystem() { Shutdown(); }

    void AudioSystem::Initialize(JobSystem& jobs, const std::filesystem::path& root, bool offline)
    {
        Shutdown();
        m->root = root;
        m->jobs = &jobs;
        m->offline = offline;
    }

    void AudioSystem::BeginScene(World& world)
    {
        EndScene();
        m->world = &world;
        m->stats = {};
        m->warnedMultiple = m->warnedMissing = false;
        m->wallTimer = m->hold = 0;
        m->duck = 1;
    }

    void AudioSystem::EndScene()
    {
        m->world = nullptr;
        m->graph.reset();
        m->seen.clear();
        m->walls.clear();
        m->paused = false;
        m->Reap(false);
    }

    void AudioSystem::Shutdown()
    {
        EndScene();
        m->Reap(true);
        m->jobs = nullptr;
    }

    void AudioSystem::PumpCompletions()
    {
        m->Reap(false);
        if (m->graph && m->graph->lost)
        {
            m->stats.deviceFailed = true;
            m->Error("Output device stopped. Retry with Play.");
            m->graph.reset();
            m->Reap(false);
        }
    }

    void AudioSystem::Update(float dt)
    {
#ifdef TRACY_ENABLE
        ZoneScopedN("Audio.Update");
#endif
        if (!m->world || !m->jobs || m->paused) return;
        auto& world = *m->world;
        std::erase_if(m->seen, [&](EntityId e) { return !world.HasComponent<AudioSourceComponent>(e); });
        world.ForEach<AudioSourceComponent>([&](EntityId e, const AudioSourceComponent& source) {
            if (m->seen.insert(e).second && source.autoPlay) m->Start(source, e, {});
        });
        m->Mix(dt);
        m->Reap(false);
        m->Fill();
    }

    AudioHandle AudioSystem::Play(EntityId owner)
    {
        if (!m->world) return 0;
        const auto* p = m->world->GetComponent<AudioSourceComponent>(owner);
        if (!p) { m->Error("Entity has no AudioSource"); return 0; }
        StopSource(owner);
        m->seen.insert(owner);
        return m->Start(*p, owner, {});
    }

    AudioHandle AudioSystem::PlayOneShot(const AudioPlayParams& p, Vector3 position)
    {
        auto shot = p;
        shot.loop = false;
        return m->Start(shot, kInvalidEntity, position);
    }

    bool AudioSystem::Stop(AudioHandle handle)
    {
        if (m->graph && handle)
            for (auto& v : m->graph->voices)
                if (v.handle == handle) { m->graph->Release(v); return true; }
        return false;
    }

    void AudioSystem::StopSource(EntityId owner)
    {
        if (m->graph && owner)
            for (auto& v : m->graph->voices)
                if (v.handle && v.owner == owner) m->graph->Release(v);
    }

    void AudioSystem::SetBusVolume(AudioBus bus, float gain)
    {
        if ((bus != AudioBus::Music && bus != AudioBus::SFX) || !(gain >= 0 && gain <= 1))
        {
            m->Error("Expected Music or SFX with gain in [0,1]");
            return;
        }
        (bus == AudioBus::Music ? m->music : m->sfx) = gain;
    }

    float AudioSystem::BusVolume(AudioBus bus) const { return bus == AudioBus::Music ? m->music : m->sfx; }

    void AudioSystem::SetEffects(bool echo, bool compressor)
    {
        m->echo = echo;
        m->compressor = compressor;
        if (!m->graph) return;
        m->graph->echo.target = echo ? 1.f : 0.f;
        m->graph->compressor.target = compressor ? 1.f : 0.f;
    }

    void AudioSystem::SetPaused(bool paused)
    {
        m->paused = paused;
        if (m->graph) m->graph->paused = paused;
    }

    void AudioSystem::RenderOffline(float* stereo, unsigned frames)
    {
        if (!stereo) return;
        if (m->offline && m->graph) m->graph->Render(stereo, frames);
        else std::fill_n(stereo, 2 * frames, 0.f);
    }

    void AudioSystem::SetSynchronousComparison(bool enabled)
    {
        if (m->offline && !m->world) m->sync = enabled;
    }

    AudioStats AudioSystem::GetStats() const
    {
        auto stats = m->stats;
        stats.duckGain = m->duck;
        if (m->graph)
            for (auto& v : m->graph->voices)
            {
                if (!v.handle) continue;
                if (v.attached) ++stats.active;
                else ++stats.pending;
                if (v.occluded) ++stats.occluded;
            }
        for (auto& b : m->buffers)
        {
            if (b->job) ++stats.jobs;
            if (b->stream)
            {
                ++stats.streams;
                const auto read = b->consumed.load();
                stats.bufferedMs += float(b->written.load() - read) * 1000 / Audio::Rate;
            }
            if (b->written.load()) stats.pcmBytes += b->pcm.size() * sizeof(float);
            stats.underruns += b->underruns.load();
        }
        return stats;
    }
}
