#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <array>

namespace hantek::core {

// Escalas analógicas suportadas pelo circuito frontal do Hantek 1008C (Comando 0xA2)
enum class VoltageRange : uint8_t {
    Range_400mV = 1, // ~ +/- 400 mV (0.0002 V / LSB)
    Range_2V5   = 2, // ~ +/- 2.5 V  (0.00125 V / LSB)
    Range_20V   = 3  // ~ +/- 20.0 V (0.01000 V / LSB)
};

[[nodiscard]] constexpr double volts_per_lsb(VoltageRange range) noexcept {
    constexpr double RANGE_20V_VOLTS_PER_LSB = 0.01000;
    switch (range) {
        case VoltageRange::Range_400mV: return 0.0002;
        case VoltageRange::Range_2V5:   return 0.00125;
        case VoltageRange::Range_20V:   return RANGE_20V_VOLTS_PER_LSB;
    }
    return RANGE_20V_VOLTS_PER_LSB;
}

[[nodiscard]] constexpr double range_span_volts(VoltageRange range) noexcept {
    constexpr double RANGE_20V_SPAN_V = 40.95;
    switch (range) {
        case VoltageRange::Range_400mV: return 0.819;
        case VoltageRange::Range_2V5:   return 5.118; // Nominal span. The ADC conversion would yield 5.11875 V.
        case VoltageRange::Range_20V:   return RANGE_20V_SPAN_V;
    }
    return RANGE_20V_SPAN_V;
}

[[nodiscard]] constexpr std::string_view to_string(VoltageRange range) noexcept {
    switch (range) {
        case VoltageRange::Range_400mV: return "+/- 400mV";
        case VoltageRange::Range_2V5:   return "+/- 2.5V";
        case VoltageRange::Range_20V:   return "+/- 20V";
    }
    return "Unknown Range";
}

// Divisores de taxa de amostragem no hardware (Comando 0xA3)
enum class SampleRateCode : uint8_t {
    Rate_2_4MSa = 0x0F, // 2.4 MSa/s agregado
    Rate_800kSa = 0x11, // 800 kSa/s agregado
    Rate_400kSa = 0x12, // 400 kSa/s agregado
    Rate_200kSa = 0x13, // 200 kSa/s agregado
    Rate_80kSa  = 0x14, // 80 kSa/s agregado
    Rate_40kSa  = 0x15, // 40 kSa/s agregado
    Rate_20kSa  = 0x16, // 20 kSa/s agregado
    Rate_8kSa   = 0x17, // 8 kSa/s agregado
    Rate_4kSa   = 0x18, // 4 kSa/s agregado
    Rate_2kSa   = 0x19, // 2 kSa/s agregado
    Rate_Roll   = 0x1A  // Modo contínuo (Roll / Scan)
};

inline constexpr std::array selectable_sample_rates{
    SampleRateCode::Rate_2_4MSa, SampleRateCode::Rate_800kSa, SampleRateCode::Rate_400kSa,
    SampleRateCode::Rate_200kSa, SampleRateCode::Rate_80kSa, SampleRateCode::Rate_40kSa,
    SampleRateCode::Rate_20kSa, SampleRateCode::Rate_8kSa, SampleRateCode::Rate_4kSa,
    SampleRateCode::Rate_2kSa, SampleRateCode::Rate_Roll
};

[[nodiscard]] constexpr double aggregate_sample_rate_hz(SampleRateCode code) noexcept {
    constexpr double UNKNOWN_CODE_FALLBACK_RATE_HZ = 100'000.0;
    switch (code) {
        case SampleRateCode::Rate_2_4MSa: return 2'400'000.0;
        case SampleRateCode::Rate_800kSa: return   800'000.0;
        case SampleRateCode::Rate_400kSa: return   400'000.0;
        case SampleRateCode::Rate_200kSa: return   200'000.0;
        case SampleRateCode::Rate_80kSa:  return    80'000.0;
        case SampleRateCode::Rate_40kSa:  return    40'000.0;
        case SampleRateCode::Rate_20kSa:  return    20'000.0;
        case SampleRateCode::Rate_8kSa:   return     8'000.0;
        case SampleRateCode::Rate_4kSa:   return     4'000.0;
        case SampleRateCode::Rate_2kSa:   return     2'000.0;
        case SampleRateCode::Rate_Roll:   return     1'000.0;
    }
    return UNKNOWN_CODE_FALLBACK_RATE_HZ;
}

// Modos de aquisição do osciloscópio
enum class AcquisitionMode : uint8_t {
    Triggered = 0x01, // Aquisição em bloco (buffer de 4000 amostras por canal)
    Roll      = 0x02, // Amostragem contínua tipo registrador / rolo de papel
    Scan      = 0x03  // Amostragem contínua com varredura periódica
};

[[nodiscard]] constexpr std::string_view to_string(AcquisitionMode mode) noexcept {
    switch (mode) {
        case AcquisitionMode::Triggered: return "Triggered";
        case AcquisitionMode::Roll:      return "Roll";
        case AcquisitionMode::Scan:      return "Scan";
    }
    return "Unknown Mode";
}

// Configuração de Trigger
enum class TriggerSlope : uint8_t {
    Rising = 0,
    Falling = 1
};

struct TriggerConfig {
    static constexpr int DEFAULT_PRE_TRIGGER_PERCENT = 50;
    static constexpr int MAX_PRE_TRIGGER_PERCENT = 100;

    uint8_t channel{0}; // 0 a 7
    TriggerSlope slope{TriggerSlope::Rising};
    float level_volts{0.0F};
    uint8_t pre_trigger_percent{DEFAULT_PRE_TRIGGER_PERCENT}; // Posição horizontal do trigger (0 a 100%)
    bool auto_trigger{true};         // Se verdadeiro, dispara por timeout
};

// Configuração de um canal individual
struct ChannelConfig {
    bool enabled{false};
    VoltageRange range{VoltageRange::Range_20V};
    float probe_attenuation{
        1.0F}; // 1.0 (1:1), 10.0 (10:1), 20.0 (atenuador 20:1 automotivo)
    float offset_volts{0.0F};
    std::string name{};
};

// Informações de identificação do hardware
struct DeviceInfo {
    static constexpr uint16_t HANTEK_1008C_VENDOR_ID = 0x0783;
    static constexpr uint16_t HANTEK_1008C_PRODUCT_ID = 0x5725;

    uint16_t vid{HANTEK_1008C_VENDOR_ID};
    uint16_t pid{HANTEK_1008C_PRODUCT_ID};
    std::string manufacturer{"Hantek"};
    std::string product{"1008C"};
    std::string serial_number{};
    std::string firmware_version{};
};

// Origem do lote de dados (G09: contrato unificado de dados)
enum class SignalSource : uint8_t {
    UsbHardware     = 0, // Amostragem física do dispositivo USB Hantek 1008C
    Simulated       = 1, // Gerador virtual sintetizado / mock em software
    RecordingReplay = 2, // Replay de gravação (LSREC v1/v2, AMR, CSV)
    ReferenceTrace  = 3, // Traço de referência estático (RFC, AMR de referência)
    MathChannel     = 4  // Canal calculado matematicamente (A+B, A-B, FFT, etc.)
};

[[nodiscard]] constexpr std::string_view to_string(SignalSource source) noexcept {
    switch (source) {
        case SignalSource::UsbHardware:     return "UsbHardware";
        case SignalSource::Simulated:       return "Simulated";
        case SignalSource::RecordingReplay: return "RecordingReplay";
        case SignalSource::ReferenceTrace:  return "ReferenceTrace";
        case SignalSource::MathChannel:     return "MathChannel";
    }
    return "UnknownSource";
}

// Referência temporal da janela de amostras. O carimbo de bloco persistido
// separadamente pode ter origem no host, inclusive em uma janela HardwareClock.
enum class TimeQuality : uint8_t {
    HardwareClock          = 0, // Relógio mestre de hardware determinístico
    HostMonotonic          = 1, // Relógio steady_clock monotônico do host (sujeito a jitter de SO/USB)
    InterpolatedOrInferred = 2, // Taxa de amostragem estimada ou inferida
    Unknown                = 3  // Taxa de amostragem desconhecida; invalida medidas temporais exatas
};

[[nodiscard]] constexpr std::string_view to_string(TimeQuality quality) noexcept {
    switch (quality) {
        case TimeQuality::HardwareClock:          return "HardwareClock";
        case TimeQuality::HostMonotonic:          return "HostMonotonic";
        case TimeQuality::InterpolatedOrInferred: return "InterpolatedOrInferred";
        case TimeQuality::Unknown:                return "Unknown";
    }
    return "UnknownTimeQuality";
}

// Unidade física do sinal interpretado
enum class PhysicalUnit : uint8_t {
    Volts        = 0, // Tensão (V)
    Millivolts   = 1, // Tensão (mV)
    Amperes      = 2, // Corrente (A)
    Milliamperes = 3, // Corrente (mA)
    Celsius      = 4, // Temperatura (°C)
    Hertz        = 5, // Frequência (Hz)
    Seconds      = 6, // Tempo (s)
    RawCounts    = 7, // Código bruto do conversor A/D (0..4095)
    Unitless     = 8, // Adimensional ou razão
    Kilovolts    = 9, // Alta tensão / ignição secundária (kV)
    Bar          = 10, // Pressão (bar)
    Psi          = 11, // Pressão (psi)
    KPa          = 12, // Pressão (kPa)
    Watts        = 13, // Potência (W = V * A)
    Ohms         = 14, // Resistência (Ω = V / A)
    VoltsSquared = 15  // V² (V * V)
};

[[nodiscard]] constexpr std::string_view to_string(PhysicalUnit unit) noexcept {
    switch (unit) {
        case PhysicalUnit::Volts:        return "V";
        case PhysicalUnit::Millivolts:   return "mV";
        case PhysicalUnit::Amperes:      return "A";
        case PhysicalUnit::Milliamperes: return "mA";
        case PhysicalUnit::Celsius:      return "°C";
        case PhysicalUnit::Hertz:        return "Hz";
        case PhysicalUnit::Seconds:      return "s";
        case PhysicalUnit::RawCounts:    return "counts";
        case PhysicalUnit::Unitless:     return "";
        case PhysicalUnit::Kilovolts:    return "kV";
        case PhysicalUnit::Bar:          return "bar";
        case PhysicalUnit::Psi:          return "psi";
        case PhysicalUnit::KPa:          return "kPa";
        case PhysicalUnit::Watts:        return "W";
        case PhysicalUnit::Ohms:         return "Ω";
        case PhysicalUnit::VoltsSquared: return "V²";
    }
    return "";
}

} // namespace hantek::core
