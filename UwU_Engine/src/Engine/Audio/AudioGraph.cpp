#include "uwupch.h"
#include "AudioInternal.h"

namespace UwU_Engine::Audio
{
    bool Node::Init(ma_node_graph& graph, const ma_node_vtable& table, ma_node* destination)
    {
        const ma_uint32 channels = 2;
        auto cfg = ma_node_config_init();
        cfg.vtable = &table;
        cfg.pInputChannels = cfg.pOutputChannels = &channels;
        initialized = ma_node_init(&graph, &cfg, nullptr, &base) == MA_SUCCESS;
        return initialized && (!destination || ma_node_attach_output_bus(&base, 0, destination, 0) == MA_SUCCESS);
    }

    void Node::Destroy()
    {
        if (initialized) ma_node_uninit(&base, nullptr);
        initialized = false;
    }

    void Voice::Process(ma_node* node, const float**, ma_uint32*, float** output, ma_uint32* count)
    {
        auto& v = *static_cast<Voice*>(reinterpret_cast<Node*>(node));
        auto& b = *v.data;
        auto* out = output[0];
        const float left = v.left.load(), right = v.right.load(), cutoff = v.filter.load();
        const bool ended = b.eof.load();
        const auto written = b.written.load();
        ma_uint32 i = 0;
        for (; i < *count; ++i)
        {
            if (v.cursor == written)
            {
                if (!b.stream && v.params.loop && written) v.cursor = 0;
                else break;
            }
            const auto offset = 2 * (b.stream ? v.cursor % Capacity : v.cursor);
            float l = b.pcm[offset], r = b.pcm[offset + 1];
            if (v.params.spatial) l = r = (l + r) * 0.5f;
            v.gainL += (left - v.gainL) * 0.004f;
            v.gainR += (right - v.gainR) * 0.004f;
            v.coefficient += (cutoff - v.coefficient) * 0.002f;
            v.lowL += v.coefficient * (l - v.lowL);
            v.lowR += v.coefficient * (r - v.lowR);
            out[i * 2] = v.lowL * v.gainL;
            out[i * 2 + 1] = v.lowR * v.gainR;
            ++v.cursor;
        }
        if (b.stream) b.consumed.store(v.cursor);
        if (i < *count)
        {
            std::fill(out + 2 * i, out + 2 * *count, 0.f);
            if (ended) v.finished.store(true);
            else ++b.underruns;
        }
    }

    void Effect::Process(ma_node* node, const float** input, ma_uint32*, float** output, ma_uint32* count)
    {
        auto& e = *static_cast<Effect*>(reinterpret_cast<Node*>(node));
        const float target = e.target.load();
        for (ma_uint32 i = 0; i < *count; ++i)
        {
            float l = input[0][i * 2], r = input[0][i * 2 + 1];
            e.mix += (target - e.mix) * 0.003f;
            if (e.kind == Echo)
            {
                auto& dl = e.delay[e.index];
                auto& dr = e.delay[e.index + 1];
                const float wetL = dl, wetR = dr;
                dl = l + wetL * 0.27f;
                dr = r + wetR * 0.27f;
                l += wetL * e.mix * 0.36f;
                r += wetR * e.mix * 0.36f;
                e.index = (e.index + 2) % e.delay.size();
            }
            else if (e.kind == Compressor)
            {
                const float peak = std::max(std::abs(l), std::abs(r));
                e.envelope += (peak - e.envelope) * (peak > e.envelope ? 0.06f : 0.0004f);
                const float gain = 1 - e.mix * 0.8f * (1 - 0.23f / std::max(e.envelope, 0.23f));
                l *= gain;
                r *= gain;
            }
            else
            {
                l *= e.mix;
                r *= e.mix;
            }
            output[0][2 * i] = l;
            output[0][2 * i + 1] = r;
        }
    }

    bool Graph::Init(bool offline)
    {
        static const ma_node_vtable source{Voice::Process, nullptr, 0, 1, 0};
        static const ma_node_vtable effect{Effect::Process, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};
        auto config = ma_node_graph_config_init(2);
        if (ma_node_graph_init(&config, nullptr, &graph) != MA_SUCCESS) return false;
        initialized = true;
        music.kind = Effect::Music;
        echo.kind = Effect::Echo;
        compressor.kind = Effect::Compressor;
        echo.delay.resize(2 * Rate * 180 / 1000);
        auto* end = ma_node_graph_get_endpoint(&graph);
        if (!music.Init(graph, effect, end) || !sfx.Init(graph, effect, end) ||
            !compressor.Init(graph, effect, &sfx.base) || !echo.Init(graph, effect, &compressor.base))
            return false;
        for (auto& v : voices)
            if (!v.Init(graph, source)) return false;
        if (offline) return true;

        auto cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = 2;
        cfg.sampleRate = Rate;
        cfg.pUserData = this;
        cfg.dataCallback = [](ma_device* device, void* out, const void*, ma_uint32 frames) {
            static_cast<Graph*>(device->pUserData)->Render(static_cast<float*>(out), frames);
        };
        cfg.notificationCallback = [](const ma_device_notification* n) {
            if (n->type == ma_device_notification_type_stopped)
                static_cast<Graph*>(n->pDevice->pUserData)->lost.store(true);
        };
        deviceReady = ma_device_init(nullptr, &cfg, &device) == MA_SUCCESS;
        return deviceReady && device.pContext->backend != ma_backend_null && ma_device_start(&device) == MA_SUCCESS;
    }

    void Graph::Render(float* stereo, unsigned frames)
    {
        if (paused.load() || ma_node_graph_read_pcm_frames(&graph, stereo, frames, nullptr) != MA_SUCCESS)
            std::fill_n(stereo, frames * 2, 0.f);
        else
            for (unsigned i = 0; i < 2 * frames; ++i) stereo[i] = std::clamp(stereo[i], -1.f, 1.f);
    }

    bool Graph::Attach(Voice& v)
    {
        v.cursor = 0;
        v.gainL = v.gainR = v.lowL = v.lowR = 0;
        v.coefficient = 1;
        v.finished.store(false);
        auto* bus = v.params.bus == AudioBus::Music ? &music.base : &echo.base;
        v.attached = ma_node_attach_output_bus(&v.base, 0, bus, 0) == MA_SUCCESS;
        return v.attached;
    }

    void Graph::Release(Voice& v)
    {
        // Detach waits until this node's callback has left, before PCM or parameters change.
        if (v.attached) ma_node_detach_output_bus(&v.base, 0);
        v.attached = false;
        v.handle = 0;
        v.data.reset();
    }

    Graph::~Graph()
    {
        if (deviceReady) ma_device_uninit(&device);
        for (auto& v : voices) v.Destroy();
        echo.Destroy();
        compressor.Destroy();
        sfx.Destroy();
        music.Destroy();
        if (initialized) ma_node_graph_uninit(&graph, nullptr);
    }
}
