#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include <expected>
#include <iostream>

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
    static constexpr int DEFAULT_SAMPLE_COUNT = 4000;
    static constexpr int NOMINAL_ZERO_ADC_CODE = 2048;

    uint32_t num_points{DEFAULT_SAMPLE_COUNT};
    uint16_t volt_div{0};     // Código da escala V/div (mapeado para a tabela de hardware)
    uint16_t zero_pos{NOMINAL_ZERO_ADC_CODE}; // Posição de zero offset ADC (típico 2048 para ADC 12-bit)
    std::vector<int16_t> samples{};

    [[nodiscard]] size_t expected_file_size() const noexcept {
        return kHeaderSize + (num_points * sizeof(int16_t));
    }
};

class RfcFormat {
    static constexpr int POINT_COUNT_HIGH_WORD_OFFSET_BYTES = 2;
    static constexpr int VOLT_DIV_OFFSET_BYTES = 4;
    static constexpr int ADC_ZERO_OFFSET_BYTES = 6;

public:
    static std::expected<RfcWaveform, RfcError> read(std::istream& is) {
        std::array<uint8_t, RfcWaveform::kHeaderSize> header{};
        if (!is.read(reinterpret_cast<char *>(header.data()), header.size())) {
            return std::unexpected(is.bad() ? RfcError::IoError
                                            : RfcError::InvalidSize);
        }
        RfcWaveform rfc{};
        rfc.num_points = read_u16(header.data()) | (uint32_t{read_u16(header.data() + POINT_COUNT_HIGH_WORD_OFFSET_BYTES)} << 16);
        rfc.volt_div = read_u16(header.data() + VOLT_DIV_OFFSET_BYTES);
        rfc.zero_pos = read_u16(header.data() + ADC_ZERO_OFFSET_BYTES);

        if (rfc.num_points == 0) {
            return std::unexpected(RfcError::TooFewPoints);
        }
        if (rfc.num_points > RfcWaveform::kMaxPoints) {
            return std::unexpected(RfcError::TooManyPoints);
        }

        std::vector<uint8_t> payload(rfc.num_points * sizeof(int16_t));
        if (!is.read(reinterpret_cast<char *>(payload.data()),
                     payload.size())) {
            return std::unexpected(is.bad() ? RfcError::IoError
                                            : RfcError::InvalidSize);
        }
        if (is.peek() != std::char_traits<char>::eof()) {
            return std::unexpected(RfcError::InvalidSize);
        }
        if (is.bad()) {
            return std::unexpected(RfcError::IoError);
        }

        rfc.samples.resize(rfc.num_points);
        for (size_t i = 0; i < rfc.num_points; ++i) {
            rfc.samples[i] = static_cast<int16_t>(read_u16(payload.data() + i * 2));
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
        write_u16(out.data(), static_cast<uint16_t>(rfc.num_points));
        write_u16(out.data() + POINT_COUNT_HIGH_WORD_OFFSET_BYTES, static_cast<uint16_t>(rfc.num_points >> 16));
        write_u16(out.data() + VOLT_DIV_OFFSET_BYTES, rfc.volt_div);
        write_u16(out.data() + ADC_ZERO_OFFSET_BYTES, rfc.zero_pos);

        // Sample data
        uint8_t* sample_ptr = out.data() + RfcWaveform::kHeaderSize;
        for (size_t i = 0; i < rfc.num_points; ++i) {
            write_u16(sample_ptr + i * 2, static_cast<uint16_t>(rfc.samples[i]));
        }

        os.write(reinterpret_cast<const char*>(out.data()), out.size());
        if (!os.good()) {
            return std::unexpected(RfcError::IoError);
        }
        return {};
    }

private:
    static constexpr uint16_t read_u16(const uint8_t* bytes) noexcept {
        return static_cast<uint16_t>(bytes[0] | (uint16_t{bytes[1]} << 8));
    }

    static constexpr void write_u16(uint8_t* bytes, uint16_t value) noexcept {
        bytes[0] = static_cast<uint8_t>(value);
        bytes[1] = static_cast<uint8_t>(value >> 8);
    }
};

} // namespace hantek::storage
