#include "benchmarks/compression/columnar_meta.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

namespace hantek::experimental {

namespace {

constexpr uint8_t DIRECTORY_MAGIC = 0xD1U;
constexpr unsigned HEADER_KEEP_BLOCK_CRC = 0x01U;
constexpr unsigned AOS_SEPARATE_CRC_COLUMN = 0x02U;
constexpr unsigned HEADER_SPLIT_STATES = 0x04U;
constexpr unsigned SOA_VALID_HEADER_FLAGS = HEADER_KEEP_BLOCK_CRC | HEADER_SPLIT_STATES;
constexpr unsigned AOS_VALID_HEADER_FLAGS = SOA_VALID_HEADER_FLAGS | AOS_SEPARATE_CRC_COLUMN;

constexpr unsigned FILTERED_CONSECUTIVE_SEQUENCE = 0x0001U;
constexpr unsigned FILTERED_CONSTANT_POINT_COUNT = 0x0002U;
constexpr unsigned FILTERED_CONSTANT_CHANNEL_MASK = 0x0004U;
constexpr unsigned FILTERED_CONSTANT_BLOCK_FLAGS = 0x0008U;
constexpr unsigned FILTERED_TRAILING_ADC_WORDS = 0x0010U;
constexpr unsigned FILTERED_KEEP_BLOCK_CRC = 0x0020U;
constexpr unsigned FILTERED_SPLIT_STATES = 0x0040U;
constexpr unsigned FILTERED_VALID_PROPERTY_FLAGS =
    FILTERED_CONSECUTIVE_SEQUENCE | FILTERED_CONSTANT_POINT_COUNT | FILTERED_CONSTANT_CHANNEL_MASK |
    FILTERED_CONSTANT_BLOCK_FLAGS | FILTERED_TRAILING_ADC_WORDS | FILTERED_KEEP_BLOCK_CRC |
    FILTERED_SPLIT_STATES;

constexpr int VARINT_PAYLOAD_BITS = 7;
constexpr unsigned VARINT_CONTINUATION_BIT = 0x80U;
constexpr unsigned VARINT_PAYLOAD_MASK = 0x7FU;
constexpr int LE16_FIELD_BYTES = 2;
constexpr int LE32_FIELD_BYTES = 4;
constexpr int LE64_FIELD_BYTES = 8;

void append_le16(std::vector<uint8_t>& dst, uint16_t v) {
    dst.push_back(static_cast<uint8_t>(v & 0xFFU));
    dst.push_back(static_cast<uint8_t>((v >> 8) & 0xFFU));
}

void append_le32(std::vector<uint8_t>& dst, uint32_t v) {
    for (int i = 0; i < LE32_FIELD_BYTES; ++i) {
        dst.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFFU));
    }
}

void append_le64(std::vector<uint8_t>& dst, uint64_t v) {
    for (int i = 0; i < LE64_FIELD_BYTES; ++i) {
        dst.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFFU));
    }
}

void append_varint_u64(std::vector<uint8_t>& dst, uint64_t v) {
    while (v >= VARINT_CONTINUATION_BIT) {
        dst.push_back(static_cast<uint8_t>((v & VARINT_PAYLOAD_MASK) | VARINT_CONTINUATION_BIT));
        v >>= VARINT_PAYLOAD_BITS;
    }
    dst.push_back(static_cast<uint8_t>(v));
}

constexpr uint64_t zigzag_encode_u64(uint64_t diff) noexcept {
    constexpr int SIGN_BIT_SHIFT = std::numeric_limits<int64_t>::digits;
    const int64_t s = static_cast<int64_t>(diff);
    return (static_cast<uint64_t>(s) << 1) ^ static_cast<uint64_t>(s >> SIGN_BIT_SHIFT);
}

constexpr uint64_t zigzag_decode_u64(uint64_t z) noexcept {
    return (z >> 1) ^ static_cast<uint64_t>(-static_cast<int64_t>(z & 1U));
}

struct Cursor {
    const uint8_t* ptr{nullptr};
    size_t rem{0};

    bool read_u8(uint8_t& out) noexcept {
        if (rem < 1) {
            return false;
        }
        out = *ptr++;
        --rem;
        return true;
    }

    bool read_le16(uint16_t& out) noexcept {
        if (rem < LE16_FIELD_BYTES) {
            return false;
        }
        out = static_cast<uint16_t>(ptr[0]) | (static_cast<uint16_t>(ptr[1]) << 8);
        ptr += LE16_FIELD_BYTES;
        rem -= LE16_FIELD_BYTES;
        return true;
    }

    bool read_le32(uint32_t& out) noexcept {
        if (rem < LE32_FIELD_BYTES) {
            return false;
        }
        out = static_cast<uint32_t>(ptr[0]) |
              (static_cast<uint32_t>(ptr[1]) << 8) |
              (static_cast<uint32_t>(ptr[2]) << 16) |
              (static_cast<uint32_t>(ptr[3]) << 24);
        ptr += LE32_FIELD_BYTES;
        rem -= LE32_FIELD_BYTES;
        return true;
    }

    bool read_le64(uint64_t& out) noexcept {
        if (rem < LE64_FIELD_BYTES) {
            return false;
        }
        out = 0;
        for (int i = 0; i < LE64_FIELD_BYTES; ++i) {
            out |= static_cast<uint64_t>(ptr[i]) << (8 * i);
        }
        ptr += LE64_FIELD_BYTES;
        rem -= LE64_FIELD_BYTES;
        return true;
    }

    bool read_varint_u64(uint64_t& out) noexcept {
        out = 0;
        unsigned shift = 0;
        constexpr int LAST_U64_VARINT_SHIFT =
            (std::numeric_limits<uint64_t>::digits - 1) / VARINT_PAYLOAD_BITS * VARINT_PAYLOAD_BITS;
        constexpr int MAX_U64_VARINT_BYTES = LAST_U64_VARINT_SHIFT / VARINT_PAYLOAD_BITS + 1;
        // Only the lowest payload bit of the tenth byte fits in a uint64_t.
        constexpr unsigned LAST_U64_VARINT_OVERFLOW_MASK = VARINT_PAYLOAD_MASK & ~1U;
        for (int i = 0; i < MAX_U64_VARINT_BYTES; ++i) {
            if (rem == 0) {
                return false;
            }
            const uint8_t b = *ptr++;
            --rem;
            if (shift == LAST_U64_VARINT_SHIFT && (b & LAST_U64_VARINT_OVERFLOW_MASK) != 0) {
                return false;
            }
            out |= static_cast<uint64_t>(b & VARINT_PAYLOAD_MASK) << shift;
            if ((b & VARINT_CONTINUATION_BIT) == 0) {
                return true;
            }
            shift += VARINT_PAYLOAD_BITS;
        }
        return false;
    }

    bool read_bytes(uint8_t* dst, size_t n) noexcept {
        if (rem < n) {
            return false;
        }
        if (n > 0) {
            std::memcpy(dst, ptr, n);
        }
        ptr += n;
        rem -= n;
        return true;
    }
};

void encode_u32_rle(std::vector<uint8_t>& dst, std::span<const uint32_t> vals) {
    size_t i = 0;
    while (i < vals.size()) {
        const uint32_t v = vals[i];
        size_t run = 1;
        while (i + run < vals.size() && vals[i + run] == v) {
            ++run;
        }
        append_varint_u64(dst, run);
        append_varint_u64(dst, v);
        i += run;
    }
}

bool decode_u32_rle(Cursor& c, size_t count, std::vector<uint32_t>& out) {
    out.clear();
    out.reserve(count);
    while (out.size() < count) {
        uint64_t run = 0;
        uint64_t val = 0;
        if (!c.read_varint_u64(run) || !c.read_varint_u64(val)) {
            return false;
        }
        if (run == 0 || run > count - out.size() ||
            val > std::numeric_limits<uint32_t>::max()) {
            return false;
        }
        out.insert(out.end(), static_cast<size_t>(run), static_cast<uint32_t>(val));
    }
    return true;
}

void encode_u8_rle(std::vector<uint8_t>& dst, std::span<const uint8_t> vals) {
    size_t i = 0;
    while (i < vals.size()) {
        const uint8_t v = vals[i];
        size_t run = 1;
        while (i + run < vals.size() && vals[i + run] == v) {
            ++run;
        }
        append_varint_u64(dst, run);
        dst.push_back(v);
        i += run;
    }
}

bool decode_u8_rle(Cursor& c, size_t count, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(count);
    while (out.size() < count) {
        uint64_t run = 0;
        uint8_t val = 0;
        if (!c.read_varint_u64(run) || !c.read_u8(val)) {
            return false;
        }
        if (run == 0 || run > count - out.size()) {
            return false;
        }
        out.insert(out.end(), static_cast<size_t>(run), val);
    }
    return true;
}

} // namespace

bool encode_block_directory(
    DirLayout layout,
    CrcStrategy crc_strategy,
    std::span<const ArchEV2BlockMeta> blocks,
    std::span<const uint16_t> trailing_words_flat,
    std::vector<uint8_t>& out_bytes,
    DirEncodeStats* out_stats) {
    out_bytes.clear();
    const size_t n = blocks.size();
    if (n == 0) {
        return false;
    }

    size_t expected_tw = 0;
    for (const auto &b : blocks) {
        expected_tw += b.trailing_adc_words;
    }
    if (expected_tw != trailing_words_flat.size()) {
        return false;
    }

    const size_t baseline_aos_sz = n * 28 + trailing_words_flat.size() * sizeof(uint16_t);

    const bool keep_crc = crc_strategy != CrcStrategy::OmitVerifiedReconstruct;
    bool has_splits = false;
    for (const auto& b : blocks) {
        if (b.split_state != BlockSplitState::Whole) {
            has_splits = true;
            break;
        }
    }

    if (layout == DirLayout::AoS) {
        // AoS format:
        // [0] uint8_t magic (0xD1)
        // [1] uint8_t flags (bit0: keep_crc, bit1: sep_crc, bit2: has_splits)
        // [2..] entries (without CRC if !keep_crc or if sep_crc), then optional CRCs, then trailing words
        const bool sep_crc = (crc_strategy == CrcStrategy::SeparateColumn);
        uint8_t hdr_flags = 0;
        if (keep_crc) {
            hdr_flags |= HEADER_KEEP_BLOCK_CRC;
        }
        if (sep_crc) {
            hdr_flags |= AOS_SEPARATE_CRC_COLUMN;
        }
        if (has_splits) {
            hdr_flags |= HEADER_SPLIT_STATES;
        }
        out_bytes.reserve(2 + baseline_aos_sz + (has_splits ? n : 0));
        out_bytes.push_back(DIRECTORY_MAGIC);
        out_bytes.push_back(hdr_flags);
        for (const auto& b : blocks) {
            append_le64(out_bytes, b.seq_id);
            append_le64(out_bytes, b.timestamp_ns);
            append_le32(out_bytes, b.points_per_channel);
            out_bytes.push_back(b.channel_mask);
            out_bytes.push_back(b.flags);
            out_bytes.push_back(b.trailing_adc_words);
            out_bytes.push_back(b.physical_scan_width);
            if (has_splits) {
                out_bytes.push_back(static_cast<uint8_t>(b.split_state));
            }
            if (keep_crc && !sep_crc) {
                append_le32(out_bytes, b.block_crc32);
            }
        }
        if (keep_crc && sep_crc) {
            for (const auto &b : blocks) {
                append_le32(out_bytes, b.block_crc32);
            }
        }
        for (uint16_t w : trailing_words_flat) {
            append_le16(out_bytes, w);
        }
    } else if (layout == DirLayout::SoA) {
        // Raw columnar arrays without varint/RLE transforms
        const uint8_t hdr_flags = static_cast<uint8_t>(
            (keep_crc ? HEADER_KEEP_BLOCK_CRC : 0U) | (has_splits ? HEADER_SPLIT_STATES : 0U));
        out_bytes.push_back(DIRECTORY_MAGIC);
        out_bytes.push_back(hdr_flags);
        for (const auto &b : blocks) {
            append_le64(out_bytes, b.seq_id);
        }
        for (const auto &b : blocks) {
            append_le64(out_bytes, b.timestamp_ns);
        }
        for (const auto &b : blocks) {
            append_le32(out_bytes, b.points_per_channel);
        }
        for (const auto &b : blocks) {
            out_bytes.push_back(b.channel_mask);
        }
        for (const auto &b : blocks) {
            out_bytes.push_back(b.flags);
        }
        for (const auto &b : blocks) {
            out_bytes.push_back(b.trailing_adc_words);
        }
        for (const auto &b : blocks) {
            out_bytes.push_back(b.physical_scan_width);
        }
        if (has_splits) {
            for (const auto &b : blocks) {
                out_bytes.push_back(static_cast<uint8_t>(b.split_state));
            }
        }
        if (keep_crc) {
            for (const auto &b : blocks) {
                append_le32(out_bytes, b.block_crc32);
            }
        }
        for (uint16_t w : trailing_words_flat) {
            append_le16(out_bytes, w);
        }
    } else {
        // SoAFiltered (2) and SoAConstHoisted (3):
        // Analyze chunk properties; in SoAFiltered we still apply delta+zigzag+varint + RLE;
        // in SoAConstHoisted we additionally omit constant columns completely via header flags!
        bool seq_consec = true;
        bool const_pts = true;
        bool const_mask = true;
        bool const_flags = true;
        for (size_t i = 0; i < n; ++i) {
            if (i > 0 && blocks[i].seq_id != blocks[i - 1].seq_id + 1) {
                seq_consec = false;
            }
            if (blocks[i].points_per_channel != blocks[0].points_per_channel) {
                const_pts = false;
            }
            if (blocks[i].channel_mask != blocks[0].channel_mask) {
                const_mask = false;
            }
            if (blocks[i].flags != blocks[0].flags) {
                const_flags = false;
            }
        }
        const bool hoist = (layout == DirLayout::SoAConstHoisted);
        uint16_t prop_flags = 0;
        if (hoist && seq_consec) {
            prop_flags |= FILTERED_CONSECUTIVE_SEQUENCE;
        }
        if (hoist && const_pts) {
            prop_flags |= FILTERED_CONSTANT_POINT_COUNT;
        }
        if (hoist && const_mask) {
            prop_flags |= FILTERED_CONSTANT_CHANNEL_MASK;
        }
        if (hoist && const_flags) {
            prop_flags |= FILTERED_CONSTANT_BLOCK_FLAGS;
        }
        if (!trailing_words_flat.empty()) {
            prop_flags |= FILTERED_TRAILING_ADC_WORDS;
        }
        if (keep_crc) {
            prop_flags |= FILTERED_KEEP_BLOCK_CRC;
        }
        if (has_splits) {
            prop_flags |= FILTERED_SPLIT_STATES;
        }

        out_bytes.push_back(DIRECTORY_MAGIC);
        append_le16(out_bytes, prop_flags);

        // 1. Sequences: either implicit consecutive (first_seq only) or ZigZag(delta1 - 1) varints
        append_le64(out_bytes, blocks[0].seq_id);
        if (!(prop_flags & FILTERED_CONSECUTIVE_SEQUENCE)) {
            for (size_t i = 1; i < n; ++i) {
                const uint64_t step_minus_1 = (blocks[i].seq_id - blocks[i - 1].seq_id) - 1ULL;
                append_varint_u64(out_bytes, zigzag_encode_u64(step_minus_1));
            }
        }

        // 2. Timestamps: ts[0] raw + 2nd-order delta ZigZag ULEB128 varint (preserves regressions/discontinuities)
        append_le64(out_bytes, blocks[0].timestamp_ns);
        uint64_t prev_d1 = 0;
        for (size_t i = 1; i < n; ++i) {
            const uint64_t d1 = blocks[i].timestamp_ns - blocks[i - 1].timestamp_ns;
            const uint64_t d2 = d1 - prev_d1;
            prev_d1 = d1;
            append_varint_u64(out_bytes, zigzag_encode_u64(d2));
        }

        // 3. Points per channel: hoisted scalar or RLE
        if (prop_flags & FILTERED_CONSTANT_POINT_COUNT) {
            append_varint_u64(out_bytes, blocks[0].points_per_channel);
        } else {
            std::vector<uint32_t> pts(n);
            for (size_t i = 0; i < n; ++i) {
                pts[i] = blocks[i].points_per_channel;
            }
            encode_u32_rle(out_bytes, pts);
        }

        // 4. Channel masks: hoisted or RLE
        if (prop_flags & FILTERED_CONSTANT_CHANNEL_MASK) {
            out_bytes.push_back(blocks[0].channel_mask);
        } else {
            std::vector<uint8_t> masks(n);
            for (size_t i = 0; i < n; ++i) {
                masks[i] = blocks[i].channel_mask;
            }
            encode_u8_rle(out_bytes, masks);
        }

        // 5. Flags: hoisted or RLE
        if (prop_flags & FILTERED_CONSTANT_BLOCK_FLAGS) {
            out_bytes.push_back(blocks[0].flags);
        } else {
            std::vector<uint8_t> fl(n);
            for (size_t i = 0; i < n; ++i) {
                fl[i] = blocks[i].flags;
            }
            encode_u8_rle(out_bytes, fl);
        }

        // 6. Trailing ADC metadata + words (omitted completely when 0!)
        if (prop_flags & FILTERED_TRAILING_ADC_WORDS) {
            std::vector<uint8_t> tw_cnt(n), psw(n);
            for (size_t i = 0; i < n; ++i) {
                tw_cnt[i] = blocks[i].trailing_adc_words;
                psw[i] = blocks[i].physical_scan_width;
            }
            encode_u8_rle(out_bytes, tw_cnt);
            encode_u8_rle(out_bytes, psw);
            for (uint16_t w : trailing_words_flat) {
                append_le16(out_bytes, w);
            }
        }

        // 7. Split states if present
        if (prop_flags & FILTERED_SPLIT_STATES) {
            std::vector<uint8_t> ss(n);
            for (size_t i = 0; i < n; ++i) {
                ss[i] = static_cast<uint8_t>(blocks[i].split_state);
            }
            encode_u8_rle(out_bytes, ss);
        }

        // 8. Block CRCs (separate stream at end if kept)
        if (prop_flags & FILTERED_KEEP_BLOCK_CRC) {
            for (const auto &b : blocks) {
                append_le32(out_bytes, b.block_crc32);
            }
        }
    }

    if (out_stats) {
        out_stats->raw_unencoded_bytes = baseline_aos_sz;
        out_stats->encoded_dir_bytes = out_bytes.size();
    }
    return true;
}

bool decode_block_directory(
    DirLayout layout,
    CrcStrategy crc_strategy,
    std::span<const uint8_t> encoded,
    size_t expected_block_count,
    size_t max_allowed_trailing_words,
    std::vector<ArchEV2BlockMeta>& out_blocks,
    std::vector<uint16_t>& out_trailing_words_flat) {
    out_blocks.clear();
    out_trailing_words_flat.clear();
    constexpr int MAX_DIRECTORY_BLOCKS = 4'000'000;
    if (expected_block_count == 0 || expected_block_count > MAX_DIRECTORY_BLOCKS) {
        return false;
    }

    Cursor c{encoded.data(), encoded.size()};
    uint8_t magic = 0;
    if (!c.read_u8(magic) || magic != DIRECTORY_MAGIC) {
        return false;
    }

    out_blocks.resize(expected_block_count);

    auto read_trailing = [&](size_t expected_tw) -> bool {
        if (expected_tw > max_allowed_trailing_words || c.rem != expected_tw * sizeof(uint16_t)) {
            return false;
        }
        out_trailing_words_flat.resize(expected_tw);
        for (size_t i = 0; i < expected_tw; ++i) {
            if (!c.read_le16(out_trailing_words_flat[i])) {
                return false;
            }
        }
        return c.rem == 0;
    };

    if (layout == DirLayout::AoS) {
        uint8_t hdr_flags = 0;
        if (!c.read_u8(hdr_flags) || (hdr_flags & ~AOS_VALID_HEADER_FLAGS) != 0) {
            return false;
        }
        const bool keep_crc = (hdr_flags & HEADER_KEEP_BLOCK_CRC) != 0;
        const bool sep_crc = (hdr_flags & AOS_SEPARATE_CRC_COLUMN) != 0;
        const bool has_splits = (hdr_flags & HEADER_SPLIT_STATES) != 0;
        if (keep_crc !=
            (crc_strategy != CrcStrategy::OmitVerifiedReconstruct)) {
            return false;
        }

        size_t total_tw = 0;
        for (size_t i = 0; i < expected_block_count; ++i) {
            auto& b = out_blocks[i];
            uint8_t ss = 0;
            if (!c.read_le64(b.seq_id) || !c.read_le64(b.timestamp_ns) ||
                !c.read_le32(b.points_per_channel) || !c.read_u8(b.channel_mask) ||
                !c.read_u8(b.flags) || !c.read_u8(b.trailing_adc_words) ||
                !c.read_u8(b.physical_scan_width)) {
                return false;
            }
            if (has_splits) {
                if (!c.read_u8(ss) || ss > 3) {
                    return false;
                }
                b.split_state = static_cast<BlockSplitState>(ss);
            }
            if (keep_crc && !sep_crc) {
                if (!c.read_le32(b.block_crc32)) {
                    return false;
                }
            }
            total_tw += b.trailing_adc_words;
        }
        if (keep_crc && sep_crc) {
            for (size_t i = 0; i < expected_block_count; ++i) {
                if (!c.read_le32(out_blocks[i].block_crc32)) {
                    return false;
                }
            }
        }
        return read_trailing(total_tw);
    }

    if (layout == DirLayout::SoA) {
        uint8_t hdr_flags = 0;
        if (!c.read_u8(hdr_flags) || (hdr_flags & ~SOA_VALID_HEADER_FLAGS) != 0) {
            return false;
        }
        const bool keep_crc = (hdr_flags & HEADER_KEEP_BLOCK_CRC) != 0;
        const bool has_splits = (hdr_flags & HEADER_SPLIT_STATES) != 0;
        if (keep_crc !=
            (crc_strategy != CrcStrategy::OmitVerifiedReconstruct)) {
            return false;
        }

        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_le64(out_blocks[i].seq_id)) {
                return false;
            }
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_le64(out_blocks[i].timestamp_ns)) {
                return false;
            }
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_le32(out_blocks[i].points_per_channel)) {
                return false;
            }
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_u8(out_blocks[i].channel_mask)) {
                return false;
            }
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_u8(out_blocks[i].flags)) {
                return false;
            }
        }
        size_t total_tw = 0;
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_u8(out_blocks[i].trailing_adc_words)) {
                return false;
            }
            total_tw += out_blocks[i].trailing_adc_words;
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_u8(out_blocks[i].physical_scan_width)) {
                return false;
            }
        }
        if (has_splits) {
            for (size_t i = 0; i < expected_block_count; ++i) {
                uint8_t ss = 0;
                if (!c.read_u8(ss) || ss > 3) {
                    return false;
                }
                out_blocks[i].split_state = static_cast<BlockSplitState>(ss);
            }
        }
        if (keep_crc) {
            for (size_t i = 0; i < expected_block_count; ++i) {
                if (!c.read_le32(out_blocks[i].block_crc32)) {
                    return false;
                }
            }
        }
        return read_trailing(total_tw);
    }

    // SoAFiltered / SoAConstHoisted
    uint16_t prop_flags = 0;
    if (!c.read_le16(prop_flags) || (prop_flags & ~FILTERED_VALID_PROPERTY_FLAGS) != 0) {
        return false;
    }
    const bool seq_consec = (prop_flags & FILTERED_CONSECUTIVE_SEQUENCE) != 0;
    const bool const_pts = (prop_flags & FILTERED_CONSTANT_POINT_COUNT) != 0;
    const bool const_mask = (prop_flags & FILTERED_CONSTANT_CHANNEL_MASK) != 0;
    const bool const_flags = (prop_flags & FILTERED_CONSTANT_BLOCK_FLAGS) != 0;
    const bool has_tw = (prop_flags & FILTERED_TRAILING_ADC_WORDS) != 0;
    const bool keep_crc = (prop_flags & FILTERED_KEEP_BLOCK_CRC) != 0;
    const bool has_splits = (prop_flags & FILTERED_SPLIT_STATES) != 0;
    if (keep_crc != (crc_strategy != CrcStrategy::OmitVerifiedReconstruct)) {
        return false;
    }

    if (!c.read_le64(out_blocks[0].seq_id)) {
        return false;
    }
    if (seq_consec) {
        for (size_t i = 1; i < expected_block_count; ++i) {
            out_blocks[i].seq_id = out_blocks[i - 1].seq_id + 1ULL;
        }
    } else {
        for (size_t i = 1; i < expected_block_count; ++i) {
            uint64_t z = 0;
            if (!c.read_varint_u64(z)) {
                return false;
            }
            const uint64_t step_minus_1 = zigzag_decode_u64(z);
            out_blocks[i].seq_id = out_blocks[i - 1].seq_id + step_minus_1 + 1ULL;
        }
    }

    if (!c.read_le64(out_blocks[0].timestamp_ns)) {
        return false;
    }
    uint64_t prev_d1 = 0;
    for (size_t i = 1; i < expected_block_count; ++i) {
        uint64_t z = 0;
        if (!c.read_varint_u64(z)) {
            return false;
        }
        const uint64_t d2 = zigzag_decode_u64(z);
        const uint64_t d1 = prev_d1 + d2;
        prev_d1 = d1;
        out_blocks[i].timestamp_ns = out_blocks[i - 1].timestamp_ns + d1;
    }

    if (const_pts) {
        uint64_t p = 0;
        if (!c.read_varint_u64(p) || p > std::numeric_limits<uint32_t>::max()) {
            return false;
        }
        for (auto &b : out_blocks) {
            b.points_per_channel = static_cast<uint32_t>(p);
        }
    } else {
        std::vector<uint32_t> pts;
        if (!decode_u32_rle(c, expected_block_count, pts)) {
            return false;
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            out_blocks[i].points_per_channel = pts[i];
        }
    }

    if (const_mask) {
        uint8_t m = 0;
        if (!c.read_u8(m)) {
            return false;
        }
        for (auto &b : out_blocks) {
            b.channel_mask = m;
        }
    } else {
        std::vector<uint8_t> masks;
        if (!decode_u8_rle(c, expected_block_count, masks)) {
            return false;
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            out_blocks[i].channel_mask = masks[i];
        }
    }

    if (const_flags) {
        uint8_t f = 0;
        if (!c.read_u8(f)) {
            return false;
        }
        for (auto &b : out_blocks) {
            b.flags = f;
        }
    } else {
        std::vector<uint8_t> fl;
        if (!decode_u8_rle(c, expected_block_count, fl)) {
            return false;
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            out_blocks[i].flags = fl[i];
        }
    }

    size_t total_tw = 0;
    if (has_tw) {
        std::vector<uint8_t> tw_cnt, psw;
        if (!decode_u8_rle(c, expected_block_count, tw_cnt) ||
            !decode_u8_rle(c, expected_block_count, psw)) {
            return false;
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            out_blocks[i].trailing_adc_words = tw_cnt[i];
            out_blocks[i].physical_scan_width = psw[i];
            total_tw += tw_cnt[i];
        }
        if (total_tw > max_allowed_trailing_words) {
            return false;
        }
        out_trailing_words_flat.resize(total_tw);
        for (size_t i = 0; i < total_tw; ++i) {
            if (!c.read_le16(out_trailing_words_flat[i])) {
                return false;
            }
        }
    }

    if (has_splits) {
        std::vector<uint8_t> ss;
        if (!decode_u8_rle(c, expected_block_count, ss)) {
            return false;
        }
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (ss[i] > 3) {
                return false;
            }
            out_blocks[i].split_state = static_cast<BlockSplitState>(ss[i]);
        }
    }

    if (keep_crc) {
        for (size_t i = 0; i < expected_block_count; ++i) {
            if (!c.read_le32(out_blocks[i].block_crc32)) {
                return false;
            }
        }
    }

    return c.rem == 0;
}

} // namespace hantek::experimental
