#pragma once
#include "AudioSystem.h"
#include "Engine/Jobs/JobSystem.h"
#include <miniaudio.h>
#include <array>
#include <atomic>
#include <vector>

namespace UwU_Engine::Audio
{
    constexpr unsigned Rate = 48000, Block = Rate / 4, Capacity = Block * 4;
    constexpr size_t ClipLimit = Rate * 10; // frames, use streaming for longer clips
    struct Buffer
    {
        std::filesystem::path path, root;
        std::string label;
        bool stream = false, loop = false;
        std::vector<float> pcm;
        ma_decoder decoder{};
        bool opened = false;
        std::atomic<bool> cancelled{false}, eof{false};
        // One writer per decoder, one reader per stream. Counters are in stereo frames.
        std::atomic<uint64_t> written{0}, consumed{0};
        std::atomic<unsigned> underruns{0};
        JobSystem::Handle job;
        std::string error;
        float decodeMs = 0;
        ~Buffer();
        void Decode();
        bool NeedsData() const;
    };

    struct Node
    {
        ma_node_base base{};
        bool initialized = false;
        bool Init(ma_node_graph& graph, const ma_node_vtable& table, ma_node* destination = nullptr);
        void Destroy();
    };
    struct Voice : Node
    {
        AudioHandle handle = 0;
        EntityId owner = kInvalidEntity;
        AudioPlayParams params;
        Vector3 position{};
        std::shared_ptr<Buffer> data;
        bool attached = false, occluded = false;
        std::atomic<bool> finished{false};
        std::atomic<float> left{0}, right{0}, filter{1};
        // Callback-owned until the main thread detaches this node.
        uint64_t cursor = 0;
        float gainL = 0, gainR = 0, lowL = 0, lowR = 0, coefficient = 1;
        static void Process(ma_node*, const float**, ma_uint32*, float**, ma_uint32*);
    };
    struct Effect : Node
    {
        enum Kind { Music, Sfx, Echo, Compressor } kind = Sfx;
        std::atomic<float> target{1};
        float mix = 1, envelope = 0;
        std::vector<float> delay;
        size_t index = 0;
        static void Process(ma_node*, const float**, ma_uint32*, float**, ma_uint32*);
    };
    struct Graph
    {
        ma_node_graph graph{};
        ma_device device{};
        bool initialized = false, deviceReady = false;
        std::atomic<bool> paused{false}, lost{false};
        std::array<Voice, AudioSystem::VoiceLimit> voices;
        Effect music, sfx, echo, compressor;
        ~Graph();
        bool Init(bool offline);
        bool Attach(Voice& voice);
        void Release(Voice& voice);
        void Render(float* stereo, unsigned frames);
    };
}
