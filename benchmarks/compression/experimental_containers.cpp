#include "benchmarks/compression/experimental_containers.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <fstream>
#include <zstd.h>

namespace hantek::experimental {

namespace {

using Clock = std::chrono::steady_clock;

constexpr double NANOSECONDS_PER_SECOND = 1e9;
constexpr int RESYNC_SCAN_BUFFER_BYTES = 64 * 1024;
constexpr uint32_t kZstdSeekTableMagic = 0x184D2A5EU;
constexpr uint32_t kZstdSeekableFooterMagic = 0x8F92EAB1U;
constexpr int SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES = sizeof(uint32_t);
constexpr int SKIPPABLE_HEADER_BYTES = SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES + sizeof(uint32_t);
constexpr int SEEK_ENTRY_DECOMPRESSED_SIZE_OFFSET_BYTES = sizeof(uint32_t);
constexpr int SEEK_ENTRY_BYTES = SEEK_ENTRY_DECOMPRESSED_SIZE_OFFSET_BYTES + sizeof(uint32_t);
constexpr int SEEK_ENTRY_WITH_CHECKSUM_BYTES = SEEK_ENTRY_BYTES + sizeof(uint32_t);
constexpr int SEEK_DESCRIPTOR_OFFSET_BYTES = sizeof(uint32_t);
constexpr int SEEK_MAGIC_OFFSET_BYTES = SEEK_DESCRIPTOR_OFFSET_BYTES + sizeof(uint8_t);
constexpr int SEEK_FOOTER_BYTES = SEEK_MAGIC_OFFSET_BYTES + sizeof(uint32_t);
constexpr unsigned SEEK_DESCRIPTOR_CHECKSUM_FLAG = 0x80U;
constexpr unsigned SEEK_DESCRIPTOR_UNSUPPORTED_MASK = 0x7FU;
constexpr int ARCH_D_CHECKPOINT_COUNT_BYTES = sizeof(uint32_t);
constexpr int ARCH_D_CHECKPOINT_CRC_BYTES = sizeof(uint32_t);
constexpr uint32_t ARCH_E_MAX_LSREC_TRAILER_BYTES = 256;

void write_le32(uint8_t* dst, uint32_t v) noexcept {
    dst[0] = static_cast<uint8_t>(v & 0xFFU);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
}

uint32_t read_le32(const uint8_t* src) noexcept {
    return static_cast<uint32_t>(src[0]) |
           (static_cast<uint32_t>(src[1]) << 8) |
           (static_cast<uint32_t>(src[2]) << 16) |
           (static_cast<uint32_t>(src[3]) << 24);
}

bool write_skippable_to_stream(std::ofstream& os, uint32_t magic, std::span<const uint8_t> payload) {
    uint8_t hdr[SKIPPABLE_HEADER_BYTES];
    write_le32(hdr, magic);
    write_le32(hdr + SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES, static_cast<uint32_t>(payload.size()));
    os.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    if (!payload.empty()) {
        os.write(reinterpret_cast<const char*>(payload.data()), payload.size());
    }
    return static_cast<bool>(os);
}

bool parse_lsrec_blocks_from_buffer(
    std::span<const uint8_t> raw_bytes,
    const recording::CaptureFileHeader& file_hdr,
    std::vector<recording::BlockHeader>& out_headers,
    std::vector<std::pair<size_t, size_t>>& out_payload_ranges) {
    out_headers.clear();
    out_payload_ranges.clear();
    size_t pos = 0;
    while (pos < raw_bytes.size()) {
        const size_t rem = raw_bytes.size() - pos;
        if (rem >= recording::USB_GAP_TRAILER.size() &&
            std::memcmp(raw_bytes.data() + pos, recording::USB_GAP_TRAILER.data(), recording::USB_GAP_TRAILER.size()) == 0) {
            break;
        }
        if (rem >= recording::CAPTURE_TRAILER_MAGIC.size() &&
            std::memcmp(raw_bytes.data() + pos, recording::CAPTURE_TRAILER_MAGIC.data(), recording::CAPTURE_TRAILER_MAGIC.size()) == 0) {
            break;
        }
        if (rem < sizeof(recording::BlockHeader)) {
            return false;
        }
        recording::BlockHeader bh{};
        std::memcpy(&bh, raw_bytes.data() + pos, sizeof(bh));
        if (bh.sync_marker != recording::BLOCK_SYNC_MARKER ||
            bh.payload_bytes > recording::MAX_BLOCK_PAYLOAD_BYTES ||
            sizeof(bh) + bh.payload_bytes > rem) {
            return false;
        }
        const uint32_t crc = recording::Crc32::calculate(
            raw_bytes.subspan(pos + sizeof(bh), bh.payload_bytes),
            recording::block_crc_seed(file_hdr.version, bh));
        if (crc != bh.block_crc32) {
            return false;
        }
        out_headers.push_back(bh);
        out_payload_ranges.emplace_back(pos + sizeof(bh), bh.payload_bytes);
        pos += sizeof(bh) + bh.payload_bytes;
    }
    return true;
}

core::SampleBatch decode_block_to_batch(
    const RawLsrecHeaderInfo& hdr_info,
    const recording::BlockHeader& bh,
    std::span<const uint8_t> payload) {
    core::SampleBatch batch{};
    const uint64_t seq = bh.seq_id;
    const uint64_t ts = bh.timestamp_ns;
    batch.sequence_id = seq;
    batch.host_timestamp_ns = ts;
    batch.timestamp_seconds = static_cast<double>(ts) / NANOSECONDS_PER_SECOND;
    batch.source = core::SignalSource::RecordingReplay;
    const bool extended = recording::has_extended_capture_header(hdr_info.fixed.version);
    batch.sample_rate_hz = (extended && (hdr_info.fixed.reserved_flags & recording::HAS_CHANNEL_RATE))
        ? hdr_info.fixed.channel_rate_hz : hdr_info.fixed.sample_rate_hz;
    batch.time_quality = hdr_info.fixed.version >= recording::CAPTURE_FORMAT_VERSION_3
        ? recording::decode_block_time_quality(bh.flags) : core::TimeQuality::InterpolatedOrInferred;
    batch.has_discontinuity = (bh.flags & recording::Flag_GapDetected) != 0;

    const bool raw = extended &&
                     hdr_info.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_bytes = raw ? sizeof(uint16_t) : sizeof(float);
    const size_t ch_bytes = static_cast<size_t>(bh.points_per_channel) * sample_bytes;
    size_t offset = 0;
    for (size_t ch = 0; ch < recording::CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (!(bh.channel_mask & (1U << ch))) {
            continue;
        }
        if (offset + ch_bytes > payload.size()) {
            break;
        }
        if (raw) {
            batch.raw_channels[ch].resize(bh.points_per_channel);
            std::memcpy(batch.raw_channels[ch].data(), payload.data() + offset, ch_bytes);
            if (hdr_info.transforms) {
                batch.transforms[ch] =
                    hdr_info.transforms->channels[ch].to_transform();
            }
        } else {
            batch.channels[ch].resize(bh.points_per_channel);
            std::memcpy(batch.channels[ch].data(), payload.data() + offset, ch_bytes);
        }
        offset += ch_bytes;
    }
    if (bh.trailing_adc_words > 0 && offset + bh.trailing_adc_words * sizeof(uint16_t) <= payload.size()) {
        batch.trailing_adc_words.resize(bh.trailing_adc_words);
        std::memcpy(batch.trailing_adc_words.data(), payload.data() + offset, bh.trailing_adc_words * sizeof(uint16_t));
        batch.physical_scan_width = bh.physical_scan_width;
    }
    return batch;
}

uint32_t arch_e_header_crc(const ArchEChunkHeader& h) noexcept {
    return recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&h), offsetof(ArchEChunkHeader, header_crc32)});
}

uint32_t arch_e_footer_crc(const ArchEFooter& f) noexcept {
    return recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&f), offsetof(ArchEFooter, footer_crc32)});
}

} // namespace

// ============================================================================
// Architecture B
// ============================================================================
bool compress_file_arch_b(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_zst,
    int level,
    int threads,
    bool checksum,
    ContainerBuildStats& stats) {
    stats = {};
    const auto t0 = Clock::now();

    std::ifstream is(input_lsrec, std::ios::binary);
    std::ofstream os(output_zst, std::ios::binary | std::ios::trunc);
    if (!is || !os) {
        return false;
    }

    ZSTD_CCtx* cctx = ZSTD_createCCtx();
    if (!cctx) {
        return false;
    }
    (void)ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, level);
    (void)ZSTD_CCtx_setParameter(cctx, ZSTD_c_checksumFlag, checksum ? 1 : 0);
    if (threads > 1) {
        (void)ZSTD_CCtx_setParameter(cctx, ZSTD_c_nbWorkers, threads);
    }

    std::vector<uint8_t> in_buf(ZSTD_CStreamInSize());
    std::vector<uint8_t> out_buf(ZSTD_CStreamOutSize());
    uint64_t total_in = 0;
    uint64_t total_out = 0;

    for (;;) {
        is.read(reinterpret_cast<char*>(in_buf.data()), in_buf.size());
        const size_t read_sz = static_cast<size_t>(is.gcount());
        total_in += read_sz;
        const bool last = (read_sz < in_buf.size()) || is.eof();
        ZSTD_inBuffer input{in_buf.data(), read_sz, 0};
        const ZSTD_EndDirective mode = last ? ZSTD_e_end : ZSTD_e_continue;
        size_t remaining = 0;
        do {
            ZSTD_outBuffer output{out_buf.data(), out_buf.size(), 0};
            remaining = ZSTD_compressStream2(cctx, &output, &input, mode);
            if (ZSTD_isError(remaining)) {
                ZSTD_freeCCtx(cctx);
                return false;
            }
            if (output.pos > 0) {
                os.write(reinterpret_cast<const char*>(out_buf.data()), output.pos);
                if (!os) {
                    ZSTD_freeCCtx(cctx);
                    return false;
                }
                total_out += output.pos;
            }
        } while (mode == ZSTD_e_end ? (remaining != 0) : (input.pos < input.size));
        if (last) {
            break;
        }
    }

    ZSTD_freeCCtx(cctx);
    os.flush();
    stats.original_bytes = total_in;
    stats.compressed_bytes = total_out;
    stats.chunk_count = 1;
    stats.build_wall_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return static_cast<bool>(os);
}

bool decompress_file_arch_b(
    const std::filesystem::path& input_zst,
    const std::filesystem::path& output_lsrec) {
    std::ifstream is(input_zst, std::ios::binary);
    std::ofstream os(output_lsrec, std::ios::binary | std::ios::trunc);
    if (!is || !os) {
        return false;
    }

    ZSTD_DCtx* dctx = ZSTD_createDCtx();
    if (!dctx) {
        return false;
    }
    std::vector<uint8_t> in_buf(ZSTD_DStreamInSize());
    std::vector<uint8_t> out_buf(ZSTD_DStreamOutSize());
    size_t last_ret = 0;

    for (;;) {
        is.read(reinterpret_cast<char*>(in_buf.data()), in_buf.size());
        const size_t read_sz = static_cast<size_t>(is.gcount());
        if (read_sz == 0) {
            break;
        }
        ZSTD_inBuffer input{in_buf.data(), read_sz, 0};
        while (input.pos < input.size) {
            ZSTD_outBuffer output{out_buf.data(), out_buf.size(), 0};
            last_ret = ZSTD_decompressStream(dctx, &output, &input);
            if (ZSTD_isError(last_ret)) {
                ZSTD_freeDCtx(dctx);
                return false;
            }
            if (output.pos > 0) {
                os.write(reinterpret_cast<const char*>(out_buf.data()), output.pos);
                if (!os) {
                    ZSTD_freeDCtx(dctx);
                    return false;
                }
            }
        }
    }
    ZSTD_freeDCtx(dctx);
    os.flush();
    return last_ret == 0 && static_cast<bool>(os);
}

// ============================================================================
// Architecture C: Zstd Seekable Format
// ============================================================================
bool compress_file_arch_c(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_zst,
    int level,
    size_t target_chunk_bytes,
    bool zstd_checksum,
    ContainerBuildStats& stats,
    size_t* out_seek_table_bytes) {
    stats = {};
    if (target_chunk_bytes == 0) {
        return false;
    }
    const auto t0 = Clock::now();

    std::ifstream is(input_lsrec, std::ios::binary);
    std::ofstream os(output_zst, std::ios::binary | std::ios::trunc);
    if (!is || !os) {
        return false;
    }

    CodecContext codec;
    std::vector<uint8_t> chunk_buf(target_chunk_bytes);
    std::vector<uint8_t> comp_buf;
    std::vector<std::pair<uint32_t, uint32_t>> seek_entries;

    for (;;) {
        is.read(reinterpret_cast<char*>(chunk_buf.data()), chunk_buf.size());
        const size_t read_sz = static_cast<size_t>(is.gcount());
        if (read_sz == 0) {
            break;
        }

        if (!codec.compress(CodecId::Zstd, level, std::span(chunk_buf).first(read_sz), comp_buf, 1, zstd_checksum)) {
            return false;
        }
        os.write(reinterpret_cast<const char*>(comp_buf.data()), comp_buf.size());
        if (!os) {
            return false;
        }

        seek_entries.emplace_back(static_cast<uint32_t>(comp_buf.size()), static_cast<uint32_t>(read_sz));
        stats.original_bytes += read_sz;
        stats.compressed_bytes += comp_buf.size();
        ++stats.chunk_count;
    }

    // Build Seek Table Skippable Frame (0x184D2A5E)
    const size_t table_payload_bytes = seek_entries.size() * SEEK_ENTRY_BYTES + SEEK_FOOTER_BYTES;
    std::vector<uint8_t> table_payload(table_payload_bytes);
    for (size_t i = 0; i < seek_entries.size(); ++i) {
        auto* entry = table_payload.data() + i * SEEK_ENTRY_BYTES;
        write_le32(entry, seek_entries[i].first);
        write_le32(entry + SEEK_ENTRY_DECOMPRESSED_SIZE_OFFSET_BYTES, seek_entries[i].second);
    }
    const size_t footer_off = seek_entries.size() * SEEK_ENTRY_BYTES;
    write_le32(table_payload.data() + footer_off, static_cast<uint32_t>(seek_entries.size()));
    table_payload[footer_off + SEEK_DESCRIPTOR_OFFSET_BYTES] = 0; // Checksum_Flag = 0
    write_le32(table_payload.data() + footer_off + SEEK_MAGIC_OFFSET_BYTES, kZstdSeekableFooterMagic);

    if (!write_skippable_to_stream(os, kZstdSeekTableMagic, table_payload)) {
        return false;
    }
    os.flush();
    if (!os) {
        return false;
    }

    const size_t skippable_total = SKIPPABLE_HEADER_BYTES + table_payload_bytes;
    stats.metadata_bytes = skippable_total;
    stats.compressed_bytes += skippable_total;
    if (out_seek_table_bytes) {
        *out_seek_table_bytes = skippable_total;
    }
    stats.build_wall_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return true;
}

struct ArchCReader::Impl {
    std::ifstream file;
    uint64_t file_size{0};
    CodecContext codec;
};

ArchCReader::ArchCReader() : impl_(std::make_unique<Impl>()) {}
ArchCReader::~ArchCReader() = default;

void ArchCReader::close() {
    if (impl_->file.is_open()) {
        impl_->file.close();
    }
    impl_->file_size = 0;
    used_seek_table_ = false;
    seek_table_bytes_ = 0;
    frames_.clear();
    lsrec_map_.clear();
    lsrec_header_ = {};
}

uint64_t ArchCReader::total_decompressed_bytes() const noexcept {
    if (frames_.empty()) {
        return 0;
    }
    return frames_.back().decompressed_offset + frames_.back().decompressed_size;
}

size_t ArchCReader::index_memory_bytes() const noexcept {
    return frames_.capacity() * sizeof(SeekableFrameEntry) +
           lsrec_map_.capacity() * sizeof(SeekableLsrecBlockMap);
}

bool ArchCReader::open(const std::filesystem::path& path, bool allow_scan_fallback) {
    close();
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz < 4) {
        return false;
    }

    impl_->file.open(path, std::ios::binary);
    if (!impl_->file) {
        return false;
    }
    impl_->file_size = fsz;

    // 1. Try reading Zstd Seekable Footer at EOF (last 9 bytes)
    if (fsz >= SKIPPABLE_HEADER_BYTES + SEEK_FOOTER_BYTES) {
        uint8_t footer[SEEK_FOOTER_BYTES];
        impl_->file.seekg(static_cast<std::streamoff>(fsz - SEEK_FOOTER_BYTES), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(footer), sizeof(footer));
        if (impl_->file && read_le32(footer + SEEK_MAGIC_OFFSET_BYTES) == kZstdSeekableFooterMagic) {
            const uint32_t num_frames = read_le32(footer);
            const uint8_t desc = footer[SEEK_DESCRIPTOR_OFFSET_BYTES];
            const bool has_entry_checksum = (desc & SEEK_DESCRIPTOR_CHECKSUM_FLAG) != 0;
            const size_t entry_size = has_entry_checksum ? SEEK_ENTRY_WITH_CHECKSUM_BYTES : SEEK_ENTRY_BYTES;
            if ((desc & SEEK_DESCRIPTOR_UNSUPPORTED_MASK) == 0 && num_frames <= kMaxSafeIndexEntries) {
                const uint64_t payload_sz = static_cast<uint64_t>(num_frames) * entry_size + SEEK_FOOTER_BYTES;
                if (payload_sz + SKIPPABLE_HEADER_BYTES <= fsz) {
                    const uint64_t skip_off = fsz - payload_sz - SKIPPABLE_HEADER_BYTES;
                    uint8_t skip_hdr[SKIPPABLE_HEADER_BYTES];
                    impl_->file.seekg(static_cast<std::streamoff>(skip_off), std::ios::beg);
                    impl_->file.read(reinterpret_cast<char*>(skip_hdr), sizeof(skip_hdr));
                    if (impl_->file && read_le32(skip_hdr) == kZstdSeekTableMagic &&
                        read_le32(skip_hdr + SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES) == payload_sz) {
                        std::vector<uint8_t> table(static_cast<size_t>(num_frames) * entry_size);
                        if (!table.empty()) {
                            impl_->file.read(reinterpret_cast<char*>(table.data()), table.size());
                        }
                        if (impl_->file) {
                            frames_.reserve(num_frames);
                            uint64_t comp_off = 0;
                            uint64_t dec_off = 0;
                            bool ok = true;
                            for (uint32_t i = 0; i < num_frames; ++i) {
                                const uint32_t c_sz = read_le32(table.data() + i * entry_size);
                                const uint32_t d_sz = read_le32(
                                    table.data() + i * entry_size + SEEK_ENTRY_DECOMPRESSED_SIZE_OFFSET_BYTES);
                                if (c_sz == 0 || d_sz > kMaxSafeFrameBytes || comp_off + c_sz > skip_off) {
                                    ok = false;
                                    break;
                                }
                                frames_.push_back({comp_off, c_sz, dec_off, d_sz});
                                comp_off += c_sz;
                                dec_off += d_sz;
                            }
                            if (ok) {
                                used_seek_table_ = true;
                                seek_table_bytes_ = static_cast<size_t>(payload_sz + SKIPPABLE_HEADER_BYTES);
                                return true;
                            }
                            frames_.clear();
                        }
                    }
                }
            }
        }
    }

    if (!allow_scan_fallback) {
        return false;
    }

    // 2. Missing/corrupt seek table fallback: scan frames linearly without decompressing payloads.
    // Note: ZSTD_findFrameCompressedSize requires reading the compressed frame prefix or frame into memory.
    // We read frame header + blocks incrementally by probing frame boundaries.
    impl_->file.clear();
    uint64_t comp_off = 0;
    uint64_t dec_off = 0;
    std::vector<uint8_t> probe;
    while (comp_off + 4 <= fsz && frames_.size() < kMaxSafeIndexEntries) {
        uint8_t magic_buf[SKIPPABLE_HEADER_BYTES];
        impl_->file.seekg(static_cast<std::streamoff>(comp_off), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(magic_buf), 4);
        if (!impl_->file) {
            break;
        }
        const uint32_t magic = read_le32(magic_buf);
        if (magic >= detail::ZSTD_SKIPPABLE_FIRST_MAGIC && magic <= detail::ZSTD_SKIPPABLE_LAST_MAGIC) {
            if (comp_off + SKIPPABLE_HEADER_BYTES > fsz) {
                break;
            }
            impl_->file.read(reinterpret_cast<char*>(magic_buf + SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES),
                             sizeof(uint32_t));
            if (!impl_->file) {
                break;
            }
            const uint32_t skip_len = read_le32(magic_buf + SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES);
            if (comp_off + SKIPPABLE_HEADER_BYTES + skip_len > fsz) {
                break;
            }
            comp_off += SKIPPABLE_HEADER_BYTES + skip_len;
            continue;
        }
        if (magic != detail::ZSTD_FRAME_MAGIC) {
            break;
        }

        constexpr int INITIAL_FRAME_PROBE_BYTES = 256 * 1024;
        constexpr int MIN_FRAME_PROBE_BYTES = 6;
        // Read in bounded sliding increments so missing-seek-table scan is O(N).
        size_t read_window = static_cast<size_t>(std::min<uint64_t>(INITIAL_FRAME_PROBE_BYTES, fsz - comp_off));
        size_t frame_sz = 0;
        for (;;) {
            probe.resize(read_window);
            impl_->file.seekg(static_cast<std::streamoff>(comp_off), std::ios::beg);
            impl_->file.read(reinterpret_cast<char*>(probe.data()), read_window);
            const size_t got = static_cast<size_t>(impl_->file.gcount());
            impl_->file.clear();
            if (got < MIN_FRAME_PROBE_BYTES) {
                frame_sz = ZSTD_CONTENTSIZE_ERROR;
                break;
            }
            frame_sz = ZSTD_findFrameCompressedSize(probe.data(), got);
            if (!ZSTD_isError(frame_sz) && frame_sz <= got) {
                break;
            }
            if (got == fsz - comp_off || read_window >= kMaxSafeFrameBytes) {
                frame_sz = ZSTD_CONTENTSIZE_ERROR;
                break;
            }
            read_window = static_cast<size_t>(std::min<uint64_t>(
                std::min<uint64_t>(read_window * 2, kMaxSafeFrameBytes), fsz - comp_off));
        }
        if (ZSTD_isError(frame_sz)) {
            break;
        }

        unsigned long long dec_sz = ZSTD_getFrameContentSize(probe.data(), frame_sz);
        if (dec_sz == ZSTD_CONTENTSIZE_ERROR || dec_sz == ZSTD_CONTENTSIZE_UNKNOWN) {
            // Fallback: test decompress frame to learn exact size and verify integrity
            ZSTD_DCtx* dctx = ZSTD_createDCtx();
            constexpr int DECODE_PROBE_BUFFER_BYTES = 64 * 1024;
            std::vector<uint8_t> tmp_out(DECODE_PROBE_BUFFER_BYTES);
            ZSTD_inBuffer zin{probe.data(), frame_sz, 0};
            uint64_t total_dec = 0;
            bool dec_ok = true;
            while (zin.pos < zin.size) {
                ZSTD_outBuffer zout{tmp_out.data(), tmp_out.size(), 0};
                const size_t r = ZSTD_decompressStream(dctx, &zout, &zin);
                if (ZSTD_isError(r)) { dec_ok = false; break; }
                total_dec += zout.pos;
                if (total_dec > kMaxSafeFrameBytes) { dec_ok = false; break; }
            }
            ZSTD_freeDCtx(dctx);
            if (!dec_ok) {
                break;
            }
            dec_sz = total_dec;
        }
        if (dec_sz > kMaxSafeFrameBytes) {
            break;
        }

        frames_.push_back({comp_off, static_cast<uint32_t>(frame_sz), dec_off, static_cast<uint32_t>(dec_sz)});
        comp_off += frame_sz;
        dec_off += dec_sz;
    }

    return !frames_.empty();
}

bool ArchCReader::read_range(
    uint64_t offset,
    size_t length,
    std::vector<uint8_t>& out,
    uint64_t* out_compressed_bytes_read,
    uint64_t* out_decompressed_bytes) {
    out.clear();
    if (out_compressed_bytes_read) {
        *out_compressed_bytes_read = 0;
    }
    if (out_decompressed_bytes) {
        *out_decompressed_bytes = 0;
    }
    if (frames_.empty()) {
        return false;
    }
    const uint64_t total = total_decompressed_bytes();
    if (offset >= total || length == 0 || offset + length > total) {
        return false;
    }

    auto it = std::upper_bound(frames_.begin(), frames_.end(), offset,
        [](uint64_t off, const SeekableFrameEntry& e) { return off < e.decompressed_offset + e.decompressed_size; });
    if (it == frames_.end()) {
        return false;
    }

    out.reserve(length);
    std::vector<uint8_t> comp_buf;
    std::vector<uint8_t> dec_buf;
    size_t remaining = length;
    uint64_t cur_off = offset;

    for (; it != frames_.end() && remaining > 0; ++it) {
        if (it->decompressed_size > kMaxSafeFrameBytes) {
            return false;
        }
        comp_buf.resize(it->compressed_size);
        impl_->file.clear();
        impl_->file.seekg(static_cast<std::streamoff>(it->compressed_offset), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(comp_buf.data()), it->compressed_size);
        if (!impl_->file) {
            return false;
        }
        if (out_compressed_bytes_read) {
            *out_compressed_bytes_read += it->compressed_size;
        }

        if (!impl_->codec.decompress(CodecId::Zstd, comp_buf, it->decompressed_size, dec_buf)) {
            return false;
        }
        if (out_decompressed_bytes) {
            *out_decompressed_bytes += dec_buf.size();
        }

        const size_t in_frame_off = static_cast<size_t>(cur_off - it->decompressed_offset);
        const size_t take = std::min(remaining, dec_buf.size() - in_frame_off);
        out.insert(out.end(), dec_buf.begin() + in_frame_off, dec_buf.begin() + in_frame_off + take);
        cur_off += take;
        remaining -= take;
    }
    return remaining == 0;
}

bool ArchCReader::build_lsrec_block_index() {
    lsrec_map_.clear();
    if (frames_.empty()) {
        return false;
    }

    // Stream-decompress sequentially across frames to build the two-level LSREC->frame index.
    std::vector<uint8_t> stream_buf;
    std::vector<uint8_t> comp_buf;
    std::vector<uint8_t> dec_buf;
    uint64_t stream_start_off = 0;
    bool header_parsed = false;
    uint64_t sample_offset = 0;

    auto find_frame_for_offset = [&](uint64_t off) -> uint32_t {
        auto it = std::upper_bound(frames_.begin(), frames_.end(), off,
            [](uint64_t v, const SeekableFrameEntry& e) { return v < e.decompressed_offset + e.decompressed_size; });
        if (it == frames_.end()) {
            return static_cast<uint32_t>(frames_.size() - 1);
        }
        return static_cast<uint32_t>(std::distance(frames_.begin(), it));
    };

    for (const auto &f : frames_) {
        comp_buf.resize(f.compressed_size);
        impl_->file.clear();
        impl_->file.seekg(static_cast<std::streamoff>(f.compressed_offset), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(comp_buf.data()), f.compressed_size);
        if (!impl_->file || !impl_->codec.decompress(CodecId::Zstd, comp_buf, f.decompressed_size, dec_buf)) {
            return false;
        }
        stream_buf.insert(stream_buf.end(), dec_buf.begin(), dec_buf.end());

        size_t pos = 0;
        if (!header_parsed) {
            if (stream_buf.size() < sizeof(recording::CaptureFileHeader)) {
                continue;
            }
            std::memcpy(&lsrec_header_.fixed, stream_buf.data(), sizeof(lsrec_header_.fixed));
            if (lsrec_header_.fixed.header_size <
                    sizeof(recording::CaptureFileHeader) ||
                lsrec_header_.fixed.header_size > MAX_EMBEDDED_LSREC_HEADER_BYTES) {
                return false;
            }
            if (stream_buf.size() < lsrec_header_.fixed.header_size) {
                continue;
            }
            lsrec_header_.raw_header_bytes.assign(
                stream_buf.begin(), stream_buf.begin() + lsrec_header_.fixed.header_size);
            size_t cursor = sizeof(recording::CaptureFileHeader);
            const size_t ext_bytes = lsrec_header_.fixed.header_size - sizeof(recording::CaptureFileHeader);
            if (lsrec_header_.fixed.version == recording::CAPTURE_FORMAT_VERSION_4 ||
                (lsrec_header_.fixed.version == recording::CAPTURE_FORMAT_VERSION_5 &&
                 ext_bytes == sizeof(recording::CaptureTransformExtension) + sizeof(recording::CaptureSegmentExtension))) {
                recording::CaptureTransformExtension ext{};
                std::memcpy(&ext, stream_buf.data() + cursor, sizeof(ext));
                lsrec_header_.transforms = ext;
                cursor += sizeof(ext);
            }
            if (lsrec_header_.fixed.version == recording::CAPTURE_FORMAT_VERSION_5 &&
                cursor + sizeof(recording::CaptureSegmentExtension) == lsrec_header_.fixed.header_size) {
                recording::CaptureSegmentExtension seg_ext{};
                std::memcpy(seg_ext.data(), stream_buf.data() + cursor, seg_ext.size());
                lsrec_header_.identity = recording::decode_segment_identity(seg_ext);
            }
            pos = lsrec_header_.fixed.header_size;
            header_parsed = true;
        }

        while (pos < stream_buf.size()) {
            const size_t rem = stream_buf.size() - pos;
            if (rem >= recording::CAPTURE_TRAILER_MAGIC.size() &&
                std::memcmp(stream_buf.data() + pos, recording::CAPTURE_TRAILER_MAGIC.data(), recording::CAPTURE_TRAILER_MAGIC.size()) == 0) {
                pos = stream_buf.size();
                break;
            }
            if (rem >= recording::USB_GAP_TRAILER.size() &&
                std::memcmp(stream_buf.data() + pos, recording::USB_GAP_TRAILER.data(), recording::USB_GAP_TRAILER.size()) == 0) {
                pos = stream_buf.size();
                break;
            }
            if (rem < sizeof(recording::BlockHeader)) {
                break;
            }
            recording::BlockHeader bh{};
            std::memcpy(&bh, stream_buf.data() + pos, sizeof(bh));
            if (bh.sync_marker != recording::BLOCK_SYNC_MARKER ||
                bh.payload_bytes > recording::MAX_BLOCK_PAYLOAD_BYTES) {
                return false;
            }
            const size_t total_blk = sizeof(bh) + bh.payload_bytes;
            if (rem < total_blk) {
                break;
            }

            const uint64_t abs_off = stream_start_off + pos;
            lsrec_map_.push_back(SeekableLsrecBlockMap{
                .seq_id = bh.seq_id,
                .timestamp_ns = bh.timestamp_ns,
                .global_sample_offset = sample_offset,
                .points_per_channel = bh.points_per_channel,
                .uncompressed_offset = abs_off,
                .total_block_bytes = static_cast<uint32_t>(total_blk),
                .frame_index = find_frame_for_offset(abs_off),
            });
            sample_offset += bh.points_per_channel;
            pos += total_blk;
        }

        if (pos > 0) {
            stream_buf.erase(stream_buf.begin(), stream_buf.begin() + pos);
            stream_start_off += pos;
        }
    }
    return header_parsed;
}

bool ArchCReader::read_sample_window_blocks(
    uint64_t start_sample,
    uint64_t sample_count,
    std::vector<core::SampleBatch>& out_batches,
    uint64_t* out_compressed_bytes_read,
    uint64_t* out_decompressed_bytes) {
    out_batches.clear();
    if (out_compressed_bytes_read) {
        *out_compressed_bytes_read = 0;
    }
    if (out_decompressed_bytes) {
        *out_decompressed_bytes = 0;
    }
    if (lsrec_map_.empty() || sample_count == 0) {
        return false;
    }

    auto first = std::upper_bound(lsrec_map_.begin(), lsrec_map_.end(), start_sample,
        [](uint64_t s, const SeekableLsrecBlockMap& m) { return s < m.global_sample_offset + m.points_per_channel; });
    if (first == lsrec_map_.end()) {
        return false;
    }

    const uint64_t end_sample = start_sample + sample_count;
    auto last = first;
    while (last != lsrec_map_.end() &&
           last->global_sample_offset < end_sample) {
        ++last;
    }
    if (first == last) {
        return false;
    }

    const auto& last_blk = *(last - 1);
    const uint64_t byte_begin = first->uncompressed_offset;
    const uint64_t byte_end = last_blk.uncompressed_offset + last_blk.total_block_bytes;
    std::vector<uint8_t> raw_bytes;
    if (!read_range(byte_begin, static_cast<size_t>(byte_end - byte_begin), raw_bytes,
                    out_compressed_bytes_read, out_decompressed_bytes)) {
        return false;
    }

    std::vector<recording::BlockHeader> headers;
    std::vector<std::pair<size_t, size_t>> ranges;
    if (!parse_lsrec_blocks_from_buffer(raw_bytes, lsrec_header_.fixed, headers,
                                        ranges)) {
        return false;
    }
    for (size_t i = 0; i < headers.size(); ++i) {
        out_batches.push_back(decode_block_to_batch(
            lsrec_header_, headers[i], std::span(raw_bytes).subspan(ranges[i].first, ranges[i].second)));
    }
    return true;
}

bool ArchCReader::decompress_all_to_file(const std::filesystem::path& output_lsrec, uint64_t* valid_bytes) {
    if (valid_bytes) {
        *valid_bytes = 0;
    }
    std::ofstream os(output_lsrec, std::ios::binary | std::ios::trunc);
    if (!os) {
        return false;
    }
    std::vector<uint8_t> comp_buf;
    std::vector<uint8_t> dec_buf;
    for (const auto& f : frames_) {
        comp_buf.resize(f.compressed_size);
        impl_->file.clear();
        impl_->file.seekg(static_cast<std::streamoff>(f.compressed_offset), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(comp_buf.data()), f.compressed_size);
        if (!impl_->file || !impl_->codec.decompress(CodecId::Zstd, comp_buf, f.decompressed_size, dec_buf)) {
            return false;
        }
        os.write(reinterpret_cast<const char*>(dec_buf.data()), dec_buf.size());
        if (!os) {
            return false;
        }
        if (valid_bytes) {
            *valid_bytes += dec_buf.size();
        }
    }
    os.flush();
    return static_cast<bool>(os);
}

// ============================================================================
// Architecture D: Skippable Metadata + Independent Zstd Frames
// ============================================================================
bool compress_file_arch_d(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_zst,
    int level,
    size_t target_chunk_bytes,
    size_t checkpoint_interval_chunks,
    bool zstd_checksum,
    ContainerBuildStats& stats) {
    stats = {};
    if (target_chunk_bytes == 0) {
        return false;
    }
    const auto t0 = Clock::now();

    RawLsrecHeaderInfo hdr_info;
    std::ofstream os(output_zst, std::ios::binary | std::ios::trunc);
    if (!os) {
        return false;
    }

    // First pass reads header & streams blocks into bounded chunks
    constexpr int LSREC_CHUNK_RESERVE_SLACK_BYTES = 4096;
    std::vector<uint8_t> chunk_lsrec_bytes;
    chunk_lsrec_bytes.reserve(target_chunk_bytes + LSREC_CHUNK_RESERVE_SLACK_BYTES);
    uint32_t chunk_index = 0;
    uint32_t chunk_blocks = 0;
    uint64_t chunk_first_seq = 0;
    uint64_t chunk_first_sample = 0;
    uint64_t chunk_samples = 0;
    uint64_t chunk_first_ts = 0;
    uint64_t chunk_last_ts = 0;
    uint64_t running_sample = 0;
    bool session_meta_written = false;
    bool first_chunk = true;

    CodecContext codec;
    std::vector<uint8_t> comp_buf;
    std::vector<ArchDChunkMeta> checkpoint_history;

    auto write_session_meta = [&]() -> bool {
        ArchDSessionMeta sm{};
        sm.version = 1;
        sm.lsrec_version = hdr_info.fixed.version;
        sm.sample_format = hdr_info.fixed.sample_format;
        sm.channel_mask = hdr_info.fixed.active_channels_mask;
        sm.channel_count = hdr_info.fixed.channel_count;
        sm.sample_rate_hz = hdr_info.fixed.sample_rate_hz;
        sm.channel_rate_hz = (recording::has_extended_capture_header(hdr_info.fixed.version) &&
                              (hdr_info.fixed.reserved_flags & recording::HAS_CHANNEL_RATE))
            ? hdr_info.fixed.channel_rate_hz : hdr_info.fixed.sample_rate_hz;
        if (hdr_info.identity) {
            std::memcpy(sm.session_uuid, hdr_info.identity->session_uuid.data(),
                        hdr_info.identity->session_uuid.size());
            sm.segment_index = hdr_info.identity->index;
        }
        sm.meta_crc32 = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&sm), offsetof(ArchDSessionMeta, meta_crc32)});
        if (!write_skippable_to_stream(os, kArchDSessionMagic,
                                       {reinterpret_cast<const uint8_t*>(&sm), sizeof(sm)})) {
            return false;
        }
        stats.metadata_bytes += SKIPPABLE_HEADER_BYTES + sizeof(sm);
        stats.compressed_bytes += SKIPPABLE_HEADER_BYTES + sizeof(sm);
        return true;
    };

    auto flush_chunk = [&]() -> bool {
        if (chunk_lsrec_bytes.empty()) {
            return true;
        }
        if (!codec.compress(CodecId::Zstd, level, chunk_lsrec_bytes, comp_buf, 1, zstd_checksum)) {
            return false;
        }
        ArchDChunkMeta cm{};
        cm.chunk_index = chunk_index;
        cm.block_count = chunk_blocks;
        cm.first_seq = chunk_first_seq;
        cm.first_sample_offset = chunk_first_sample;
        cm.total_samples_per_ch = chunk_samples;
        cm.first_timestamp_ns = chunk_first_ts;
        cm.last_timestamp_ns = chunk_last_ts;
        cm.uncompressed_lsrec_bytes = static_cast<uint32_t>(chunk_lsrec_bytes.size());
        cm.compressed_zstd_bytes = static_cast<uint32_t>(comp_buf.size());
        cm.meta_crc32 = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&cm), offsetof(ArchDChunkMeta, meta_crc32)});

        if (!write_skippable_to_stream(os, kArchDChunkMagic,
                                       {reinterpret_cast<const uint8_t*>(&cm), sizeof(cm)})) {
            return false;
        }
        os.write(reinterpret_cast<const char*>(comp_buf.data()), comp_buf.size());
        if (!os) {
            return false;
        }

        stats.metadata_bytes += SKIPPABLE_HEADER_BYTES + sizeof(cm);
        stats.compressed_bytes += SKIPPABLE_HEADER_BYTES + sizeof(cm) + comp_buf.size();
        stats.original_bytes += chunk_lsrec_bytes.size();
        stats.block_count += chunk_blocks;
        ++stats.chunk_count;
        checkpoint_history.push_back(cm);

        if (checkpoint_interval_chunks > 0 &&
            (stats.chunk_count % checkpoint_interval_chunks) == 0) {
            // Checkpoint payload: uint32_t entry_count + ArchDChunkMeta entries + uint32_t crc32
            std::vector<uint8_t> cp(
                ARCH_D_CHECKPOINT_COUNT_BYTES + checkpoint_history.size() * sizeof(ArchDChunkMeta) +
                ARCH_D_CHECKPOINT_CRC_BYTES);
            write_le32(cp.data(), static_cast<uint32_t>(checkpoint_history.size()));
            std::memcpy(cp.data() + ARCH_D_CHECKPOINT_COUNT_BYTES, checkpoint_history.data(),
                        checkpoint_history.size() * sizeof(ArchDChunkMeta));
            const uint32_t cp_crc = recording::Crc32::calculate(
                std::span(cp).first(cp.size() - ARCH_D_CHECKPOINT_CRC_BYTES));
            write_le32(cp.data() + cp.size() - ARCH_D_CHECKPOINT_CRC_BYTES, cp_crc);
            if (!write_skippable_to_stream(os, kArchDCheckpointMagic, cp)) {
                return false;
            }
            stats.metadata_bytes += SKIPPABLE_HEADER_BYTES + cp.size();
            stats.compressed_bytes += SKIPPABLE_HEADER_BYTES + cp.size();
        }

        ++chunk_index;
        chunk_lsrec_bytes.clear();
        chunk_blocks = 0;
        chunk_samples = 0;
        first_chunk = false;
        return true;
    };

    std::vector<uint8_t> trailer_bytes;
    bool ok = stream_lsrec_raw_blocks(
        input_lsrec,
        hdr_info,
        [&](const recording::BlockHeader& bh, std::span<const uint8_t> payload) -> bool {
            if (!session_meta_written) {
                if (!write_session_meta()) {
                    return false;
                }
                session_meta_written = true;
            }
            if (first_chunk && chunk_lsrec_bytes.empty()) {
                chunk_lsrec_bytes.insert(chunk_lsrec_bytes.end(),
                                         hdr_info.raw_header_bytes.begin(),
                                         hdr_info.raw_header_bytes.end());
            }
            const size_t added = sizeof(bh) + payload.size();
            if (chunk_blocks > 0 && chunk_lsrec_bytes.size() + added > target_chunk_bytes) {
                if (!flush_chunk()) {
                    return false;
                }
            }
            if (chunk_blocks == 0) {
                chunk_first_seq = bh.seq_id;
                chunk_first_sample = running_sample;
                chunk_first_ts = bh.timestamp_ns;
            }
            chunk_last_ts = bh.timestamp_ns;
            ++chunk_blocks;
            chunk_samples += bh.points_per_channel;
            running_sample += bh.points_per_channel;

            const size_t old = chunk_lsrec_bytes.size();
            chunk_lsrec_bytes.resize(old + added);
            std::memcpy(chunk_lsrec_bytes.data() + old, &bh, sizeof(bh));
            if (!payload.empty()) {
                std::memcpy(chunk_lsrec_bytes.data() + old + sizeof(bh),
                            payload.data(), payload.size());
            }
            return true;
        },
        &trailer_bytes);

    if (!ok) {
        return false;
    }
    if (!session_meta_written) {
        if (!write_session_meta()) {
            return false;
        }
        chunk_lsrec_bytes.insert(chunk_lsrec_bytes.end(),
                                 hdr_info.raw_header_bytes.begin(),
                                 hdr_info.raw_header_bytes.end());
    }
    if (!trailer_bytes.empty()) {
        chunk_lsrec_bytes.insert(chunk_lsrec_bytes.end(), trailer_bytes.begin(), trailer_bytes.end());
    }
    if (!flush_chunk()) {
        return false;
    }
    os.flush();
    stats.build_wall_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return static_cast<bool>(os);
}

struct ArchDReader::Impl {
    std::ifstream file;
    uint64_t file_size{0};
    CodecContext codec;
};

ArchDReader::ArchDReader() : impl_(std::make_unique<Impl>()) {}
ArchDReader::~ArchDReader() = default;

void ArchDReader::close() {
    if (impl_->file.is_open()) {
        impl_->file.close();
    }
    impl_->file_size = 0;
    session_meta_.reset();
    chunks_.clear();
    checkpoints_found_ = 0;
    corrupted_chunks_skipped_ = 0;
}

uint64_t ArchDReader::total_samples_per_channel() const noexcept {
    if (chunks_.empty()) {
        return 0;
    }
    return chunks_.back().meta.first_sample_offset + chunks_.back().meta.total_samples_per_ch;
}

size_t ArchDReader::index_memory_bytes() const noexcept {
    return chunks_.capacity() * sizeof(ArchDChunkIndexEntry);
}

bool ArchDReader::open(const std::filesystem::path& path) {
    close();
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz < SKIPPABLE_HEADER_BYTES) {
        return false;
    }

    impl_->file.open(path, std::ios::binary);
    if (!impl_->file) {
        return false;
    }
    impl_->file_size = fsz;

    uint64_t pos = 0;
    std::optional<ArchDChunkMeta> pending_chunk_meta;
    std::vector<uint8_t> buf;

    auto resync_next_magic = [&](uint64_t start) -> std::optional<uint64_t> {
        std::array<uint8_t, RESYNC_SCAN_BUFFER_BYTES> scan{};
        uint64_t cur = start;
        while (cur + 4 <= fsz) {
            const size_t to_read = static_cast<size_t>(std::min<uint64_t>(scan.size(), fsz - cur));
            impl_->file.clear();
            impl_->file.seekg(static_cast<std::streamoff>(cur), std::ios::beg);
            impl_->file.read(reinterpret_cast<char*>(scan.data()), to_read);
            const size_t got = static_cast<size_t>(impl_->file.gcount());
            if (got < 4) {
                break;
            }
            for (size_t i = 0; i + 4 <= got; ++i) {
                const uint32_t m = read_le32(scan.data() + i);
                if (m == kArchDChunkMagic || m == kArchDCheckpointMagic || m == detail::ZSTD_FRAME_MAGIC) {
                    return cur + i;
                }
            }
            if (got < scan.size()) {
                break;
            }
            cur += got - 3;
        }
        return std::nullopt;
    };

    while (pos + SKIPPABLE_HEADER_BYTES <= fsz && chunks_.size() < kMaxSafeIndexEntries) {
        uint8_t hdr[SKIPPABLE_HEADER_BYTES];
        impl_->file.clear();
        impl_->file.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
        if (!impl_->file) {
            break;
        }
        const uint32_t magic = read_le32(hdr);

        if (magic >= detail::ZSTD_SKIPPABLE_FIRST_MAGIC && magic <= detail::ZSTD_SKIPPABLE_LAST_MAGIC) {
            const uint32_t sz = read_le32(hdr + SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES);
            if (sz > kMaxSafeFrameBytes || pos + SKIPPABLE_HEADER_BYTES + sz > fsz) {
                ++corrupted_chunks_skipped_;
                break;
            }
            if (magic == kArchDSessionMagic && sz == sizeof(ArchDSessionMeta)) {
                ArchDSessionMeta sm{};
                impl_->file.read(reinterpret_cast<char*>(&sm), sizeof(sm));
                const uint32_t crc = recording::Crc32::calculate(
                    {reinterpret_cast<const uint8_t*>(&sm), offsetof(ArchDSessionMeta, meta_crc32)});
                if (impl_->file && crc == sm.meta_crc32) {
                    session_meta_ = sm;
                }
            } else if (magic == kArchDChunkMagic && sz == sizeof(ArchDChunkMeta)) {
                ArchDChunkMeta cm{};
                impl_->file.read(reinterpret_cast<char*>(&cm), sizeof(cm));
                const uint32_t crc = recording::Crc32::calculate(
                    {reinterpret_cast<const uint8_t*>(&cm), offsetof(ArchDChunkMeta, meta_crc32)});
                if (impl_->file && crc == cm.meta_crc32 &&
                    cm.uncompressed_lsrec_bytes <= kMaxSafeFrameBytes &&
                    cm.compressed_zstd_bytes <= kMaxSafeFrameBytes) {
                    pending_chunk_meta = cm;
                } else {
                    pending_chunk_meta.reset();
                    ++corrupted_chunks_skipped_;
                }
            } else if (magic == kArchDCheckpointMagic &&
                       sz >= ARCH_D_CHECKPOINT_COUNT_BYTES + ARCH_D_CHECKPOINT_CRC_BYTES) {
                buf.resize(sz);
                impl_->file.read(reinterpret_cast<char*>(buf.data()), sz);
                if (impl_->file) {
                    const uint32_t stored_crc = read_le32(buf.data() + sz - ARCH_D_CHECKPOINT_CRC_BYTES);
                    const uint32_t actual_crc = recording::Crc32::calculate(
                        std::span(buf).first(sz - ARCH_D_CHECKPOINT_CRC_BYTES));
                    if (stored_crc == actual_crc) {
                        ++checkpoints_found_;
                    }
                }
            }
            pos += SKIPPABLE_HEADER_BYTES + sz;
            continue;
        }

        if (magic == detail::ZSTD_FRAME_MAGIC) {
            if (pending_chunk_meta && pos + pending_chunk_meta->compressed_zstd_bytes <= fsz) {
                // Verify Zstd frame header size matches declared compressed_zstd_bytes (or read prefix)
                const size_t check_sz = static_cast<size_t>(std::min<uint64_t>(
                    pending_chunk_meta->compressed_zstd_bytes, fsz - pos));
                buf.resize(check_sz);
                impl_->file.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
                impl_->file.read(reinterpret_cast<char*>(buf.data()), check_sz);
                const size_t actual_frame_sz = ZSTD_findFrameCompressedSize(buf.data(), check_sz);
                if (impl_->file && !ZSTD_isError(actual_frame_sz) &&
                    actual_frame_sz == pending_chunk_meta->compressed_zstd_bytes) {
                    chunks_.push_back({*pending_chunk_meta, pos});
                    pos += actual_frame_sz;
                    pending_chunk_meta.reset();
                    continue;
                }
            }
            // Corrupt or metadata-less frame: resync cleanly
            pending_chunk_meta.reset();
            ++corrupted_chunks_skipped_;
            auto next = resync_next_magic(pos + 4);
            if (!next) {
                break;
            }
            pos = *next;
            continue;
        }

        // Unknown bytes: resync
        pending_chunk_meta.reset();
        ++corrupted_chunks_skipped_;
        auto next = resync_next_magic(pos + 1);
        if (!next) {
            break;
        }
        pos = *next;
    }
    return !chunks_.empty();
}

std::optional<size_t> ArchDReader::seek_chunk_by_sample(uint64_t sample_idx) const noexcept {
    if (chunks_.empty()) {
        return std::nullopt;
    }
    auto it = std::upper_bound(chunks_.begin(), chunks_.end(), sample_idx,
        [](uint64_t s, const ArchDChunkIndexEntry& e) {
            return s < e.meta.first_sample_offset + e.meta.total_samples_per_ch;
        });
    if (it == chunks_.end()) {
        return std::nullopt;
    }
    return static_cast<size_t>(std::distance(chunks_.begin(), it));
}

std::optional<size_t> ArchDReader::seek_chunk_by_timestamp(uint64_t ts_ns) const noexcept {
    if (chunks_.empty()) {
        return std::nullopt;
    }
    auto it = std::upper_bound(chunks_.begin(), chunks_.end(), ts_ns,
        [](uint64_t ts, const ArchDChunkIndexEntry& e) { return ts < e.meta.last_timestamp_ns; });
    if (it == chunks_.end()) {
        return chunks_.size() - 1;
    }
    return static_cast<size_t>(std::distance(chunks_.begin(), it));
}

bool ArchDReader::read_chunk_raw_lsrec(
    size_t chunk_idx,
    std::vector<uint8_t>& out_bytes,
    uint64_t* out_compressed_bytes_read) {
    if (chunk_idx >= chunks_.size()) {
        return false;
    }
    const auto& entry = chunks_[chunk_idx];
    std::vector<uint8_t> comp_buf(entry.meta.compressed_zstd_bytes);
    impl_->file.clear();
    impl_->file.seekg(static_cast<std::streamoff>(entry.zstd_frame_offset), std::ios::beg);
    impl_->file.read(reinterpret_cast<char*>(comp_buf.data()), comp_buf.size());
    if (!impl_->file) {
        return false;
    }
    if (out_compressed_bytes_read) {
        *out_compressed_bytes_read += comp_buf.size();
    }
    return impl_->codec.decompress(
        CodecId::Zstd, comp_buf, entry.meta.uncompressed_lsrec_bytes, out_bytes);
}

bool ArchDReader::read_sample_window(
    uint64_t start_sample,
    uint64_t sample_count,
    std::vector<core::SampleBatch>& out_batches,
    uint64_t* out_compressed_bytes_read,
    uint64_t* out_decompressed_bytes) {
    out_batches.clear();
    if (out_compressed_bytes_read) {
        *out_compressed_bytes_read = 0;
    }
    if (out_decompressed_bytes) {
        *out_decompressed_bytes = 0;
    }
    if (chunks_.empty() || sample_count == 0) {
        return false;
    }

    auto first_idx = seek_chunk_by_sample(start_sample);
    if (!first_idx) {
        return false;
    }

    // Parse LSREC header from chunk 0 (fast single-frame header read)
    RawLsrecHeaderInfo hdr_info;
    {
        std::vector<uint8_t> c0;
        if (!read_chunk_raw_lsrec(0, c0, out_compressed_bytes_read)) {
            return false;
        }
        if (out_decompressed_bytes) {
            *out_decompressed_bytes += c0.size();
        }
        if (c0.size() < sizeof(recording::CaptureFileHeader)) {
            return false;
        }
        std::memcpy(&hdr_info.fixed, c0.data(), sizeof(hdr_info.fixed));
        if (hdr_info.fixed.header_size > c0.size()) {
            return false;
        }
        hdr_info.raw_header_bytes.assign(c0.begin(), c0.begin() + hdr_info.fixed.header_size);
        size_t cursor = sizeof(recording::CaptureFileHeader);
        const size_t ext_bytes = hdr_info.fixed.header_size - sizeof(recording::CaptureFileHeader);
        if (hdr_info.fixed.version == recording::CAPTURE_FORMAT_VERSION_4 ||
            (hdr_info.fixed.version == recording::CAPTURE_FORMAT_VERSION_5 &&
             ext_bytes == sizeof(recording::CaptureTransformExtension) + sizeof(recording::CaptureSegmentExtension))) {
            recording::CaptureTransformExtension ext{};
            std::memcpy(&ext, c0.data() + cursor, sizeof(ext));
            hdr_info.transforms = ext;
            cursor += sizeof(ext);
        }
        if (hdr_info.fixed.version == recording::CAPTURE_FORMAT_VERSION_5 &&
            cursor + sizeof(recording::CaptureSegmentExtension) == hdr_info.fixed.header_size) {
            recording::CaptureSegmentExtension seg_ext{};
            std::memcpy(seg_ext.data(), c0.data() + cursor, seg_ext.size());
            hdr_info.identity = recording::decode_segment_identity(seg_ext);
        }
    }

    const uint64_t end_sample = start_sample + sample_count;
    std::vector<uint8_t> chunk_bytes;
    std::vector<recording::BlockHeader> headers;
    std::vector<std::pair<size_t, size_t>> ranges;

    for (size_t ci = *first_idx; ci < chunks_.size(); ++ci) {
        const auto& c = chunks_[ci];
        if (c.meta.first_sample_offset >= end_sample) {
            break;
        }
        if (!read_chunk_raw_lsrec(ci, chunk_bytes, out_compressed_bytes_read)) {
            return false;
        }
        if (out_decompressed_bytes) {
            *out_decompressed_bytes += chunk_bytes.size();
        }

        std::span<const uint8_t> block_span(chunk_bytes);
        if (ci == 0) {
            if (block_span.size() < hdr_info.fixed.header_size) {
                return false;
            }
            block_span = block_span.subspan(hdr_info.fixed.header_size);
        }
        if (!parse_lsrec_blocks_from_buffer(block_span, hdr_info.fixed, headers,
                                            ranges)) {
            return false;
        }
        for (size_t i = 0; i < headers.size(); ++i) {
            out_batches.push_back(decode_block_to_batch(
                hdr_info, headers[i], block_span.subspan(ranges[i].first, ranges[i].second)));
        }
    }
    return !out_batches.empty();
}

bool ArchDReader::recover_to_lsrec(
    const std::filesystem::path& output_lsrec,
    size_t& out_chunks_recovered,
    size_t& out_chunks_lost) {
    out_chunks_recovered = 0;
    out_chunks_lost = corrupted_chunks_skipped_;
    if (chunks_.empty()) {
        return false;
    }

    std::ofstream os(output_lsrec, std::ios::binary | std::ios::trunc);
    if (!os) {
        return false;
    }

    std::vector<uint8_t> chunk_bytes;
    for (size_t i = 0; i < chunks_.size(); ++i) {
        if (!read_chunk_raw_lsrec(i, chunk_bytes)) {
            ++out_chunks_lost;
            continue;
        }
        os.write(reinterpret_cast<const char*>(chunk_bytes.data()), chunk_bytes.size());
        if (!os) {
            return false;
        }
        ++out_chunks_recovered;
    }
    os.flush();
    return out_chunks_recovered > 0 && static_cast<bool>(os);
}

// ============================================================================
// Architecture E: Experimental Native LSREC-Chunk Container (.lsrecx)
// ============================================================================
bool compress_file_arch_e(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_lsrecx,
    const ArchEOptions& options,
    ContainerBuildStats& stats) {
    stats = {};
    const auto t0 = Clock::now();

    RawLsrecHeaderInfo hdr_info;
    std::ofstream os(output_lsrecx, std::ios::binary | std::ios::trunc);
    if (!os) {
        return false;
    }

    std::vector<uint8_t> trailer_bytes;
    // Collect blocks streaming into bounded chunks
    struct PendingBlock {
        recording::BlockHeader bh;
        std::vector<uint8_t> payload;
    };
    std::vector<PendingBlock> pending;
    size_t pending_sample_bytes = 0;
    uint32_t chunk_idx = 0;
    uint64_t running_sample = 0;
    bool header_written = false;

    CodecContext codec;
    std::vector<uint16_t> planar_u16;
    std::vector<uint16_t> scratch_u16;
    std::vector<uint32_t> planar_u32;
    std::vector<uint32_t> scratch_u32;
    std::vector<uint8_t> filtered_bytes;
    std::vector<uint8_t> comp_payload;
    std::vector<uint8_t> dir_raw;
    std::vector<uint8_t> comp_dir;
    std::vector<uint64_t> chunk_offsets;

    auto write_file_preamble = [&]() -> bool {
        os.write(reinterpret_cast<const char*>(kArchEFileMagic.data()), kArchEFileMagic.size());
        os.write(reinterpret_cast<const char*>(hdr_info.raw_header_bytes.data()),
                 hdr_info.raw_header_bytes.size());
        stats.metadata_bytes += kArchEFileMagic.size() + hdr_info.raw_header_bytes.size();
        stats.compressed_bytes += kArchEFileMagic.size() + hdr_info.raw_header_bytes.size();
        stats.original_bytes += hdr_info.raw_header_bytes.size();
        return static_cast<bool>(os);
    };

    auto flush_pending = [&]() -> bool {
        if (pending.empty()) {
            return true;
        }
        const bool is_raw = recording::has_extended_capture_header(hdr_info.fixed.version) &&
                            hdr_info.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
        const uint8_t ch_count = hdr_info.fixed.channel_count;
        const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);

        uint32_t chunk_samples_per_ch = 0;
        size_t total_trailing_words = 0;
        for (const auto& pb : pending) {
            chunk_samples_per_ch += pb.bh.points_per_channel;
            total_trailing_words += pb.bh.trailing_adc_words;
        }

        // Build block directory + trailing words
        dir_raw.resize(pending.size() * sizeof(ArchEBlockMeta) + total_trailing_words * sizeof(uint16_t));
        size_t trail_cursor = pending.size() * sizeof(ArchEBlockMeta);
        for (size_t bi = 0; bi < pending.size(); ++bi) {
            const auto& bh = pending[bi].bh;
            ArchEBlockMeta bm{};
            bm.seq_id = bh.seq_id;
            bm.timestamp_ns = bh.timestamp_ns;
            bm.points_per_channel = bh.points_per_channel;
            bm.channel_mask = bh.channel_mask;
            bm.flags = bh.flags;
            bm.trailing_adc_words = bh.trailing_adc_words;
            bm.physical_scan_width = bh.physical_scan_width;
            bm.block_crc32 = bh.block_crc32;
            std::memcpy(dir_raw.data() + bi * sizeof(ArchEBlockMeta), &bm, sizeof(bm));
            if (bh.trailing_adc_words > 0) {
                const size_t main_bytes = static_cast<size_t>(bh.points_per_channel) * ch_count * sample_sz;
                const size_t tw_bytes = static_cast<size_t>(bh.trailing_adc_words) * sizeof(uint16_t);
                std::memcpy(dir_raw.data() + trail_cursor, pending[bi].payload.data() + main_bytes, tw_bytes);
                trail_cursor += tw_bytes;
            }
        }

        // Rearrange samples into contiguous planar per-channel order across all blocks in chunk
        const size_t total_planar_samples = static_cast<size_t>(ch_count) * chunk_samples_per_ch;
        if (is_raw) {
            planar_u16.resize(total_planar_samples);
            size_t ch_dst_off = 0;
            for (const auto& pb : pending) {
                const size_t pts = pb.bh.points_per_channel;
                const size_t blk_ch_bytes = pts * sizeof(uint16_t);
                for (uint8_t c = 0; c < ch_count; ++c) {
                    std::memcpy(
                        planar_u16.data() + static_cast<size_t>(c) * chunk_samples_per_ch + ch_dst_off,
                        pb.payload.data() + static_cast<size_t>(c) * blk_ch_bytes,
                        blk_ch_bytes);
                }
                ch_dst_off += pts;
            }
        } else {
            planar_u32.resize(total_planar_samples);
            size_t ch_dst_off = 0;
            for (const auto& pb : pending) {
                const size_t pts = pb.bh.points_per_channel;
                const size_t blk_ch_bytes = pts * sizeof(uint32_t);
                for (uint8_t c = 0; c < ch_count; ++c) {
                    std::memcpy(
                        planar_u32.data() + static_cast<size_t>(c) * chunk_samples_per_ch + ch_dst_off,
                        pb.payload.data() + static_cast<size_t>(c) * blk_ch_bytes,
                        blk_ch_bytes);
                }
                ch_dst_off += pts;
            }
        }

        const size_t raw_sample_bytes = total_planar_samples * sample_sz;
        const uint32_t payload_crc = is_raw
            ? recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(planar_u16.data()), raw_sample_bytes})
            : recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(planar_u32.data()), raw_sample_bytes});

        bool filter_ok = is_raw
            ? encode_raw16_planar(options.raw_filter, planar_u16, ch_count, chunk_samples_per_ch, filtered_bytes, scratch_u16)
            : encode_float32_planar(options.float_filter, planar_u32, ch_count, chunk_samples_per_ch, filtered_bytes, scratch_u32);
        if (!filter_ok) {
            return false;
        }

        bool compressed_ok = false;
        if (options.codec == CodecId::Flac) {
            if (!is_raw) {
                return false;
            }
            compressed_ok = codec.compress_flac_raw16(
                ch_count,
                static_cast<uint32_t>(std::max(1.0, hdr_info.fixed.sample_rate_hz)),
                options.level, planar_u16, chunk_samples_per_ch, comp_payload);
        } else {
            compressed_ok = codec.compress(options.codec, options.level, filtered_bytes, comp_payload, 1, false);
        }
        if (!compressed_ok) {
            return false;
        }

        uint8_t chunk_flags = 0;
        if (total_trailing_words > 0) {
            chunk_flags |= ArchE_HasTrailingWords;
        }

        std::span<const uint8_t> stored_payload = comp_payload;
        if (options.allow_raw_fallback && options.codec != CodecId::None && comp_payload.size() >= raw_sample_bytes) {
            chunk_flags |= ArchE_UncompressedFallback;
            ++stats.uncompressed_fallback_chunks;
            stored_payload = is_raw
                ? std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(planar_u16.data()), raw_sample_bytes)
                : std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(planar_u32.data()), raw_sample_bytes);
        }

        std::span<const uint8_t> stored_dir = dir_raw;
        constexpr int MIN_COMPRESSIBLE_DIRECTORY_BYTES = 64;
        if (options.compress_block_dir && options.codec != CodecId::None && options.codec != CodecId::Flac &&
            dir_raw.size() >= MIN_COMPRESSIBLE_DIRECTORY_BYTES) {
            if (codec.compress(options.codec, options.level, dir_raw, comp_dir, 1, false) &&
                comp_dir.size() < dir_raw.size()) {
                chunk_flags |= ArchE_CompressedBlockDir;
                stored_dir = comp_dir;
            }
        }

        ArchEChunkHeader ch{};
        ch.sync_marker = kArchEChunkSync;
        ch.chunk_index = chunk_idx++;
        ch.codec = static_cast<uint8_t>(options.codec);
        ch.raw_filter = static_cast<uint8_t>(options.raw_filter);
        ch.float_filter = static_cast<uint8_t>(options.float_filter);
        ch.flags = chunk_flags;
        ch.first_seq = pending.front().bh.seq_id;
        ch.first_sample_offset = running_sample - chunk_samples_per_ch;
        ch.first_timestamp_ns = pending.front().bh.timestamp_ns;
        ch.last_timestamp_ns = pending.back().bh.timestamp_ns;
        ch.total_samples_per_ch = chunk_samples_per_ch;
        ch.block_count = static_cast<uint32_t>(pending.size());
        ch.block_dir_raw_bytes = static_cast<uint32_t>(dir_raw.size());
        ch.block_dir_stored_bytes = static_cast<uint32_t>(stored_dir.size());
        ch.payload_raw_bytes = static_cast<uint32_t>(raw_sample_bytes);
        ch.payload_stored_bytes = static_cast<uint32_t>(stored_payload.size());
        ch.payload_crc32 = payload_crc;
        ch.header_crc32 = arch_e_header_crc(ch);

        chunk_offsets.push_back(static_cast<uint64_t>(os.tellp()));
        os.write(reinterpret_cast<const char*>(&ch), sizeof(ch));
        os.write(reinterpret_cast<const char*>(stored_dir.data()), stored_dir.size());
        os.write(reinterpret_cast<const char*>(stored_payload.data()), stored_payload.size());
        if (!os) {
            return false;
        }

        stats.metadata_bytes += sizeof(ch) + stored_dir.size();
        stats.compressed_bytes += sizeof(ch) + stored_dir.size() + stored_payload.size();
        stats.block_count += pending.size();
        ++stats.chunk_count;

        pending.clear();
        pending_sample_bytes = 0;
        return true;
    };

    const bool stream_ok = stream_lsrec_raw_blocks(
        input_lsrec,
        hdr_info,
        [&](const recording::BlockHeader& bh, std::span<const uint8_t> payload) -> bool {
            if (!header_written) {
                if (!write_file_preamble()) {
                    return false;
                }
                header_written = true;
            }
            const size_t full_blk_bytes = sizeof(bh) + payload.size();
            stats.original_bytes += full_blk_bytes;
            if (!pending.empty() && pending_sample_bytes + full_blk_bytes > options.target_chunk_bytes) {
                if (!flush_pending()) {
                    return false;
                }
            }
            PendingBlock pb;
            pb.bh = bh;
            pb.payload.assign(payload.begin(), payload.end());
            pending.push_back(std::move(pb));
            pending_sample_bytes += full_blk_bytes;
            running_sample += bh.points_per_channel;
            return true;
        },
        &trailer_bytes);

    if (!stream_ok) {
        return false;
    }
    if (!header_written) {
        if (!write_file_preamble()) {
            return false;
        }
    }
    if (!flush_pending()) {
        return false;
    }

    if (!trailer_bytes.empty()) {
        stats.original_bytes += trailer_bytes.size();
    }

    if (options.write_footer) {
        const uint64_t index_off = static_cast<uint64_t>(os.tellp());
        if (!chunk_offsets.empty()) {
            os.write(reinterpret_cast<const char*>(chunk_offsets.data()),
                     chunk_offsets.size() * sizeof(uint64_t));
        }
        if (!trailer_bytes.empty()) {
            const uint32_t tr_sz = static_cast<uint32_t>(trailer_bytes.size());
            os.write(reinterpret_cast<const char*>(&tr_sz), sizeof(tr_sz));
            os.write(reinterpret_cast<const char*>(trailer_bytes.data()), trailer_bytes.size());
            stats.metadata_bytes += sizeof(tr_sz) + trailer_bytes.size();
            stats.compressed_bytes += sizeof(tr_sz) + trailer_bytes.size();
        }
        ArchEFooter ft{};
        ft.magic = kArchEFooterMagic;
        ft.version = 1;
        ft.chunk_count = static_cast<uint32_t>(chunk_offsets.size());
        ft.index_offset = index_off;
        ft.total_blocks = stats.block_count;
        ft.total_samples_per_ch = running_sample;
        ft.has_lsrec_trailer = trailer_bytes.empty() ? 0 : 1;
        ft.footer_crc32 = arch_e_footer_crc(ft);
        os.write(reinterpret_cast<const char*>(&ft), sizeof(ft));
        stats.metadata_bytes += chunk_offsets.size() * sizeof(uint64_t) + sizeof(ft);
        stats.compressed_bytes += chunk_offsets.size() * sizeof(uint64_t) + sizeof(ft);
    }

    os.flush();
    stats.build_wall_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return static_cast<bool>(os);
}

struct ArchEReader::Impl {
    std::ifstream file;
    uint64_t file_size{0};
    CodecContext codec;
    std::vector<uint16_t> planar_u16;
    std::vector<uint16_t> scratch_u16;
    std::vector<uint32_t> planar_u32;
    std::vector<uint32_t> scratch_u32;
};

ArchEReader::ArchEReader() : impl_(std::make_unique<Impl>()) {}
ArchEReader::~ArchEReader() = default;

void ArchEReader::close() {
    if (impl_->file.is_open()) {
        impl_->file.close();
    }
    impl_->file_size = 0;
    used_footer_ = false;
    lsrec_header_ = {};
    chunks_.clear();
    lsrec_trailer_.clear();
    corrupted_chunks_skipped_ = 0;
}

uint64_t ArchEReader::total_samples_per_channel() const noexcept {
    if (chunks_.empty()) {
        return 0;
    }
    return chunks_.back().header.first_sample_offset + chunks_.back().header.total_samples_per_ch;
}

uint64_t ArchEReader::total_blocks() const noexcept {
    uint64_t n = 0;
    for (const auto &c : chunks_) {
        n += c.header.block_count;
    }
    return n;
}

size_t ArchEReader::index_memory_bytes() const noexcept {
    return chunks_.capacity() * sizeof(ArchEChunkIndexEntry) + lsrec_header_.raw_header_bytes.size();
}

bool ArchEReader::open(const std::filesystem::path& path) {
    close();
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec ||
        fsz < kArchEFileMagic.size() + sizeof(recording::CaptureFileHeader)) {
        return false;
    }

    impl_->file.open(path, std::ios::binary);
    if (!impl_->file) {
        return false;
    }
    impl_->file_size = fsz;

    std::array<uint8_t, kArchEFileMagic.size()> magic{};
    impl_->file.read(reinterpret_cast<char*>(magic.data()), magic.size());
    if (!impl_->file || magic != kArchEFileMagic) {
        return false;
    }

    impl_->file.read(reinterpret_cast<char*>(&lsrec_header_.fixed), sizeof(lsrec_header_.fixed));
    if (!impl_->file ||
        lsrec_header_.fixed.header_size <
            sizeof(recording::CaptureFileHeader) ||
        lsrec_header_.fixed.header_size > MAX_EMBEDDED_LSREC_HEADER_BYTES) {
        return false;
    }

    lsrec_header_.raw_header_bytes.resize(lsrec_header_.fixed.header_size);
    std::memcpy(lsrec_header_.raw_header_bytes.data(), &lsrec_header_.fixed, sizeof(lsrec_header_.fixed));
    const size_t ext_bytes = lsrec_header_.fixed.header_size - sizeof(recording::CaptureFileHeader);
    if (ext_bytes > 0) {
        impl_->file.read(reinterpret_cast<char*>(lsrec_header_.raw_header_bytes.data() + sizeof(lsrec_header_.fixed)), ext_bytes);
        if (!impl_->file) {
            return false;
        }
    }

    size_t cursor = sizeof(recording::CaptureFileHeader);
    if (lsrec_header_.fixed.version == recording::CAPTURE_FORMAT_VERSION_4 ||
        (lsrec_header_.fixed.version == recording::CAPTURE_FORMAT_VERSION_5 &&
         ext_bytes == sizeof(recording::CaptureTransformExtension) + sizeof(recording::CaptureSegmentExtension))) {
        recording::CaptureTransformExtension ext{};
        std::memcpy(&ext, lsrec_header_.raw_header_bytes.data() + cursor, sizeof(ext));
        lsrec_header_.transforms = ext;
        cursor += sizeof(ext);
    }
    if (lsrec_header_.fixed.version == recording::CAPTURE_FORMAT_VERSION_5 &&
        cursor + sizeof(recording::CaptureSegmentExtension) == lsrec_header_.fixed.header_size) {
        recording::CaptureSegmentExtension seg_ext{};
        std::memcpy(seg_ext.data(), lsrec_header_.raw_header_bytes.data() + cursor, seg_ext.size());
        lsrec_header_.identity = recording::decode_segment_identity(seg_ext);
    }

    const uint64_t data_start = kArchEFileMagic.size() + lsrec_header_.fixed.header_size;

    // 1. Try O(1) footer index
    if (fsz >= data_start + sizeof(ArchEFooter)) {
        ArchEFooter ft{};
        impl_->file.seekg(static_cast<std::streamoff>(fsz - sizeof(ArchEFooter)), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(&ft), sizeof(ft));
        if (impl_->file && ft.magic == kArchEFooterMagic && ft.version == 1 &&
            ft.footer_crc32 == arch_e_footer_crc(ft) &&
            ft.chunk_count <= kMaxSafeIndexEntries &&
            ft.index_offset >= data_start &&
            ft.index_offset + static_cast<uint64_t>(ft.chunk_count) * sizeof(uint64_t) <= fsz - sizeof(ArchEFooter)) {
            std::vector<uint64_t> offsets(ft.chunk_count);
            impl_->file.seekg(static_cast<std::streamoff>(ft.index_offset), std::ios::beg);
            if (!offsets.empty()) {
                impl_->file.read(reinterpret_cast<char*>(offsets.data()), offsets.size() * sizeof(uint64_t));
            }
            if (impl_->file) {
                if (ft.has_lsrec_trailer) {
                    uint32_t tr_sz = 0;
                    impl_->file.read(reinterpret_cast<char*>(&tr_sz), sizeof(tr_sz));
                    if (impl_->file && tr_sz <= ARCH_E_MAX_LSREC_TRAILER_BYTES) {
                        lsrec_trailer_.resize(tr_sz);
                        impl_->file.read(reinterpret_cast<char*>(lsrec_trailer_.data()), tr_sz);
                    }
                }
                bool ok = true;
                chunks_.reserve(ft.chunk_count);
                for (uint32_t i = 0; i < ft.chunk_count; ++i) {
                    const uint64_t off = offsets[i];
                    if (off < data_start || off + sizeof(ArchEChunkHeader) > ft.index_offset) {
                        ok = false; break;
                    }
                    ArchEChunkHeader ch{};
                    impl_->file.seekg(static_cast<std::streamoff>(off), std::ios::beg);
                    impl_->file.read(reinterpret_cast<char*>(&ch), sizeof(ch));
                    if (!impl_->file || ch.sync_marker != kArchEChunkSync ||
                        ch.header_crc32 != arch_e_header_crc(ch) ||
                        ch.payload_raw_bytes > kMaxSafeFrameBytes ||
                        ch.payload_stored_bytes > kMaxSafeFrameBytes ||
                        ch.block_dir_raw_bytes > kMaxSafeFrameBytes ||
                        ch.block_dir_stored_bytes > kMaxSafeFrameBytes ||
                        off + sizeof(ch) + ch.block_dir_stored_bytes + ch.payload_stored_bytes > ft.index_offset) {
                        ok = false; break;
                    }
                    chunks_.push_back({ch, off});
                }
                if (ok) {
                    used_footer_ = true;
                    return true;
                }
                chunks_.clear();
                lsrec_trailer_.clear();
            }
        }
    }

    // 2. Linear chunk scan + resync recovery fallback
    auto resync_chunk = [&](uint64_t start) -> std::optional<uint64_t> {
        std::array<uint8_t, RESYNC_SCAN_BUFFER_BYTES> scan{};
        uint64_t cur = start;
        while (cur + 4 <= fsz) {
            const size_t to_read = static_cast<size_t>(std::min<uint64_t>(scan.size(), fsz - cur));
            impl_->file.clear();
            impl_->file.seekg(static_cast<std::streamoff>(cur), std::ios::beg);
            impl_->file.read(reinterpret_cast<char*>(scan.data()), to_read);
            const size_t got = static_cast<size_t>(impl_->file.gcount());
            if (got < 4) {
                break;
            }
            for (size_t i = 0; i + 4 <= got; ++i) {
                if (read_le32(scan.data() + i) == kArchEChunkSync) {
                    return cur + i;
                }
            }
            if (got < scan.size()) {
                break;
            }
            cur += got - 3;
        }
        return std::nullopt;
    };

    uint64_t pos = data_start;
    while (pos + sizeof(ArchEChunkHeader) <= fsz && chunks_.size() < kMaxSafeIndexEntries) {
        ArchEChunkHeader ch{};
        impl_->file.clear();
        impl_->file.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(&ch), sizeof(ch));
        if (!impl_->file) {
            break;
        }

        if (ch.sync_marker == kArchEChunkSync && ch.header_crc32 == arch_e_header_crc(ch) &&
            ch.payload_raw_bytes <= kMaxSafeFrameBytes && ch.payload_stored_bytes <= kMaxSafeFrameBytes &&
            ch.block_dir_raw_bytes <= kMaxSafeFrameBytes && ch.block_dir_stored_bytes <= kMaxSafeFrameBytes &&
            pos + sizeof(ch) + ch.block_dir_stored_bytes + ch.payload_stored_bytes <= fsz) {
            chunks_.push_back({ch, pos});
            pos += sizeof(ch) + ch.block_dir_stored_bytes + ch.payload_stored_bytes;
            continue;
        }
        // Check if we hit the EOF index/footer cleanly
        if (ch.sync_marker != kArchEChunkSync) {
            // Scan forward for any later valid chunk (if middle corruption occurred)
            auto next = resync_chunk(pos + 1);
            if (!next) {
                break;
            }
            ++corrupted_chunks_skipped_;
            pos = *next;
        } else {
            ++corrupted_chunks_skipped_;
            auto next = resync_chunk(pos + 4);
            if (!next) {
                break;
            }
            pos = *next;
        }
    }
    return !chunks_.empty();
}

std::optional<size_t> ArchEReader::seek_chunk_by_sample(uint64_t sample_idx) const noexcept {
    if (chunks_.empty()) {
        return std::nullopt;
    }
    auto it = std::upper_bound(chunks_.begin(), chunks_.end(), sample_idx,
        [](uint64_t s, const ArchEChunkIndexEntry& e) {
            return s < e.header.first_sample_offset + e.header.total_samples_per_ch;
        });
    if (it == chunks_.end()) {
        return std::nullopt;
    }
    return static_cast<size_t>(std::distance(chunks_.begin(), it));
}

std::optional<size_t> ArchEReader::seek_chunk_by_timestamp(uint64_t ts_ns) const noexcept {
    if (chunks_.empty()) {
        return std::nullopt;
    }
    auto it = std::upper_bound(chunks_.begin(), chunks_.end(), ts_ns,
        [](uint64_t ts, const ArchEChunkIndexEntry& e) { return ts < e.header.last_timestamp_ns; });
    if (it == chunks_.end()) {
        return chunks_.size() - 1;
    }
    return static_cast<size_t>(std::distance(chunks_.begin(), it));
}

bool ArchEReader::read_chunk_batches(
    size_t chunk_idx,
    std::vector<core::SampleBatch>& out_batches,
    std::vector<ArchEBlockMeta>* out_block_metas,
    uint64_t* out_bytes_read,
    uint64_t* out_decompressed_bytes) {
    out_batches.clear();
    if (out_block_metas) {
        out_block_metas->clear();
    }
    if (chunk_idx >= chunks_.size()) {
        return false;
    }

    const auto& entry = chunks_[chunk_idx];
    const auto& ch = entry.header;
    const size_t total_stored = static_cast<size_t>(ch.block_dir_stored_bytes) + ch.payload_stored_bytes;
    std::vector<uint8_t> disk_buf(total_stored);
    impl_->file.clear();
    impl_->file.seekg(static_cast<std::streamoff>(entry.file_offset + sizeof(ArchEChunkHeader)), std::ios::beg);
    impl_->file.read(reinterpret_cast<char*>(disk_buf.data()), disk_buf.size());
    if (!impl_->file) {
        return false;
    }
    if (out_bytes_read) {
        *out_bytes_read += sizeof(ArchEChunkHeader) + disk_buf.size();
    }

    const CodecId codec_id = static_cast<CodecId>(ch.codec);
    std::span<const uint8_t> dir_span(disk_buf.data(), ch.block_dir_stored_bytes);
    std::vector<uint8_t> dir_dec;
    if (ch.flags & ArchE_CompressedBlockDir) {
        if (!impl_->codec.decompress(codec_id, dir_span, ch.block_dir_raw_bytes,
                                     dir_dec)) {
            return false;
        }
        if (out_decompressed_bytes) {
            *out_decompressed_bytes += dir_dec.size();
        }
        dir_span = dir_dec;
    } else if (dir_span.size() != ch.block_dir_raw_bytes) {
        return false;
    }

    const size_t expected_meta_bytes = static_cast<size_t>(ch.block_count) * sizeof(ArchEBlockMeta);
    if (dir_span.size() < expected_meta_bytes) {
        return false;
    }

    const bool is_raw = recording::has_extended_capture_header(lsrec_header_.fixed.version) &&
                        lsrec_header_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const uint8_t ch_count = lsrec_header_.fixed.channel_count;
    const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);
    if (ch_count == 0 ||
        static_cast<uint64_t>(ch_count) * ch.total_samples_per_ch * sample_sz != ch.payload_raw_bytes) {
        return false;
    }

    std::span<const uint8_t> pay_span(disk_buf.data() + ch.block_dir_stored_bytes, ch.payload_stored_bytes);
    const RawFilter rf = static_cast<RawFilter>(ch.raw_filter);
    const FloatFilter ff = static_cast<FloatFilter>(ch.float_filter);

    if (ch.flags & ArchE_UncompressedFallback) {
        if (pay_span.size() != ch.payload_raw_bytes) {
            return false;
        }
        if (is_raw) {
            impl_->planar_u16.resize(ch.payload_raw_bytes / sizeof(uint16_t));
            std::memcpy(impl_->planar_u16.data(), pay_span.data(), pay_span.size());
        } else {
            impl_->planar_u32.resize(ch.payload_raw_bytes / sizeof(uint32_t));
            std::memcpy(impl_->planar_u32.data(), pay_span.data(), pay_span.size());
        }
    } else if (codec_id == CodecId::Flac) {
        if (!is_raw) {
            return false;
        }
        if (!impl_->codec.decompress_flac_raw16(pay_span, ch_count, ch.total_samples_per_ch, impl_->planar_u16)) {
            return false;
        }
        if (out_decompressed_bytes) {
            *out_decompressed_bytes += ch.payload_raw_bytes;
        }
    } else {
        const size_t filtered_sz = is_raw
            ? raw_filtered_byte_size(rf, static_cast<size_t>(ch_count) * ch.total_samples_per_ch)
            : float_filtered_byte_size(ff, static_cast<size_t>(ch_count) * ch.total_samples_per_ch);
        std::vector<uint8_t> filtered;
        if (!impl_->codec.decompress(codec_id, pay_span, filtered_sz,
                                     filtered)) {
            return false;
        }
        if (out_decompressed_bytes) {
            *out_decompressed_bytes += filtered.size();
        }

        const bool unfilter_ok = is_raw
            ? decode_raw16_planar(rf, filtered, ch_count, ch.total_samples_per_ch, impl_->planar_u16, impl_->scratch_u16)
            : decode_float32_planar(ff, filtered, ch_count, ch.total_samples_per_ch, impl_->planar_u32, impl_->scratch_u32);
        if (!unfilter_ok) {
            return false;
        }
    }

    const uint32_t actual_crc = is_raw
        ? recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(impl_->planar_u16.data()), ch.payload_raw_bytes})
        : recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(impl_->planar_u32.data()), ch.payload_raw_bytes});
    if (actual_crc != ch.payload_crc32) {
        return false;
    }

    out_batches.reserve(ch.block_count);
    size_t sample_cursor = 0;
    size_t trail_cursor = expected_meta_bytes;
    const bool extended = recording::has_extended_capture_header(lsrec_header_.fixed.version);
    const double batch_rate = (extended && (lsrec_header_.fixed.reserved_flags & recording::HAS_CHANNEL_RATE))
        ? lsrec_header_.fixed.channel_rate_hz : lsrec_header_.fixed.sample_rate_hz;

    for (uint32_t bi = 0; bi < ch.block_count; ++bi) {
        ArchEBlockMeta bm{};
        std::memcpy(&bm, dir_span.data() + bi * sizeof(ArchEBlockMeta), sizeof(bm));
        if (out_block_metas) {
            out_block_metas->push_back(bm);
        }
        if (sample_cursor + bm.points_per_channel > ch.total_samples_per_ch) {
            return false;
        }

        core::SampleBatch batch{};
        const uint64_t ts = bm.timestamp_ns;
        batch.sequence_id = bm.seq_id;
        batch.host_timestamp_ns = ts;
        batch.timestamp_seconds = static_cast<double>(ts) / NANOSECONDS_PER_SECOND;
        batch.source = core::SignalSource::RecordingReplay;
        batch.sample_rate_hz = batch_rate;
        batch.time_quality = lsrec_header_.fixed.version >= recording::CAPTURE_FORMAT_VERSION_3
            ? recording::decode_block_time_quality(bm.flags) : core::TimeQuality::InterpolatedOrInferred;
        batch.has_discontinuity = (bm.flags & recording::Flag_GapDetected) != 0;

        size_t active_i = 0;
        for (size_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
            if (!(bm.channel_mask & (1U << c))) {
                continue;
            }
            const size_t src_off = active_i * ch.total_samples_per_ch + sample_cursor;
            if (is_raw) {
                batch.raw_channels[c].assign(
                    impl_->planar_u16.data() + src_off,
                    impl_->planar_u16.data() + src_off + bm.points_per_channel);
                if (lsrec_header_.transforms) {
                    batch.transforms[c] =
                        lsrec_header_.transforms->channels[c].to_transform();
                }
            } else {
                batch.channels[c].resize(bm.points_per_channel);
                std::memcpy(batch.channels[c].data(),
                            impl_->planar_u32.data() + src_off,
                            bm.points_per_channel * sample_sz);
            }
            ++active_i;
        }
        if (bm.trailing_adc_words > 0) {
            const size_t tw_bytes = static_cast<size_t>(bm.trailing_adc_words) * sizeof(uint16_t);
            if (trail_cursor + tw_bytes > dir_span.size()) {
                return false;
            }
            batch.trailing_adc_words.resize(bm.trailing_adc_words);
            std::memcpy(batch.trailing_adc_words.data(), dir_span.data() + trail_cursor, tw_bytes);
            batch.physical_scan_width = bm.physical_scan_width;
            trail_cursor += tw_bytes;
        }
        sample_cursor += bm.points_per_channel;
        out_batches.push_back(std::move(batch));
    }
    return sample_cursor == ch.total_samples_per_ch;
}

bool ArchEReader::read_sample_window(
    uint64_t start_sample,
    uint64_t sample_count,
    std::vector<core::SampleBatch>& out_batches,
    uint64_t* out_bytes_read,
    uint64_t* out_decompressed_bytes) {
    out_batches.clear();
    if (out_bytes_read) {
        *out_bytes_read = 0;
    }
    if (out_decompressed_bytes) {
        *out_decompressed_bytes = 0;
    }
    if (chunks_.empty() || sample_count == 0) {
        return false;
    }

    auto first = seek_chunk_by_sample(start_sample);
    if (!first) {
        return false;
    }

    const uint64_t end_sample = start_sample + sample_count;
    std::vector<core::SampleBatch> tmp;
    for (size_t ci = *first; ci < chunks_.size(); ++ci) {
        if (chunks_[ci].header.first_sample_offset >= end_sample) {
            break;
        }
        if (!read_chunk_batches(ci, tmp, nullptr, out_bytes_read,
                                out_decompressed_bytes)) {
            return false;
        }
        for (auto &b : tmp) {
            out_batches.push_back(std::move(b));
        }
    }
    return !out_batches.empty();
}

bool ArchEReader::reconstruct_lsrec(
    const std::filesystem::path& output_lsrec,
    size_t& out_chunks_recovered,
    size_t& out_chunks_lost) {
    out_chunks_recovered = 0;
    out_chunks_lost = corrupted_chunks_skipped_;
    if (chunks_.empty()) {
        return false;
    }

    std::ofstream os(output_lsrec, std::ios::binary | std::ios::trunc);
    if (!os) {
        return false;
    }

    os.write(reinterpret_cast<const char*>(lsrec_header_.raw_header_bytes.data()),
             lsrec_header_.raw_header_bytes.size());
    if (!os) {
        return false;
    }

    const bool is_raw = recording::has_extended_capture_header(lsrec_header_.fixed.version) &&
                        lsrec_header_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);

    std::vector<core::SampleBatch> batches;
    std::vector<ArchEBlockMeta> metas;
    std::vector<uint8_t> payload_buf;

    for (size_t ci = 0; ci < chunks_.size(); ++ci) {
        if (!read_chunk_batches(ci, batches, &metas)) {
            ++out_chunks_lost;
            continue;
        }
        for (size_t bi = 0; bi < batches.size(); ++bi) {
            const auto& bm = metas[bi];
            const auto& batch = batches[bi];
            const uint8_t ch_count = std::popcount(bm.channel_mask);
            const size_t ch_bytes = static_cast<size_t>(bm.points_per_channel) * sample_sz;
            const size_t tw_bytes = static_cast<size_t>(bm.trailing_adc_words) * sizeof(uint16_t);
            const size_t payload_bytes = static_cast<size_t>(ch_count) * ch_bytes + tw_bytes;

            payload_buf.resize(payload_bytes);
            uint8_t* dst = payload_buf.data();
            for (size_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
                if (!(bm.channel_mask & (1U << c))) {
                    continue;
                }
                const void* src = is_raw ? static_cast<const void*>(batch.raw_channels[c].data())
                                         : static_cast<const void*>(batch.channels[c].data());
                std::memcpy(dst, src, ch_bytes);
                dst += ch_bytes;
            }
            if (tw_bytes > 0) {
                std::memcpy(dst, batch.trailing_adc_words.data(), tw_bytes);
            }

            recording::BlockHeader bh{};
            bh.sync_marker = recording::BLOCK_SYNC_MARKER;
            bh.seq_id = bm.seq_id;
            bh.timestamp_ns = bm.timestamp_ns;
            bh.points_per_channel = bm.points_per_channel;
            bh.payload_bytes = static_cast<uint32_t>(payload_bytes);
            bh.channel_mask = bm.channel_mask;
            bh.flags = bm.flags;
            bh.trailing_adc_words = bm.trailing_adc_words;
            bh.physical_scan_width = bm.physical_scan_width;
            bh.block_crc32 = bm.block_crc32;

            os.write(reinterpret_cast<const char*>(&bh), sizeof(bh));
            os.write(reinterpret_cast<const char*>(payload_buf.data()), payload_bytes);
            if (!os) {
                return false;
            }
        }
        ++out_chunks_recovered;
    }

    if (out_chunks_lost == 0 && !lsrec_trailer_.empty()) {
        os.write(reinterpret_cast<const char*>(lsrec_trailer_.data()), lsrec_trailer_.size());
    }
    os.flush();
    return out_chunks_recovered > 0 && static_cast<bool>(os);
}

} // namespace hantek::experimental
