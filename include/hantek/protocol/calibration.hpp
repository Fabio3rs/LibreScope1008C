#pragma once

#include <cstdint>
#include <array>
#include <span>
#include <vector>
#include <optional>
#include <expected>
#include <cmath>
#include <string_view>
#include "hantek/core/types.hpp"
#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/protocol/commands.hpp"

namespace hantek::protocol {

/// Tabela de Calibração de Zero / Offset lida da EEPROM do Hantek 1008C
/// Despejada via opcodes 0xB5 (banco 1, 64 bytes) e 0xB6 (banco 2, 64 bytes).
/// Formato: 64 palavras de 16 bits little-endian (128 bytes no total).
/// Disposição interna auditada em Scope.exe (0x004396D1 e 0x004378D0):
/// - Palavras 0..7   (Grupo 0): Offset para Range 0 (GND / 0V), nominal 2048.
/// - Palavras 8..15  (Grupo 1): Offset para Range 1 (+/- 400 mV), fábrica ~1890-1930.
/// - Palavras 16..23 (Grupo 2): Offset para Range 2 (+/- 2.5 V), fábrica ~1930-1960.
/// - Palavras 24..31 (Grupo 3): Offset para Range 3 (+/- 20 V), fábrica ~1995-2015.
/// - Palavras 32..39 (Grupo 4): Divisor de escala para Range 0, nominal 1028.
/// - Palavras 40..47 (Grupo 5): Divisor de escala para Range 1, fábrica ~170-186.
/// - Palavras 48..55 (Grupo 6): Divisor de escala para Range 2, fábrica ~139-148.
/// - Palavras 56..63 (Grupo 7): Divisor de escala para Range 3, fábrica ~504-507 (nominal 513).
struct ZeroCalibrationTable {
    // Inicialização nominal padrão caso dispositivo não calibrado
    std::array<uint16_t, 64> words{
        // Grupo 0: GND (2048)
        2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048,
        // Grupo 1: +/- 400 mV (nominal 2048)
        2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048,
        // Grupo 2: +/- 2.5 V (nominal 2048)
        2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048,
        // Grupo 3: +/- 20 V (nominal 2048)
        2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048,
        // Grupo 4: Escala Range 0
        1028, 1028, 1028, 1028, 1028, 1028, 1028, 1028,
        // Grupo 5: Escala Range 1
        184, 184, 184, 184, 184, 184, 184, 184,
        // Grupo 6: Escala Range 2
        144, 144, 144, 144, 144, 144, 144, 144,
        // Grupo 7: Escala Range 3 (nominal 513)
        513, 513, 513, 513, 513, 513, 513, 513
    };

    [[nodiscard]] static constexpr uint8_t range_to_index(core::VoltageRange range) noexcept {
        switch (range) {
            case core::VoltageRange::Range_400mV: return 1;
            case core::VoltageRange::Range_2V5:   return 2;
            case core::VoltageRange::Range_20V:   return 3;
        }
        return 0;
    }

    [[nodiscard]] uint16_t zero_offset(uint8_t channel, core::VoltageRange range) const noexcept {
        if (channel >= 8) {
            return 2048;
        }
        const uint8_t r_idx = range_to_index(range);
        const uint16_t raw_zero = words[channel + r_idx * 8];
        // Salvaguarda: se zero estiver corrompido ou fora de limites físicos (1500..2600), usa 2048
        if (raw_zero < 1500 || raw_zero > 2600) {
            return 2048;
        }
        return raw_zero;
    }

    [[nodiscard]] bool is_valid_zero(uint8_t channel, core::VoltageRange range) const noexcept {
        if (channel >= 8) {
            return false;
        }
        const uint8_t r_idx = range_to_index(range);
        const uint16_t raw_zero = words[channel + r_idx * 8];
        return (raw_zero >= 1700 && raw_zero <= 2400);
    }

    [[nodiscard]] uint16_t scale_divisor(uint8_t channel, core::VoltageRange range) const noexcept {
        if (channel >= 8) {
            return 513;
        }
        const uint8_t r_idx = range_to_index(range);
        return words[32 + channel + r_idx * 8];
    }

    /// Fator de correção de ganho da escala conforme rotina 0x004378D0 em Scope.exe:
    /// - Range 0 (GND): 1028.0f / divisor
    /// - Range 2 (+/- 2.5V): 205.2f / divisor (1026 / 5)
    /// - Range 1 (+/- 400mV) ou Range 3 (+/- 20V): 513.0f / divisor
    [[nodiscard]] float gain_correction(uint8_t channel, core::VoltageRange range) const noexcept {
        if (channel >= 8) {
            return 1.0F;
        }
        const uint8_t r_idx = range_to_index(range);
        const uint16_t div = words[32 + channel + r_idx * 8];
        if (div == 0) {
            return 1.0F;
        }

        float num = 513.0F;
        if (r_idx == 0) {
            num = 1028.0F;
        } else if (r_idx == 2) {
            num = 205.2F;
        } else {
            num = 513.0F;
        }

        const float gain = num / static_cast<float>(div);
        // Salvaguarda para ganhos anômalos (deve estar tipicamente em 0.5 .. 2.0 para range 3)
        if (r_idx == 3 && (gain < 0.8F || gain > 1.25F)) {
            return 1.0F;
        }
        return gain;
    }
};

/// Tabela de Calibração de Amplitude / Ganho (184 bytes / 92 palavras de 16 bits)
/// Despejada via opcodes 0xF7 (64B / 32 palavras), 0xF8 (64B / 32 palavras), 0xFA (56B / 28 palavras).
/// Auditada em HTNTLVDll.dll:dsoGetAmpCalData (0x10003D60).
/// delta = words[channel + group * 8 + 32] - words[channel + group * 8]
/// Para group == 0: gain = 1028.0f / delta
/// Para group != 0: gain = 513.0f / delta
struct AmplitudeCalibrationTable {
    std::array<uint16_t, 92> words{};

    [[nodiscard]] float amplitude_gain(uint8_t channel, uint8_t group) const noexcept {
        if (channel >= 8 || group >= 4) {
            return 1.0F;
        }
        const size_t low_idx = channel + group * 8;
        const size_t high_idx = low_idx + 32;
        if (high_idx >= words.size()) {
            return 1.0F;
        }

        const int32_t high_val = static_cast<int32_t>(words[high_idx]);
        const int32_t low_val = static_cast<int32_t>(words[low_idx]);
        const int32_t delta = high_val - low_val;

        if (delta == 0) {
            return 1.0F;
        }

        const float num = (group == 0) ? 1028.0F : 513.0F;
        const float gain = num / static_cast<float>(delta);
        return (gain > 0.0F && std::isfinite(gain)) ? gain : 1.0F;
    }
};

/// Estrutura agregadora completa da Calibração de Fábrica decodificada
struct ParsedCalibration {
    ZeroCalibrationTable zero_table;
    AmplitudeCalibrationTable amp_table;

    /// Converte amostra bruta (0..4095) para Volts calibrados com precisão física:
    /// V = probe_attenuation * ((raw - cal_offset) * nominal_volts_per_lsb * cal_gain)
    [[nodiscard]] double calibrated_volts(
        core::RawSample raw,
        uint8_t channel,
        core::VoltageRange range,
        double probe_attenuation = 1.0
    ) const noexcept {
        if (channel >= 8) {
            return 0.0;
        }
        const uint16_t offset = zero_table.zero_offset(channel, range);
        const double v_lsb = core::volts_per_lsb(range);
        const double gain_corr = static_cast<double>(zero_table.gain_correction(channel, range));
        const double raw_diff = static_cast<double>(raw) - static_cast<double>(offset);
        return raw_diff * v_lsb * gain_corr * probe_attenuation;
    }
};

/// Decodificador da Tabela de Calibração de Zero (128 bytes)
[[nodiscard]] inline ZeroCalibrationTable decode_zero_calibration(std::span<const uint8_t, 128> bytes) noexcept {
    ZeroCalibrationTable table;
    for (size_t i = 0; i < 64; ++i) {
        table.words[i] = static_cast<uint16_t>(bytes[i * 2] | (static_cast<uint16_t>(bytes[i * 2 + 1]) << 8));
    }
    return table;
}

/// Decodificador da Tabela de Calibração de Amplitude (184 bytes)
[[nodiscard]] inline AmplitudeCalibrationTable decode_amplitude_calibration(std::span<const uint8_t, 184> bytes) noexcept {
    AmplitudeCalibrationTable table;
    for (size_t i = 0; i < 92; ++i) {
        table.words[i] = static_cast<uint16_t>(bytes[i * 2] | (static_cast<uint16_t>(bytes[i * 2 + 1]) << 8));
    }
    return table;
}

/// Decodificador consolidado de fábrica a partir dos buffers brutos lidos por UsbDevice
[[nodiscard]] inline ParsedCalibration parse_factory_calibration(
    std::span<const uint8_t, 128> offset_bytes,
    std::span<const uint8_t, 184> amplitude_bytes
) noexcept {
    return ParsedCalibration{
        .zero_table = decode_zero_calibration(offset_bytes),
        .amp_table = decode_amplitude_calibration(amplitude_bytes)
    };
}

/// Encoders para escrita de calibração na EEPROM (Comandos auditados em HTNTLVDll.dll)

// 0xB1, 0xB2, 0xB3, 0xB4 - Grava blocos de 32 bytes da calibração de zero
[[nodiscard]] constexpr std::array<uint8_t, 33> encode_write_zero_cal_chunk(
    uint8_t block_index,
    std::span<const uint8_t, 32> chunk_data
) noexcept {
    std::array<uint8_t, 33> pkt{};
    const uint8_t opcode = static_cast<uint8_t>(CommandOpcode::WriteCalDataBank1) + (block_index & 0x03);
    pkt[0] = opcode;
    for (size_t i = 0; i < 32; ++i) {
        pkt[1 + i] = chunk_data[i];
    }
    return pkt;
}

// 0xF1 - Grava bloco 1 de amplitude (63 bytes de dados, pacote de 64 bytes)
[[nodiscard]] constexpr std::array<uint8_t, 64> encode_write_amp_cal_chunk_1(
    std::span<const uint8_t, 63> chunk_data
) noexcept {
    std::array<uint8_t, 64> pkt{};
    pkt[0] = static_cast<uint8_t>(CommandOpcode::WriteAmpCalBank1);
    for (size_t i = 0; i < 63; ++i) {
        pkt[1 + i] = chunk_data[i];
    }
    return pkt;
}

// 0xF2 - Grava bloco 2 de amplitude (63 bytes de dados, pacote de 64 bytes)
[[nodiscard]] constexpr std::array<uint8_t, 64> encode_write_amp_cal_chunk_2(
    std::span<const uint8_t, 63> chunk_data
) noexcept {
    std::array<uint8_t, 64> pkt{};
    pkt[0] = static_cast<uint8_t>(CommandOpcode::WriteAmpCalBank2);
    for (size_t i = 0; i < 63; ++i) {
        pkt[1 + i] = chunk_data[i];
    }
    return pkt;
}

// 0xF9 - Grava bloco 3 de amplitude (58 bytes de dados, pacote de 59 bytes)
[[nodiscard]] constexpr std::array<uint8_t, 59> encode_write_amp_cal_chunk_3(
    std::span<const uint8_t, 58> chunk_data
) noexcept {
    std::array<uint8_t, 59> pkt{};
    pkt[0] = static_cast<uint8_t>(CommandOpcode::WriteAmpCalBank3);
    for (size_t i = 0; i < 58; ++i) {
        pkt[1 + i] = chunk_data[i];
    }
    return pkt;
}

} // namespace hantek::protocol
