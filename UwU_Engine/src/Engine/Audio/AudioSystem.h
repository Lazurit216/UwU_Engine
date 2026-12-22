#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include "Engine/ECS/Entity.h"
#include "Engine/Math/Math.h"

namespace UwU_Engine
{
    class World;
    class JobSystem;
    struct AudioSourceComponent;
    enum class AudioBus { SFX, Music };
    using AudioHandle = uint64_t; // Zero means rejected. Never recycled across scenes.

    struct AudioPlayParams
    {
        std::string clip;
        AudioBus bus = AudioBus::SFX;
        float volume = 1, radius = 30;
        int priority = 50;
        bool spatial = true, loop = false, stream = false, duck = false;
    };

    struct AudioStats
    {
        unsigned active = 0, pending = 0, streams = 0, jobs = 0, occluded = 0;
        unsigned requests = 0, rejected = 0, stolen = 0, underruns = 0, errors = 0;
        size_t pcmBytes = 0;
        float bufferedMs = 0, duckGain = 1, maxDecodeMs = 0;
        bool deviceFailed = false;
    };

    class UWU_API AudioSystem
    {
    public:
        static constexpr unsigned VoiceLimit = 32;
        AudioSystem();
        ~AudioSystem();
        AudioSystem(const AudioSystem&) = delete;
        AudioSystem& operator=(const AudioSystem&) = delete;

        // Offline mode uses the identical graph, driven by RenderOffline instead of a device.
        void Initialize(JobSystem& jobs, const std::filesystem::path& assetsRoot, bool offline = false);
        void BeginScene(World& world);
        void Update(float dt);
        void PumpCompletions();
        AudioHandle Play(EntityId owner);
        AudioHandle PlayOneShot(const AudioPlayParams& params, Vector3 position);
        bool Stop(AudioHandle handle);
        void StopSource(EntityId owner);
        void SetBusVolume(AudioBus bus, float gain);
        float BusVolume(AudioBus bus) const;
        void SetEffects(bool echo, bool compressor);
        void SetPaused(bool paused);
        AudioStats GetStats() const;
        void EndScene();
        void Shutdown();
        void RenderOffline(float* stereo, unsigned frames);
        void SetSynchronousComparison(bool enabled);
    private:
        struct Impl;
        std::unique_ptr<Impl> m;
    };
}
