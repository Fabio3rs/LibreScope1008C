#include "benchmarks/compression/codecs.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <zstd.h>
#include <zdict.h>
#include <lz4.h>
#include <lz4hc.h>
#ifndef LIBRESCOPE_EXP_HAS_ZLIB
#define LIBRESCOPE_EXP_HAS_ZLIB 1
#endif
#ifndef LIBRESCOPE_EXP_HAS_LZMA
#define LIBRESCOPE_EXP_HAS_LZMA 1
#endif
#ifndef LIBRESCOPE_EXP_HAS_FLAC
#define LIBRESCOPE_EXP_HAS_FLAC 1
#endif
#if LIBRESCOPE_EXP_HAS_ZLIB
#include <zlib.h>
#endif
#if LIBRESCOPE_EXP_HAS_LZMA
#include <lzma.h>
#endif
#if LIBRESCOPE_EXP_HAS_FLAC
#include <FLAC/format.h>
#include <FLAC/stream_encoder.h>
#include <FLAC/stream_decoder.h>
#endif

namespace hantek::experimental {

namespace {

uint32_t read_le32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t read_le_n(const uint8_t* p, size_t n) noexcept {
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) {
        v |= static_cast<uint64_t>(p[i]) << (8 * i);
    }
    return v;
}

} // namespace

bool parse_codec(std::string_view name, CodecId& out) noexcept {
    if (name == "none") { out = CodecId::None; return true; }
    if (name == "zstd") { out = CodecId::Zstd; return true; }
    if (name == "lz4") { out = CodecId::Lz4; return true; }
    if (name == "lz4hc") { out = CodecId::Lz4Hc; return true; }
    if (name == "zlib") { out = CodecId::Zlib; return true; }
    if (name == "flac") { out = CodecId::Flac; return true; }
    if (name == "lzma2" || name == "xz") { out = CodecId::Lzma2; return true; }
    return false;
}

bool is_codec_available(CodecId codec) noexcept {
    switch (codec) {
    case CodecId::None:
    case CodecId::Zstd:
    case CodecId::Lz4:
    case CodecId::Lz4Hc:
        return true;
    case CodecId::Zlib:
        return LIBRESCOPE_EXP_HAS_ZLIB != 0;
    case CodecId::Lzma2:
        return LIBRESCOPE_EXP_HAS_LZMA != 0;
    case CodecId::Flac:
        return LIBRESCOPE_EXP_HAS_FLAC != 0;
    }
    return false;
}

bool inspect_zstd_stream_blocks(std::span<const uint8_t> data, ZstdInternalBlockStats& stats) {
    constexpr int FRAME_MAGIC_BYTES = 4;
    constexpr int SKIPPABLE_PAYLOAD_LENGTH_BYTES = 4;
    constexpr int SKIPPABLE_FRAME_HEADER_BYTES = FRAME_MAGIC_BYTES + SKIPPABLE_PAYLOAD_LENGTH_BYTES;
    constexpr int BLOCK_HEADER_BYTES = 3;
    constexpr int CONTENT_CHECKSUM_BYTES = 4;
    constexpr size_t FRAME_CONTENT_SIZE_BYTES_BY_FLAG[] = {0, 2, 4, 8};
    stats = {};
    size_t pos = 0;
    while (pos < data.size()) {
        if (pos + FRAME_MAGIC_BYTES > data.size()) {
            return false;
        }
        const uint32_t magic = read_le32(data.data() + pos);
        if (magic >= detail::ZSTD_SKIPPABLE_FIRST_MAGIC && magic <= detail::ZSTD_SKIPPABLE_LAST_MAGIC) {
            if (pos + SKIPPABLE_FRAME_HEADER_BYTES > data.size()) {
                return false;
            }
            const uint32_t skip_len = read_le32(data.data() + pos + FRAME_MAGIC_BYTES);
            pos += SKIPPABLE_FRAME_HEADER_BYTES;
            if (skip_len > data.size() - pos) {
                return false;
            }
            pos += skip_len;
            ++stats.skippable_frames;
            continue;
        }
        if (magic != detail::ZSTD_FRAME_MAGIC) {
            return false;
        }
        ++stats.frames;
        const size_t frame_size = ZSTD_findFrameCompressedSize(data.data() + pos, data.size() - pos);
        if (ZSTD_isError(frame_size) || frame_size > data.size() - pos) {
            return false;
        }
        const size_t frame_end = pos + frame_size;

        // Parse RFC 8878 Frame_Header_Descriptor
        size_t cur = pos + FRAME_MAGIC_BYTES;
        if (cur >= frame_end) {
            return false;
        }
        const uint8_t fhd = data[cur++];
        const uint8_t fcs_flag = (fhd >> 6) & 0x03U;
        const bool single_segment = (fhd >> 5) & 0x01U;
        const bool content_checksum = (fhd >> 2) & 0x01U;
        const uint8_t dict_id_flag = fhd & 0x03U;

        if (!single_segment) {
            if (cur >= frame_end) {
                return false;
            }
            ++cur; // Window_Descriptor
        }
        static constexpr size_t dict_sizes[4] = {0, 1, 2, 4};
        const size_t did_size = dict_sizes[dict_id_flag];
        if (cur + did_size > frame_end) {
            return false;
        }
        cur += did_size;

        const size_t fcs_size = fcs_flag == 0 && single_segment ? 1 : FRAME_CONTENT_SIZE_BYTES_BY_FLAG[fcs_flag];
        if (cur + fcs_size > frame_end) {
            return false;
        }
        cur += fcs_size;

        const size_t blocks_limit = frame_end - (content_checksum ? CONTENT_CHECKSUM_BYTES : 0);
        while (cur < blocks_limit) {
            if (cur + BLOCK_HEADER_BYTES > blocks_limit) {
                return false;
            }
            const uint32_t bh = static_cast<uint32_t>(read_le_n(data.data() + cur, BLOCK_HEADER_BYTES));
            cur += BLOCK_HEADER_BYTES;
            const bool last_block = (bh & 0x01U) != 0;
            const uint32_t block_type = (bh >> 1) & 0x03U;
            const uint32_t block_size = bh >> 3;
            size_t payload_in_stream = 0;
            switch (block_type) {
            case 0: // Raw_Block
                ++stats.raw_blocks;
                stats.raw_block_bytes += block_size;
                payload_in_stream = block_size;
                break;
            case 1: // RLE_Block
                ++stats.rle_blocks;
                stats.rle_block_bytes += block_size;
                payload_in_stream = 1;
                break;
            case 2: // Compressed_Block
                ++stats.compressed_blocks;
                stats.compressed_block_bytes += block_size;
                payload_in_stream = block_size;
                break;
            default:
                ++stats.reserved_blocks;
                return false;
            }
            if (payload_in_stream > blocks_limit - cur) {
                return false;
            }
            cur += payload_in_stream;
            if (last_block) {
                break;
            }
        }
        pos = frame_end;
    }
    return true;
}

struct CodecContext::Impl {
    ZSTD_CCtx* cctx{ZSTD_createCCtx()};
    ZSTD_DCtx* dctx{ZSTD_createDCtx()};
    ZSTD_CDict* cdict{nullptr};
    ZSTD_DDict* ddict{nullptr};
    std::vector<int32_t> flac_pcm;

    ~Impl() {
        if (cdict) {
            ZSTD_freeCDict(cdict);
        }
        if (ddict) {
            ZSTD_freeDDict(ddict);
        }
        if (cctx) {
            ZSTD_freeCCtx(cctx);
        }
        if (dctx) {
            ZSTD_freeDCtx(dctx);
        }
    }
};

CodecContext::CodecContext() : impl_(std::make_unique<Impl>()) {}
CodecContext::~CodecContext() = default;
CodecContext::CodecContext(CodecContext&&) noexcept = default;
CodecContext& CodecContext::operator=(CodecContext&&) noexcept = default;

bool CodecContext::compress(
    CodecId codec,
    int level,
    std::span<const uint8_t> input,
    std::vector<uint8_t>& output,
    int threads,
    bool zstd_checksum) {
    switch (codec) {
    case CodecId::None:
        output.assign(input.begin(), input.end());
        return true;

    case CodecId::Zstd: {
        if (!impl_->cctx) {
            return false;
        }
        ZSTD_CCtx_reset(impl_->cctx, ZSTD_reset_session_only);
        if (ZSTD_isError(ZSTD_CCtx_setParameter(
                impl_->cctx, ZSTD_c_compressionLevel, level))) {
            return false;
        }
        if (ZSTD_isError(ZSTD_CCtx_setParameter(
                impl_->cctx, ZSTD_c_checksumFlag, zstd_checksum ? 1 : 0))) {
            return false;
        }
        const int workers = threads > 1 ? threads : 0;
        (void)ZSTD_CCtx_setParameter(impl_->cctx, ZSTD_c_nbWorkers, workers);
        const size_t bound = ZSTD_compressBound(input.size());
        output.resize(bound);
        const size_t res = ZSTD_compress2(impl_->cctx, output.data(), output.size(), input.data(), input.size());
        if (ZSTD_isError(res)) {
            return false;
        }
        output.resize(res);
        return true;
    }

    case CodecId::Lz4: {
        if (input.size() > static_cast<size_t>(LZ4_MAX_INPUT_SIZE)) {
            return false;
        }
        const int src_sz = static_cast<int>(input.size());
        const int bound = LZ4_compressBound(src_sz);
        output.resize(static_cast<size_t>(bound));
        const int accel = level <= 0 ? 1 : level;
        const int res = LZ4_compress_fast(
            reinterpret_cast<const char*>(input.data()),
            reinterpret_cast<char*>(output.data()),
            src_sz, bound, accel);
        if (res <= 0) {
            return false;
        }
        output.resize(static_cast<size_t>(res));
        return true;
    }

    case CodecId::Lz4Hc: {
        if (input.size() > static_cast<size_t>(LZ4_MAX_INPUT_SIZE)) {
            return false;
        }
        const int src_sz = static_cast<int>(input.size());
        const int bound = LZ4_compressBound(src_sz);
        output.resize(static_cast<size_t>(bound));
        const int hc_level = std::clamp(level, 1, LZ4HC_CLEVEL_MAX);
        const int res = LZ4_compress_HC(
            reinterpret_cast<const char*>(input.data()),
            reinterpret_cast<char*>(output.data()),
            src_sz, bound, hc_level);
        if (res <= 0) {
            return false;
        }
        output.resize(static_cast<size_t>(res));
        return true;
    }

    case CodecId::Zlib: {
#if LIBRESCOPE_EXP_HAS_ZLIB
        uLongf bound = compressBound(static_cast<uLong>(input.size()));
        output.resize(bound);
        const int zlevel = std::clamp(level, 0, 9);
        const int rc = compress2(output.data(), &bound, input.data(), static_cast<uLong>(input.size()), zlevel);
        if (rc != Z_OK) return false;
        output.resize(bound);
        return true;
#else
        (void)level;
        return false;
#endif
    }

    case CodecId::Lzma2: {
#if LIBRESCOPE_EXP_HAS_LZMA
        const size_t bound = lzma_stream_buffer_bound(input.size());
        output.resize(bound);
        size_t out_pos = 0;
        const uint32_t preset = static_cast<uint32_t>(std::clamp(level, 0, 9));
        const lzma_ret rc = lzma_easy_buffer_encode(
            preset, LZMA_CHECK_CRC32, nullptr,
            input.data(), input.size(),
            output.data(), &out_pos, output.size());
        if (rc != LZMA_OK) return false;
        output.resize(out_pos);
        return true;
#else
        (void)level;
        return false;
#endif
    }

    case CodecId::Flac:
        return false; // Use compress_flac_raw16
    }
    return false;
}

bool CodecContext::decompress(
    CodecId codec,
    std::span<const uint8_t> input,
    size_t expected_raw_size,
    std::vector<uint8_t>& output) {
    constexpr size_t kMaxCodecRawBytes = 64ULL * 1024 * 1024;
    if (expected_raw_size > kMaxCodecRawBytes) {
        return false;
    }
    switch (codec) {
    case CodecId::None:
        if (input.size() != expected_raw_size) {
            return false;
        }
        output.assign(input.begin(), input.end());
        return true;

    case CodecId::Zstd: {
        if (!impl_->dctx) {
            return false;
        }
        const unsigned long long fcs = ZSTD_getFrameContentSize(input.data(), input.size());
        if (fcs == ZSTD_CONTENTSIZE_ERROR ||
            (fcs != ZSTD_CONTENTSIZE_UNKNOWN && fcs != expected_raw_size)) {
            return false;
        }
        output.resize(expected_raw_size);
        const size_t res = ZSTD_decompressDCtx(
            impl_->dctx, output.data(), output.size(), input.data(), input.size());
        if (ZSTD_isError(res) || res != expected_raw_size) {
            return false;
        }
        return true;
    }

    case CodecId::Lz4:
    case CodecId::Lz4Hc: {
        if (expected_raw_size > static_cast<size_t>(std::numeric_limits<int>::max()) ||
            input.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
            return false;
        }
        output.resize(expected_raw_size);
        if (expected_raw_size == 0) {
            return input.empty();
        }
        const int res = LZ4_decompress_safe(
            reinterpret_cast<const char*>(input.data()),
            reinterpret_cast<char*>(output.data()),
            static_cast<int>(input.size()),
            static_cast<int>(expected_raw_size));
        return res >= 0 && static_cast<size_t>(res) == expected_raw_size;
    }

    case CodecId::Zlib: {
#if LIBRESCOPE_EXP_HAS_ZLIB
        output.resize(expected_raw_size);
        uLongf dst_len = static_cast<uLongf>(expected_raw_size);
        const int rc = uncompress(output.data(), &dst_len, input.data(), static_cast<uLong>(input.size()));
        return rc == Z_OK && dst_len == expected_raw_size;
#else
        return false;
#endif
    }

    case CodecId::Lzma2: {
#if LIBRESCOPE_EXP_HAS_LZMA
        output.resize(expected_raw_size);
        uint64_t memlimit = 128ULL * 1024 * 1024;
        size_t in_pos = 0;
        size_t out_pos = 0;
        const lzma_ret rc = lzma_stream_buffer_decode(
            &memlimit, 0, nullptr,
            input.data(), &in_pos, input.size(),
            output.data(), &out_pos, output.size());
        return rc == LZMA_OK && in_pos == input.size() && out_pos == expected_raw_size;
#else
        return false;
#endif
    }

    case CodecId::Flac:
        return false; // Use decompress_flac_raw16
    }
    return false;
}

bool CodecContext::set_zstd_dictionary(std::span<const uint8_t> dict_bytes, int level) {
    clear_zstd_dictionary();
    if (dict_bytes.empty()) {
        return true;
    }
    impl_->cdict = ZSTD_createCDict(dict_bytes.data(), dict_bytes.size(), level);
    impl_->ddict = ZSTD_createDDict(dict_bytes.data(), dict_bytes.size());
    return impl_->cdict != nullptr && impl_->ddict != nullptr;
}

void CodecContext::clear_zstd_dictionary() {
    if (impl_->cdict) {
        ZSTD_freeCDict(impl_->cdict);
        impl_->cdict = nullptr;
    }
    if (impl_->ddict) {
        ZSTD_freeDDict(impl_->ddict);
        impl_->ddict = nullptr;
    }
}

bool CodecContext::compress_zstd_dict(std::span<const uint8_t> input, std::vector<uint8_t>& output) {
    if (!impl_->cctx || !impl_->cdict) {
        return false;
    }
    output.resize(ZSTD_compressBound(input.size()));
    const size_t res = ZSTD_compress_usingCDict(
        impl_->cctx, output.data(), output.size(), input.data(), input.size(), impl_->cdict);
    if (ZSTD_isError(res)) {
        return false;
    }
    output.resize(res);
    return true;
}

bool CodecContext::decompress_zstd_dict(std::span<const uint8_t> input, size_t expected_raw_size, std::vector<uint8_t>& output) {
    if (!impl_->dctx || !impl_->ddict) {
        return false;
    }
    output.resize(expected_raw_size);
    const size_t res = ZSTD_decompress_usingDDict(
        impl_->dctx, output.data(), output.size(), input.data(), input.size(), impl_->ddict);
    return !ZSTD_isError(res) && res == expected_raw_size;
}

namespace {

#if LIBRESCOPE_EXP_HAS_FLAC
struct FlacWriteState {
    std::vector<uint8_t>* out;
};

FLAC__StreamEncoderWriteStatus flac_write_cb(
    const FLAC__StreamEncoder*,
    const FLAC__byte buffer[],
    size_t bytes,
    uint32_t,
    uint32_t,
    void* client_data) {
    auto* st = static_cast<FlacWriteState*>(client_data);
    st->out->insert(st->out->end(), buffer, buffer + bytes);
    return FLAC__STREAM_ENCODER_WRITE_STATUS_OK;
}

struct FlacReadState {
    const uint8_t* data;
    size_t size;
    size_t pos;
    uint8_t channels;
    size_t expected_points;
    size_t received_points;
    std::vector<uint16_t>* out_planar;
    bool error;
};

FLAC__StreamDecoderReadStatus flac_read_cb(
    const FLAC__StreamDecoder*,
    FLAC__byte buffer[],
    size_t* bytes,
    void* client_data) {
    auto* st = static_cast<FlacReadState*>(client_data);
    if (*bytes == 0) return FLAC__STREAM_DECODER_READ_STATUS_ABORT;
    const size_t rem = st->size - st->pos;
    if (rem == 0) {
        *bytes = 0;
        return FLAC__STREAM_DECODER_READ_STATUS_END_OF_STREAM;
    }
    const size_t take = std::min(*bytes, rem);
    std::memcpy(buffer, st->data + st->pos, take);
    st->pos += take;
    *bytes = take;
    return FLAC__STREAM_DECODER_READ_STATUS_CONTINUE;
}

FLAC__StreamDecoderWriteStatus flac_decode_write_cb(
    const FLAC__StreamDecoder*,
    const FLAC__Frame* frame,
    const FLAC__int32* const buffer[],
    void* client_data) {
    auto* st = static_cast<FlacReadState*>(client_data);
    if (frame->header.channels != st->channels) {
        st->error = true;
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    const size_t n = frame->header.blocksize;
    if (st->received_points + n > st->expected_points) {
        st->error = true;
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    for (uint8_t ch = 0; ch < st->channels; ++ch) {
        uint16_t* dst = st->out_planar->data() + static_cast<size_t>(ch) * st->expected_points + st->received_points;
        for (size_t i = 0; i < n; ++i) {
            dst[i] = static_cast<uint16_t>(buffer[ch][i] + 2048);
        }
    }
    st->received_points += n;
    return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
}

void flac_error_cb(const FLAC__StreamDecoder*, FLAC__StreamDecoderErrorStatus, void* client_data) {
    static_cast<FlacReadState*>(client_data)->error = true;
}
#endif // LIBRESCOPE_EXP_HAS_FLAC

} // namespace

bool CodecContext::compress_flac_raw16(
    uint8_t channel_count,
    uint32_t sample_rate_hz,
    int level,
    std::span<const uint16_t> planar_samples,
    size_t points_per_channel,
    std::vector<uint8_t>& output) {
#if LIBRESCOPE_EXP_HAS_FLAC
    if (channel_count < 1 || channel_count > 8 || points_per_channel == 0) return false;
    if (planar_samples.size() != static_cast<size_t>(channel_count) * points_per_channel) return false;
    output.clear();

    FLAC__StreamEncoder* enc = FLAC__stream_encoder_new();
    if (!enc) return false;

    const uint32_t clamped_rate = std::clamp<uint32_t>(sample_rate_hz, 1u, FLAC__MAX_SAMPLE_RATE);
    FLAC__stream_encoder_set_channels(enc, channel_count);
    FLAC__stream_encoder_set_bits_per_sample(enc, 12);
    FLAC__stream_encoder_set_sample_rate(enc, clamped_rate);
    FLAC__stream_encoder_set_compression_level(enc, static_cast<uint32_t>(std::clamp(level, 0, 8)));
    FLAC__stream_encoder_set_total_samples_estimate(enc, points_per_channel);
    if (points_per_channel < 16) {
        FLAC__stream_encoder_set_blocksize(enc, 16);
    }

    FlacWriteState st{&output};
    if (FLAC__stream_encoder_init_stream(enc, flac_write_cb, nullptr, nullptr, nullptr, &st) !=
        FLAC__STREAM_ENCODER_INIT_STATUS_OK) {
        FLAC__stream_encoder_delete(enc);
        return false;
    }

    impl_->flac_pcm.resize(points_per_channel * channel_count);
    for (size_t i = 0; i < points_per_channel; ++i) {
        for (uint8_t ch = 0; ch < channel_count; ++ch) {
            const int32_t centered = static_cast<int32_t>(planar_samples[ch * points_per_channel + i]) - 2048;
            impl_->flac_pcm[i * channel_count + ch] = centered;
        }
    }

    const FLAC__bool ok = FLAC__stream_encoder_process_interleaved(
        enc, impl_->flac_pcm.data(), static_cast<uint32_t>(points_per_channel));
    const FLAC__bool fin = ok && FLAC__stream_encoder_finish(enc);
    FLAC__stream_encoder_delete(enc);
    return fin != 0;
#else
    (void)channel_count; (void)sample_rate_hz; (void)level; (void)planar_samples; (void)points_per_channel;
    output.clear();
    return false;
#endif
}

bool CodecContext::decompress_flac_raw16(
    std::span<const uint8_t> input,
    uint8_t expected_channels,
    size_t expected_points_per_channel,
    std::vector<uint16_t>& out_planar) {
#if LIBRESCOPE_EXP_HAS_FLAC
    if (expected_channels < 1 || expected_channels > 8 || expected_points_per_channel == 0) return false;
    out_planar.resize(static_cast<size_t>(expected_channels) * expected_points_per_channel);

    FLAC__StreamDecoder* dec = FLAC__stream_decoder_new();
    if (!dec) return false;

    FlacReadState st{input.data(), input.size(), 0, expected_channels, expected_points_per_channel, 0, &out_planar, false};
    if (FLAC__stream_decoder_init_stream(
            dec, flac_read_cb, nullptr, nullptr, nullptr, nullptr,
            flac_decode_write_cb, nullptr, flac_error_cb, &st) !=
        FLAC__STREAM_DECODER_INIT_STATUS_OK) {
        FLAC__stream_decoder_delete(dec);
        return false;
    }

    const FLAC__bool ok = FLAC__stream_decoder_process_until_end_of_stream(dec);
    const FLAC__bool fin = FLAC__stream_decoder_finish(dec);
    FLAC__stream_decoder_delete(dec);
    return ok && fin && !st.error && st.received_points == expected_points_per_channel;
#else
    (void)input; (void)expected_channels; (void)expected_points_per_channel;
    out_planar.clear();
    return false;
#endif
}

bool train_zstd_dictionary(
    std::span<const uint8_t> concatenated_samples,
    std::span<const size_t> sample_sizes,
    size_t dict_capacity_bytes,
    std::vector<uint8_t>& out_dict) {
    constexpr int MIN_DICTIONARY_CAPACITY_BYTES = 256;
    if (sample_sizes.empty() || dict_capacity_bytes < MIN_DICTIONARY_CAPACITY_BYTES) {
        return false;
    }
    out_dict.resize(dict_capacity_bytes);
    const size_t res = ZDICT_trainFromBuffer(
        out_dict.data(), out_dict.size(),
        concatenated_samples.data(), sample_sizes.data(),
        static_cast<unsigned>(sample_sizes.size()));
    if (ZDICT_isError(res)) {
        return false;
    }
    out_dict.resize(res);
    return true;
}

CodecVersions query_codec_versions() {
    return CodecVersions{
        .zstd = ZSTD_versionString(),
        .lz4 = LZ4_versionString(),
#if LIBRESCOPE_EXP_HAS_ZLIB
        .zlib = zlibVersion(),
#else
        .zlib = "disabled",
#endif
#if LIBRESCOPE_EXP_HAS_LZMA
        .lzma = lzma_version_string(),
#else
        .lzma = "disabled",
#endif
#if LIBRESCOPE_EXP_HAS_FLAC
        .flac = FLAC__VERSION_STRING,
#else
        .flac = "disabled",
#endif
    };
}

} // namespace hantek::experimental
