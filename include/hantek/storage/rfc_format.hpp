#pragma once

#include <cstdint>
#include <vector>
#include <expected>
#include <iostream>
#include <span>
#include <cstring>

namespace hantek::storage {

enum class RfcError {
    InvalidSize,
    TooFewPoints,
    TooManyPoints,
    IoError,
    CorruptData
};

struct RfcWaveform {
    static constexpr size_t kHeaderSize = 8;
    static constexpr size_t kMaxPoints = 16'384; // Capacidade máxima típica de buffer no Hantek 1008C

    uint32_t num_points{4000};
    uint16_t volt_div{0};     // Código da escala V/div (mapeado para a tabela de hardware)
    uint16_t zero_pos{2048};   // Posição de zero offset ADC (típico 2048 para ADC 12-bit)
    std::vector<int16_t> samples{};

    [[nodiscard]] size_t expected_file_size() const noexcept {
        return kHeaderSize + (num_points * sizeof(int16_t));
    }
};

class RfcFormat {
public:
    static std::expected<RfcWaveform, RfcError> read(std::istream& is) {
        std::vector<char> buffer((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
        if (buffer.size() < RfcWaveform::kHeaderSize) {
            return std::unexpected(RfcError::InvalidSize);
        }

        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(buffer.data());

        RfcWaveform rfc{};
        // Offset 0x00: uint32_t num_points (4 bytes little-endian)
        std::memcpy(&rfc.num_points, ptr, sizeof(uint32_t));
        // Offset 0x04: uint16_t volt_div (2 bytes little-endian)
        std::memcpy(&rfc.volt_div, ptr + 4, sizeof(uint16_t));
        // Offset 0x06: uint16_t zero_pos (2 bytes little-endian)
        std::memcpy(&rfc.zero_pos, ptr + 6, sizeof(uint16_t));

        if (rfc.num_points == 0) {
            return std::unexpected(RfcError::TooFewPoints);
        }
        if (rfc.num_points > RfcWaveform::kMaxPoints) {
            return std::unexpected(RfcError::TooManyPoints);
        }

        size_t expected_size = RfcWaveform::kHeaderSize + (rfc.num_points * sizeof(int16_t));
        if (buffer.size() < expected_size) {
            return std::unexpected(RfcError::InvalidSize);
        }

        rfc.samples.resize(rfc.num_points);
        const uint8_t* sample_ptr = ptr + RfcWaveform::kHeaderSize;
        for (size_t i = 0; i < rfc.num_points; ++i) {
            int16_t sample = static_cast<int16_t>(
                static_cast<uint16_t>(sample_ptr[i * 2]) |
                (static_cast<uint16_t>(sample_ptr[i * 2 + 1]) << 8)
            );
            rfc.samples[i] = sample;
        }

        return rfc;
    }

    static std::expected<void, RfcError> write(std::ostream& os, const RfcWaveform& rfc) {
        if (rfc.num_points == 0 || rfc.samples.empty()) {
            return std::unexpected(RfcError::TooFewPoints);
        }
        if (rfc.num_points > RfcWaveform::kMaxPoints || rfc.samples.size() != rfc.num_points) {
            return std::unexpected(RfcError::TooManyPoints);
        }

        std::vector<uint8_t> out(rfc.expected_file_size());

        // Header (8 bytes)
        std::memcpy(out.data(), &rfc.num_points, sizeof(uint32_t));
        std::memcpy(out.data() + 4, &rfc.volt_div, sizeof(uint16_t));
        std::memcpy(out.data() + 6, &rfc.zero_pos, sizeof(uint16_t));

        // Sample data
        uint8_t* sample_ptr = out.data() + RfcWaveform::kHeaderSize;
        for (size_t i = 0; i < rfc.num_points; ++i) {
            uint16_t val = static_cast<uint16_t>(rfc.samples[i]);
            sample_ptr[i * 2] = static_cast<uint8_t>(val & 0xFF);
            sample_ptr[i * 2 + 1] = static_cast<uint8_t>((val >> 8) & 0xFF);
        }

        os.write(reinterpret_cast<const char*>(out.data()), out.size());
        if (!os.good()) {
            return std::unexpected(RfcError::IoError);
        }
        return {};
    }
};

} // namespace hantek::storage
