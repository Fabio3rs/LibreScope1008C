#pragma once

#include <cstdint>
#include <vector>
#include <array>
#include <string>
#include <iostream>
#include <expected>
#include <span>
#include <cstring>

namespace hantek::storage {

enum class SquError {
    InvalidMagic,
    InvalidSize,
    InvalidTrackCount,
    TooManyPoints,
    IoError,
    CorruptData
};

struct SquPattern {
    static constexpr size_t kMaxPoints = 1440;
    static constexpr int POSITION_OUTPUT_BITS = 8;
    static constexpr int INITIAL_LEVEL_WORDS = 8;
    static constexpr double DEFAULT_POSITION_DURATION_US = 50.0;
    static constexpr int DEFAULT_POSITION_COUNT = 40;
    static constexpr size_t kHeaderSize = 46;
    static constexpr size_t kBufferSize = 2880; // 1440 uint16_t words
    static constexpr size_t kTotalFileSize = kHeaderSize + kBufferSize; // 2926 bytes

    double speed_us{DEFAULT_POSITION_DURATION_US}; // Velocidade do passo em microssegundos
    uint16_t num_tracks{POSITION_OUTPUT_BITS};      // Normalmente 8 saídas lógicas (D0..D7)
    uint32_t num_points{DEFAULT_POSITION_COUNT};    // Quantidade de posições ativas (1 a 1440)
    std::array<uint16_t, INITIAL_LEVEL_WORDS> initial_levels{}; // Metadados de arquivo do editor Scope.
    
    // Cada palavra armazena os estados das trilhas (D0..D7 no byte menos significativo)
    std::array<uint16_t, kMaxPoints> words{};

    [[nodiscard]] bool get_bit(size_t point_idx, size_t track_idx) const {
        if (point_idx >= num_points || track_idx >= POSITION_OUTPUT_BITS) {
            return false;
        }
        return (words[point_idx] & (1 << track_idx)) != 0;
    }

    void set_bit(size_t point_idx, size_t track_idx, bool high) {
        if (point_idx >= kMaxPoints || track_idx >= POSITION_OUTPUT_BITS) {
            return;
        }
        if (high) {
            words[point_idx] |= static_cast<uint16_t>(1 << track_idx);
        } else {
            words[point_idx] &= static_cast<uint16_t>(~(1 << track_idx));
        }
    }
};

class SquFormat {
    // UTF-16LE "HTK-DSO" with a terminating zero code unit.
    static constexpr uint8_t MAGIC_BYTES[] = {
        0x48, 0x00, 0x54, 0x00, 0x4B, 0x00, 0x2D, 0x00,
        0x44, 0x00, 0x53, 0x00, 0x4F, 0x00, 0x00, 0x00
    };
    static constexpr int STEP_TIME_OFFSET_BYTES = 16;
    static constexpr int TRACK_COUNT_OFFSET_BYTES = 24;
    static constexpr int POSITION_COUNT_OFFSET_BYTES = 26;
    static constexpr int INITIAL_LEVELS_OFFSET_BYTES = 30;
    static constexpr int MAX_FILE_TRACK_COUNT = 16;

public:
    static std::expected<SquPattern, SquError> read(std::istream& is) {
        std::array<uint8_t, SquPattern::kTotalFileSize> buffer;
        if (!is.read(reinterpret_cast<char*>(buffer.data()), buffer.size())) {
            return std::unexpected(is.bad() ? SquError::IoError : SquError::InvalidSize);
        }

        const uint8_t* ptr = buffer.data();

        if (std::memcmp(ptr, MAGIC_BYTES, sizeof(MAGIC_BYTES)) != 0) {
            return std::unexpected(SquError::InvalidMagic);
        }

        SquPattern pat{};

        // Offset 0x10 (16): double speed_us (8 bytes little-endian)
        std::memcpy(&pat.speed_us, ptr + STEP_TIME_OFFSET_BYTES, sizeof(double));

        // Offset 0x18 (24): uint16_t tracks (2 bytes little-endian)
        std::memcpy(&pat.num_tracks, ptr + TRACK_COUNT_OFFSET_BYTES, sizeof(uint16_t));

        // Offset 0x1A (26): uint32_t points (4 bytes little-endian)
        std::memcpy(&pat.num_points, ptr + POSITION_COUNT_OFFSET_BYTES, sizeof(uint32_t));

        if (pat.num_tracks == 0 || pat.num_tracks > MAX_FILE_TRACK_COUNT) {
            return std::unexpected(SquError::InvalidTrackCount);
        }
        if (pat.num_points == 0 || pat.num_points > SquPattern::kMaxPoints) {
            return std::unexpected(SquError::TooManyPoints);
        }

        for (size_t i = 0; i < pat.initial_levels.size(); ++i) {
            pat.initial_levels[i] = static_cast<uint16_t>(ptr[INITIAL_LEVELS_OFFSET_BYTES + i * 2]) |
                                    (static_cast<uint16_t>(ptr[INITIAL_LEVELS_OFFSET_BYTES + i * 2 + 1]) << 8);
        }

        // Offset 0x2E (46): 2880 bytes com 1440 uint16_t
        const uint8_t* buf_ptr = ptr + SquPattern::kHeaderSize;
        for (size_t i = 0; i < SquPattern::kMaxPoints; ++i) {
            uint16_t w = static_cast<uint16_t>(buf_ptr[i * 2]) |
                         (static_cast<uint16_t>(buf_ptr[i * 2 + 1]) << 8);
            pat.words[i] = w;
        }

        return pat;
    }

    static std::expected<void, SquError> write(std::ostream& os, const SquPattern& pat) {
        if (pat.num_points == 0 || pat.num_points > SquPattern::kMaxPoints) {
            return std::unexpected(SquError::TooManyPoints);
        }

        std::array<uint8_t, SquPattern::kTotalFileSize> out{};

        std::memcpy(out.data(), MAGIC_BYTES, sizeof(MAGIC_BYTES));

        // Speed
        std::memcpy(out.data() + STEP_TIME_OFFSET_BYTES, &pat.speed_us, sizeof(double));

        // Tracks
        std::memcpy(out.data() + TRACK_COUNT_OFFSET_BYTES, &pat.num_tracks, sizeof(uint16_t));

        // Points
        std::memcpy(out.data() + POSITION_COUNT_OFFSET_BYTES, &pat.num_points, sizeof(uint32_t));

        for (size_t i = 0; i < pat.initial_levels.size(); ++i) {
            out[INITIAL_LEVELS_OFFSET_BYTES + i * 2] = static_cast<uint8_t>(pat.initial_levels[i]);
            out[INITIAL_LEVELS_OFFSET_BYTES + i * 2 + 1] = static_cast<uint8_t>(pat.initial_levels[i] >> 8);
        }

        // Buffer de 1440 palavras uint16_t em little-endian
        uint8_t* buf_ptr = out.data() + SquPattern::kHeaderSize;
        for (size_t i = 0; i < SquPattern::kMaxPoints; ++i) {
            buf_ptr[i * 2] = static_cast<uint8_t>(pat.words[i] & 0xFF);
            buf_ptr[i * 2 + 1] = static_cast<uint8_t>((pat.words[i] >> 8) & 0xFF);
        }

        os.write(reinterpret_cast<const char*>(out.data()), out.size());
        if (!os.good()) {
            return std::unexpected(SquError::IoError);
        }
        return {};
    }
};

} // namespace hantek::storage
