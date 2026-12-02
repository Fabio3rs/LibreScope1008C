#pragma once

#include "hantek/recording/capture_format.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <optional>

namespace hantek::recording {

struct SegmentChecksum {
    uint64_t bytes = 0;
    uint32_t crc32 = 0;
};

inline std::optional<SegmentChecksum> segment_checksum(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    SegmentChecksum result;
    std::array<uint8_t, 64 * 1024> buffer;
    while (stream) {
        stream.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
        const auto bytes = static_cast<size_t>(stream.gcount());
        if (bytes) {
            result.bytes += bytes;
            result.crc32 = Crc32::calculate(std::span(buffer.data(), bytes), ~result.crc32);
        }
    }
    if (!stream.eof() || stream.bad()) {
        return std::nullopt;
    }
    return result;
}

} // namespace hantek::recording
