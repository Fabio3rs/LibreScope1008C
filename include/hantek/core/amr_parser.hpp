#pragma once

#include <cstdint>
#include <vector>
#include <string>
#include <string_view>
#include <expected>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <span>

namespace hantek::core {

enum class AmrFormatType {
    StandardFloat = 0, // Assinatura "HTK-DSO-AM" (amostras em float32)
    RawAdc = 1         // Assinatura "HTK-NEW-AM" (amostras em uint16)
};

enum class ParseError {
    FileNotFound,
    FileTooSmall,
    InvalidMagic,
    CorruptedHeader,
    PayloadTruncated,
    UnsupportedVersion
};

struct ChannelCalibration {
    double max_voltage{0.0};
    double min_voltage{0.0};
};

struct AmrChannel {
    ChannelCalibration calibration;
    std::vector<float> samples; // Amostras analógicas escaladas em Volts
};

struct AmrDocument {
    AmrFormatType format_type{AmrFormatType::StandardFloat};
    uint16_t channel_count{0};
    uint32_t points_per_channel{0};
    std::vector<AmrChannel> channels;

    [[nodiscard]] double duration_seconds(double sample_rate_hz) const noexcept {
        if (sample_rate_hz <= 0.0 || points_per_channel == 0) {
            return 0.0;
        }
        return static_cast<double>(points_per_channel) / sample_rate_hz;
    }
};

class AmrParser {
public:
    static std::expected<AmrDocument, ParseError> parse_file(const std::filesystem::path& file_path) {
        std::ifstream file(file_path, std::ios::binary);
        if (!file.is_open()) {
            return std::unexpected(ParseError::FileNotFound);
        }

        file.seekg(0, std::ios::end);
        const auto file_size = file.tellg();
        file.seekg(0, std::ios::beg);

        if (file_size < 26) {
            return std::unexpected(ParseError::FileTooSmall);
        }

        std::vector<uint8_t> buffer(static_cast<size_t>(file_size));
        if (!file.read(reinterpret_cast<char*>(buffer.data()), file_size)) {
            return std::unexpected(ParseError::PayloadTruncated);
        }

        return parse_bytes(buffer);
    }

    static std::expected<AmrDocument, ParseError> parse_bytes(std::span<const uint8_t> bytes) {
        if (bytes.size() < 26) {
            return std::unexpected(ParseError::FileTooSmall);
        }

        // 1. Verifica Assinatura Mágica de 20 bytes (UTF-16LE para "HTK-DSO-AM" ou "HTK-NEW-AM")
        static constexpr uint8_t MAGIC_DSO[20] = {
            'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0
        };
        static constexpr uint8_t MAGIC_NEW[20] = {
            'H', 0, 'T', 0, 'K', 0, '-', 0, 'N', 0, 'E', 0, 'W', 0, '-', 0, 'A', 0, 'M', 0
        };

        AmrFormatType format = AmrFormatType::StandardFloat;
        if (std::memcmp(bytes.data(), MAGIC_DSO, 20) == 0) {
            format = AmrFormatType::StandardFloat;
        } else if (std::memcmp(bytes.data(), MAGIC_NEW, 20) == 0) {
            format = AmrFormatType::RawAdc;
        } else {
            return std::unexpected(ParseError::InvalidMagic);
        }

        // 2. Lê número de canais e número de pontos (little-endian)
        uint16_t num_channels = 0;
        uint32_t num_points = 0;
        std::memcpy(&num_channels, bytes.data() + 20, sizeof(uint16_t));
        std::memcpy(&num_points, bytes.data() + 22, sizeof(uint32_t));

        if (num_channels == 0 || num_points == 0) {
            return std::unexpected(ParseError::CorruptedHeader);
        }

        // 3. Valida tamanho do payload
        const size_t scales_bytes = static_cast<size_t>(num_channels) * 16;
        const size_t sample_size = (format == AmrFormatType::StandardFloat) ? 4 : 2;
        const size_t data_bytes = static_cast<size_t>(num_channels) * static_cast<size_t>(num_points) * sample_size;
        const size_t expected_total_size = 26 + scales_bytes + data_bytes;

        if (bytes.size() < expected_total_size) {
            return std::unexpected(ParseError::PayloadTruncated);
        }

        AmrDocument doc;
        doc.format_type = format;
        doc.channel_count = num_channels;
        doc.points_per_channel = num_points;
        doc.channels.resize(num_channels);

        // 4. Lê metadados de calibração de escala (2 doubles por canal: max e min)
        size_t offset = 26;
        for (uint16_t ch = 0; ch < num_channels; ++ch) {
            std::memcpy(&doc.channels[ch].calibration.max_voltage, bytes.data() + offset, sizeof(double));
            offset += sizeof(double);
            std::memcpy(&doc.channels[ch].calibration.min_voltage, bytes.data() + offset, sizeof(double));
            offset += sizeof(double);
            doc.channels[ch].samples.resize(num_points);
        }

        // 5. Lê amostras para cada canal
        for (uint16_t ch = 0; ch < num_channels; ++ch) {
            if (format == AmrFormatType::StandardFloat) {
                std::memcpy(doc.channels[ch].samples.data(), bytes.data() + offset, num_points * sizeof(float));
                offset += num_points * sizeof(float);
            } else {
                // Formato RawAdc: converte uint16 para float proporcional
                const double v_min = doc.channels[ch].calibration.min_voltage;
                const double v_max = doc.channels[ch].calibration.max_voltage;
                const double v_span = v_max - v_min;
                for (uint32_t pt = 0; pt < num_points; ++pt) {
                    uint16_t raw_val = 0;
                    std::memcpy(&raw_val, bytes.data() + offset, sizeof(uint16_t));
                    offset += sizeof(uint16_t);
                    // Mapeia 12-bit ADC (0..4095) para Volts
                    doc.channels[ch].samples[pt] = static_cast<float>(v_min + (static_cast<double>(raw_val) / 4095.0) * v_span);
                }
            }
        }

        return doc;
    }
};

} // namespace hantek::core
