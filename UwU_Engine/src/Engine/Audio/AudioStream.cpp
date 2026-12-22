#include "uwupch.h"
#include "AudioInternal.h"

namespace UwU_Engine::Audio
{
    Buffer::~Buffer()
    {
        if (opened) ma_decoder_uninit(&decoder);
    }

    bool Buffer::NeedsData() const
    {
        if (job || eof || cancelled || !error.empty()) return false;
        return !stream || written.load() - consumed.load() <= Capacity - Block;
    }

    void Buffer::Decode()
    {
        if (cancelled) return;
        if (!opened)
        {
            // Resolve symlinks off the game thread, before opening the file.
            auto resolved = std::filesystem::canonical(root / path);
            auto relative = resolved.lexically_relative(std::filesystem::canonical(root));
            if (relative.empty() || *relative.begin() == "..")
                throw std::runtime_error("clip outside Assets");
            auto cfg = ma_decoder_config_init(ma_format_f32, 2, Rate);
            const auto result = ma_decoder_init_file_w(resolved.c_str(), &cfg, &decoder);
            if (result != MA_SUCCESS) throw std::runtime_error(ma_result_description(result));
            opened = true;
            if (stream) pcm.resize(2 * Capacity);
        }
        if (!stream)
        {
            ma_uint64 length = 0;
            if (ma_decoder_get_length_in_pcm_frames(&decoder, &length) != MA_SUCCESS || length > ClipLimit)
                throw std::runtime_error("clip too long or length unknown, enable streaming");
            if (!length) throw std::runtime_error("empty clip");
            pcm.resize(2 * length);
            ma_uint64 n = 0;
            auto result = ma_decoder_read_pcm_frames(&decoder, pcm.data(), length, &n);
            if ((result != MA_SUCCESS && result != MA_AT_END) || !n)
                throw std::runtime_error("cannot decode clip");
            ma_decoder_uninit(&decoder);
            opened = false;
            written.store(n);
            eof.store(true);
            return;
        }

        // Publish only complete blocks, except for the final partial block at EOF.
        const auto start = written.load();
        ma_uint64 filled = 0;
        bool rewound = false;
        while (filled < Block && !cancelled)
        {
            ma_uint64 n = 0;
            auto result = ma_decoder_read_pcm_frames(&decoder,
                pcm.data() + 2 * (start % Capacity + filled), Block - filled, &n);
            if (result != MA_SUCCESS && result != MA_AT_END)
                throw std::runtime_error(ma_result_description(result));
            filled += n;
            if (filled == Block) break;
            if (!n && rewound) throw std::runtime_error("empty or unseekable stream");
            if (!loop)
            {
                if (!start && !filled) throw std::runtime_error("empty stream");
                written.store(start + filled);
                eof.store(true);
                return;
            }
            if (ma_decoder_seek_to_pcm_frame(&decoder, 0) != MA_SUCCESS)
                throw std::runtime_error("cannot loop stream");
            rewound = true;
        }
        if (!cancelled) written.store(start + filled);
    }
}
