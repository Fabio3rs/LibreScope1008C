#pragma once

#include <cstdint>
#include <vector>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <expected>
#include "hantek/core/amr_parser.hpp"

namespace hantek::core {

class AmrWriter {
public:
    static std::vector<uint8_t> serialize(const AmrDocument& doc) {
        // Assinatura mágica UTF-16LE para "HTK-DSO-AM"
        static constexpr uint8_t MAGIC_DSO[20] = {
            'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0
        };

        const uint16_t num_channels = static_cast<uint16_t>(doc.channels.size());
        const uint32_t num_points = doc.points_per_channel;

        const size_t scales_bytes = static_cast<size_t>(num_channels) * 16;
        const size_t data_bytes = static_cast<size_t>(num_channels) * static_cast<size_t>(num_points) * sizeof(float);
        const size_t total_size = 26 + scales_bytes + data_bytes;

        std::vector<uint8_t> buffer(total_size, 0);

        // 1. Assinatura mágica (20 bytes)
        std::memcpy(buffer.data(), MAGIC_DSO, 20);

        // 2. Canais e Pontos (6 bytes)
        std::memcpy(buffer.data() + 20, &num_channels, sizeof(uint16_t));
        std::memcpy(buffer.data() + 22, &num_points, sizeof(uint32_t));

        // 3. Metadados de calibração por canal (2 doubles: max, min)
        size_t offset = 26;
        for (uint16_t ch = 0; ch < num_channels; ++ch) {
            double v_max = doc.channels[ch].calibration.max_voltage;
            double v_min = doc.channels[ch].calibration.min_voltage;
            std::memcpy(buffer.data() + offset, &v_max, sizeof(double));
            offset += sizeof(double);
            std::memcpy(buffer.data() + offset, &v_min, sizeof(double));
            offset += sizeof(double);
        }

        // 4. Amostras float32 por canal
        for (uint16_t ch = 0; ch < num_channels; ++ch) {
            const auto& samples = doc.channels[ch].samples;
            const size_t points_to_write = std::min<size_t>(num_points, samples.size());
            std::memcpy(buffer.data() + offset, samples.data(), points_to_write * sizeof(float));
            offset += num_points * sizeof(float);
        }

        return buffer;
    }

    static std::expected<void, ParseError> write_file(const std::filesystem::path& path, const AmrDocument& doc) {
        std::ofstream file(path, std::ios::binary);
        if (!file.is_open()) {
            return std::unexpected(ParseError::FileNotFound);
        }

        auto bytes = serialize(doc);
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (!file.good()) {
            return std::unexpected(ParseError::PayloadTruncated);
        }

        return {};
    }
};

} // namespace hantek::core
