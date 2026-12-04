#pragma once

#include <cstdint>
#include <cmath>
#include <array>
#include <span>
#include <vector>
#include <optional>
#include <expected>
#include "hantek/protocol/commands.hpp"
#include "hantek/core/types.hpp"
#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"


namespace hantek::protocol {

inline constexpr int CHANNEL_SETTINGS_COMMAND_BYTES = 1 + ANALOG_INPUT_CHANNELS;
inline constexpr int HORIZONTAL_TRIGGER_COMMAND_BYTES = 9;
inline constexpr int PEAK_RATE_PRE_TRIGGER_PERCENT = 50;
inline constexpr int ADC_SAMPLE_WORD_BYTES = 2;
inline constexpr int ADC_SAMPLE_WORD_MASK = 0x0FFF;

namespace detail {
inline constexpr int TRIGGERED_WINDOW_BYTES = 8000;
inline constexpr int DEFAULT_TRIGGER_POSITION_REFERENCE_WORDS = 4000;
inline constexpr int MAX_TRIGGER_DAC_CODE = 4095;
inline constexpr int TEMPERATURE_ADC_WORD_BYTES = 2;
} // namespace detail

// Arredonda canais ímpares para largura física par do hardware
[[nodiscard]] constexpr uint8_t round_physical_channels(uint8_t user_channels) noexcept {
    if (user_channels <= 1) {
        return 1;
    }
    if (user_channels % 2 != 0) {
        return user_channels + 1;
    }
    return user_channels;
}

[[nodiscard]] constexpr uint8_t triggered_scan_width(core::SampleRateCode rate, uint8_t channels) noexcept {
    using R = core::SampleRateCode;
    return rate == R::Rate_4kSa || rate == R::Rate_2kSa ? channels : round_physical_channels(channels);
}

// Complete scans at the end of a full 4000-word Triggered window that can hold
// words from the previous pass over the circular buffer, or ADC code 0. Measured
// on the device at A3=0x12 and 0x13: the last two complete scans with six or
// eight lanes, the last scan with four lanes, nothing with one or two lanes.
// 0x11, 0x14, 0x15 and 0x16 showed no stale words. With six lanes the four
// words of the partial scan also fall in that region; they stay out of the
// samples as trailing words. The vendor DLL passes these words through.
[[nodiscard]] constexpr size_t triggered_stale_final_scans(core::SampleRateCode rate, uint8_t width,
        size_t window_bytes) noexcept {
    using R = core::SampleRateCode;
    if (window_bytes != detail::TRIGGERED_WINDOW_BYTES ||
        (rate != R::Rate_400kSa && rate != R::Rate_200kSa)) {
        return 0;
    }
    return width >= 6 ? 2 : width == 4 ? 1 : 0;
}

[[nodiscard]] constexpr double triggered_aggregate_rate_hz(core::SampleRateCode rate) noexcept {
    // USB Triggered timebases measured against the CH1 calibration output.
    using R = core::SampleRateCode;
    switch (rate) {
        case R::Rate_80kSa: return 75'000.0;
        case R::Rate_40kSa: return 1e6 / 27;
        case R::Rate_20kSa: return 1e6 / 56;
        case R::Rate_8kSa:  return 1e6 / 126;
        default: return core::aggregate_sample_rate_hz(rate);
    }
}

[[nodiscard]] constexpr double triggered_channel_rate_hz(core::SampleRateCode rate, uint8_t active_channels) noexcept {
    if (active_channels == 0 || active_channels > ANALOG_INPUT_CHANNELS) {
        return 0.0;
    }
    return triggered_aggregate_rate_hz(rate) / triggered_scan_width(rate, active_channels);
}

// Nominal word rates from the independently characterized continuous-mode tables.
[[nodiscard]] constexpr double continuous_word_rate_hz(core::AcquisitionMode mode, core::SampleRateCode rate) noexcept {
    if (mode == core::AcquisitionMode::Scan) {
        return rate == core::SampleRateCode::Rate_Roll ? 800.0 : 0.0;
    }
    if (mode != core::AcquisitionMode::Roll) {
        return 0.0;
    }
    switch (rate) {
        case core::SampleRateCode::Rate_4kSa: return 4012.0;
        case core::SampleRateCode::Rate_2kSa: return 2006.0;
        case core::SampleRateCode::Rate_Roll: return 802.0;
        default: return 0.0;
    }
}

[[nodiscard]] constexpr bool supports_usb_rate(core::AcquisitionMode mode, core::SampleRateCode rate) noexcept {
    if (mode == core::AcquisitionMode::Triggered) {
        return std::find(core::selectable_sample_rates.begin(),
                         core::selectable_sample_rates.end() - 1,
                         rate) != core::selectable_sample_rates.end() - 1;
    }
    return continuous_word_rate_hz(mode, rate) > 0;
}

[[nodiscard]] constexpr size_t continuous_row_words(core::AcquisitionMode mode, size_t active_channels) noexcept {
    if (active_channels == 0 || active_channels > ANALOG_INPUT_CHANNELS) {
        return 0;
    }
    const size_t lanes = round_physical_channels(static_cast<uint8_t>(active_channels));
    return lanes + (mode == core::AcquisitionMode::Roll ? 1 : 0);
}

[[nodiscard]] constexpr double continuous_channel_rate_hz(core::AcquisitionMode mode, core::SampleRateCode rate,
                                                         size_t active_channels) noexcept {
    const auto width = continuous_row_words(mode, active_channels);
    return width ? continuous_word_rate_hz(mode, rate) / width : 0.0;
}

// 0xB0 - Handshake / Inicialização
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_init() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::Init)};
}

// 0xF3 - Watchdog Keepalive Ping
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_watchdog_ping() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::StartWatch)};
}

// 0xF4 - Encerramento de monitoramento
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_end_watch() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::EndWatch)};
}

// 0xF5 - Conecta canais ao GND para auto-zero
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_set_gnd() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::SetGND)};
}

// 0xF6 - Retorna canais para entrada externa
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_exit_gnd() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ExitGND)};
}

// 0xC0 - Habilita Trigger por Hardware
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_trigger_enable() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::TriggerEnable)};
}

// 0xC2 - Disparo Forçado por Software
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_force_trigger() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ForceTrigger)};
}

// 0xA0 - Quantidade de Canais Físicos
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_set_channel_count(uint8_t user_channels,
        core::SampleRateCode rate = core::SampleRateCode::Rate_200kSa,
        core::AcquisitionMode mode = core::AcquisitionMode::Triggered) noexcept {
    const uint8_t physical = mode == core::AcquisitionMode::Triggered
        ? triggered_scan_width(rate, user_channels) : round_physical_channels(user_channels);
    return {static_cast<uint8_t>(CommandOpcode::SetChannelCount), physical};
}

// 0xAA - Máscara de 8 canais abertos (0 ou 1)
[[nodiscard]] constexpr std::array<uint8_t, CHANNEL_SETTINGS_COMMAND_BYTES> encode_set_channel_open(const std::array<bool, ANALOG_INPUT_CHANNELS>& open_mask) noexcept {
    std::array<uint8_t, CHANNEL_SETTINGS_COMMAND_BYTES> pkt{};
    pkt[0] = static_cast<uint8_t>(CommandOpcode::SetChannelOpen);
    for (size_t i = 0; i < ANALOG_INPUT_CHANNELS; ++i) {
        pkt[1 + i] = open_mask[i] ? 1 : 0;
    }
    return pkt;
}

// 0xA2 - Faixas de Tensão (Ranges 1, 2 ou 3)
[[nodiscard]] constexpr std::array<uint8_t, CHANNEL_SETTINGS_COMMAND_BYTES> encode_set_channel_volt(const std::array<core::VoltageRange, ANALOG_INPUT_CHANNELS>& ranges) noexcept {
    std::array<uint8_t, CHANNEL_SETTINGS_COMMAND_BYTES> pkt{};
    pkt[0] = static_cast<uint8_t>(CommandOpcode::SetChannelVolt);
    for (size_t i = 0; i < ANALOG_INPUT_CHANNELS; ++i) {
        pkt[1 + i] = static_cast<uint8_t>(ranges[i]);
    }
    return pkt;
}

// 0xA3 - Divisor de Taxa de Amostragem
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_set_sample_rate(core::SampleRateCode code) noexcept {
    return {static_cast<uint8_t>(CommandOpcode::SetSampleRate), static_cast<uint8_t>(code)};
}

// 0xAC - Posição Horizontal de Trigger (3 inteiros em Big-Endian: 16-bit, 24-bit, 24-bit)
[[nodiscard]] constexpr std::array<uint8_t, HORIZONTAL_TRIGGER_COMMAND_BYTES> encode_set_h_trig_pos(uint16_t v1, uint32_t v2, uint32_t v3) noexcept {
    return {
        static_cast<uint8_t>(CommandOpcode::SetHTrigPos),
        static_cast<uint8_t>((v1 >> 8) & 0xFF),
        static_cast<uint8_t>(v1 & 0xFF),
        static_cast<uint8_t>((v2 >> 16) & 0xFF),
        static_cast<uint8_t>((v2 >> 8) & 0xFF),
        static_cast<uint8_t>(v2 & 0xFF),
        static_cast<uint8_t>((v3 >> 16) & 0xFF),
        static_cast<uint8_t>((v3 >> 8) & 0xFF),
        static_cast<uint8_t>(v3 & 0xFF)
    };
}

[[nodiscard]] constexpr unsigned triggered_position_reference_words(core::SampleRateCode rate) noexcept {
    using R = core::SampleRateCode;
    switch (rate) {
        case R::Rate_80kSa: return 3750;
        case R::Rate_40kSa: return 3703;
        case R::Rate_20kSa: return 3571;
        default: return detail::DEFAULT_TRIGGER_POSITION_REFERENCE_WORDS;
    }
}

// Horizontal window parameters used by dsoSetHTrigPos on the supported timebases.
[[nodiscard]] constexpr std::array<uint8_t, HORIZONTAL_TRIGGER_COMMAND_BYTES> triggered_position(core::SampleRateCode rate,
        uint8_t channels, uint8_t percent) noexcept {
    const unsigned depth = triggered_position_reference_words(rate);
    double tick = 0;
    using R = core::SampleRateCode;
    switch (rate) {
        case R::Rate_2_4MSa: tick = 1.0 / 2.4; percent = PEAK_RATE_PRE_TRIGGER_PERCENT; break;
        case R::Rate_800kSa: tick = 1.25; break;
        case R::Rate_400kSa: tick = 2.5; break;
        case R::Rate_200kSa: tick = 5; break;
        case R::Rate_80kSa: tick = 1e6 / 75000; break;
        case R::Rate_40kSa: tick = 1e6 / 37037; break;
        case R::Rate_20kSa: tick = 1e6 / 17875; break;
        case R::Rate_8kSa: tick = 1e6 / 7937; break;
        default: break; // Both timing fields are 1 for 0x18 and higher.
    }
    constexpr int FULL_WINDOW_PERCENT = 100;
    const unsigned lanes = triggered_scan_width(rate, channels);
    unsigned offset = lanes ? 2 * ((depth / lanes) * percent / FULL_WINDOW_PERCENT) : 0;
    // A full first bank stalls these timed bases. The smallest working
    // adjustment is two points per lane. Give the remaining words time to fill.
    constexpr int PRE_TRIGGER_BACKOFF_BYTES = 4;
    if (percent == FULL_WINDOW_PERCENT && tick > 0 &&
        depth == detail::DEFAULT_TRIGGER_POSITION_REFERENCE_WORDS && lanes) {
        if (offset * lanes == 2U * depth) {
            offset -= PRE_TRIGGER_BACKOFF_BYTES;
        }
        const unsigned pre_words = offset / 2 * lanes;
        return encode_set_h_trig_pos(
            offset, 1U + static_cast<uint32_t>(pre_words * tick),
            1U + static_cast<uint32_t>((depth - pre_words) * tick));
    }
    const auto duration = [=](unsigned share) {
        return 1U + static_cast<uint32_t>((depth * share / static_cast<double>(FULL_WINDOW_PERCENT)) * tick);
    };
    return encode_set_h_trig_pos(offset, duration(percent), duration(FULL_WINDOW_PERCENT - percent));
}

// 0xAB - Nível de trigger (DAC 12 bits)
[[nodiscard]] inline std::optional<uint16_t> trigger_level_code(const core::ChannelConfig& channel, float volts) {
    const double gain = core::volts_per_lsb(channel.range) * channel.probe_attenuation;
    if (!(gain > 0) || !std::isfinite(gain)) {
        return std::nullopt;
    }
    constexpr double NOMINAL_TRIGGER_DAC_ZERO_CODE = 2048.0;
    const double level = NOMINAL_TRIGGER_DAC_ZERO_CODE + (double(volts) - channel.offset_volts) / gain;
    if (!(level >= 0 && level <= detail::MAX_TRIGGER_DAC_CODE)) {
        return std::nullopt;
    }
    return static_cast<uint16_t>(std::lround(level));
}

[[nodiscard]] inline std::optional<uint16_t> trigger_level_code(const core::ChannelTransform& transform, float physical_level,
                                                                 core::TriggerSlope slope = core::TriggerSlope::Rising) {
    const float y_uninv = transform.inverted ? -physical_level : physical_level;
    if (transform.voltage_curve.complete()) {
        const auto& curve = transform.voltage_curve;
        const float volts = (y_uninv - transform.cal_offset) / transform.probe_attenuation;
        const auto first = curve.points.front();
        const auto last = curve.points[curve.size - 1];
        if (!(volts >= first.volts && volts <= last.volts)) {
            return std::nullopt;
        }
        const bool rising = (slope == core::TriggerSlope::Rising) != transform.inverted;
        const int minimum = std::max(0, static_cast<int>(std::ceil(transform.cal_zero + first.counts)));
        const int maximum = std::min(static_cast<int>(core::MAX_RAW_ADC_CODE),
                                     static_cast<int>(std::floor(transform.cal_zero + last.counts)));
        int lo = minimum;
        int hi = maximum + 1;
        while (lo < hi) {
            const int mid = lo + (hi - lo) / 2;
            const auto value = curve.evaluate(static_cast<float>(mid) - transform.cal_zero);
            if (rising ? value < volts : value <= volts) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        const int code = rising ? lo : lo - 1;
        return code >= minimum && code <= maximum ? std::optional(static_cast<uint16_t>(code)) : std::nullopt;
    }
    const float denom = (transform.v_per_lsb * transform.cal_gain) * transform.probe_attenuation;
    if (!(denom > 0.0F) || !std::isfinite(denom)) {
        return std::nullopt;
    }
    const float raw = transform.cal_zero + ((y_uninv - transform.cal_offset) / denom);
    if (!(raw >= 0.0F && raw <= static_cast<float>(detail::MAX_TRIGGER_DAC_CODE))) {
        return std::nullopt;
    }
    return static_cast<uint16_t>(std::lround(raw));
}

[[nodiscard]] constexpr core::TriggerSlope effective_trigger_slope(const core::ChannelTransform& transform, core::TriggerSlope slope) noexcept {
    if (transform.inverted) {
        return (slope == core::TriggerSlope::Rising) ? core::TriggerSlope::Falling : core::TriggerSlope::Rising;
    }
    return slope;
}

[[nodiscard]] constexpr std::array<uint8_t, 3> encode_set_trigger_level(uint16_t level) noexcept {
    return {
        static_cast<uint8_t>(CommandOpcode::SetTrigLevel),
        static_cast<uint8_t>((level >> 8) & 0xFF),
        static_cast<uint8_t>(level & 0xFF)
    };
}

// 0xC1 - Informação do trigger (source 0..7, slope 0=rising, 1=falling)
[[nodiscard]] constexpr std::array<uint8_t, 3> encode_set_trigger_info(uint8_t source, uint8_t slope) noexcept {
    return {
        static_cast<uint8_t>(CommandOpcode::SetTriggerInfo),
        source,
        slope
    };
}

// 0xE4 0x01 - Inicia leitura do sensor de temperatura interno
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_start_temperature() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::StartTemperature), 0x01};
}

inline constexpr int TEMPERATURE_ADC_READINGS = 5;
inline constexpr int TEMPERATURE_REPLY_BYTES = detail::TEMPERATURE_ADC_WORD_BYTES * TEMPERATURE_ADC_READINGS;

// 0xE6 0x01 - Requisita leitura do sensor de temperatura (retorna 10 bytes = 5 palavras de 16 bits)
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_read_temperature() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ReadTemperature), 0x01};
}

// Decodificação de temperatura interna (°C) conforme fórmula original de dsoGetNowT
// V_sense = (avg_adc * 3.3) / 4095.0 (ADC interno 12-bit do microcontrolador ARM @ 3.3V)
// T(°C) = (1.42 - V_sense) / 0.00435 + 15.0
[[nodiscard]] inline std::expected<double, core::DeviceError> decode_temperature_response(std::span<const uint8_t> resp) noexcept {
    if (resp.size() < TEMPERATURE_REPLY_BYTES) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }
    uint32_t sum = 0;
    for (size_t i = 0; i < TEMPERATURE_ADC_READINGS; ++i) {
        const auto offset = i * detail::TEMPERATURE_ADC_WORD_BYTES;
        uint16_t word = static_cast<uint16_t>(resp[offset] | (static_cast<uint16_t>(resp[offset + 1]) << 8));
        sum += word;
    }
    constexpr double TEMPERATURE_ADC_REFERENCE_V = 3.3;
    constexpr double TEMPERATURE_ADC_FULL_SCALE_CODE = 4095.0;
    double v_sense = (static_cast<double>(sum / TEMPERATURE_ADC_READINGS) * TEMPERATURE_ADC_REFERENCE_V) /
                     TEMPERATURE_ADC_FULL_SCALE_CODE;
    double temp_c = (1.42 - v_sense) / 0.00435 + 15.0;
    return temp_c;
}

// 0xE5 - Consulta de temperatura de calibração de fábrica
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_get_cal_temperature() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::GetCalTemperature)};
}

[[nodiscard]] inline uint16_t decode_cal_temperature_response(std::span<const uint8_t> resp) noexcept {
    if (resp.size() < 2) {
        return 0;
    }
    return static_cast<uint16_t>(resp[0] | (static_cast<uint16_t>(resp[1]) << 8));
}

// 0xE9 - Consulta de versão de firmware ARM
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_get_arm_version() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::GetArmVersion)};
}

struct ArmVersion {
    uint8_t major{0};
    uint8_t minor{0};
};

inline constexpr int ARM_VERSION_REPLY_BYTES = 2;

[[nodiscard]] inline std::expected<ArmVersion, core::DeviceError> decode_arm_version_response(std::span<const uint8_t> resp) noexcept {
    if (resp.size() != ARM_VERSION_REPLY_BYTES) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }
    return ArmVersion{.major = resp[0], .minor = resp[1]};
}

// 0xA4 - Disparo de Captura (0x01: normal, 0x02: roll)
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_start_capture(core::AcquisitionMode mode) noexcept {
    uint8_t mode_val = (mode == core::AcquisitionMode::Roll) ? 0x02 : 0x01;
    return {static_cast<uint8_t>(CommandOpcode::StartCapture), mode_val};
}

// 0xA5 - Polling de Conclusão da Captura
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_poll_capture() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::PollCapture), 0x5A};
}

inline constexpr int CAPTURE_POLL_REPLY_BYTES = 2;

// Decodificação de resposta do Polling (2 bytes recebidos via EP 0x81)
[[nodiscard]] inline bool decode_poll_capture_response(std::span<const uint8_t> resp) noexcept {
    // Scope.exe's normal-bank path requires state 2.
    constexpr int CAPTURE_READY_STATE = 2;
    return resp.size() == CAPTURE_POLL_REPLY_BYTES &&
           resp[0] == static_cast<uint8_t>(CommandOpcode::PollCapture) && resp[1] == CAPTURE_READY_STATE;
}

// 0xC6 - Consulta do Tamanho do Banco (bank_id: 0x02 ou 0x03)
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_query_bank_length(uint8_t bank_id) noexcept {
    return {static_cast<uint8_t>(CommandOpcode::QueryBankLength), bank_id};
}

// Decodificação do tamanho do banco (2 bytes em Big-Endian comprovado em captura física PCAP e Ghidra CONCAT11)
[[nodiscard]] inline uint16_t decode_bank_length_response(std::span<const uint8_t> resp) noexcept {
    if (resp.size() < 2) {
        return 0;
    }
    return static_cast<uint16_t>((static_cast<uint16_t>(resp[0]) << 8) | resp[1]);
}

// 0xA6 - Leitura de Pacote de 64 Bytes do Banco
[[nodiscard]] constexpr std::array<uint8_t, 2> encode_read_bank_chunk(uint8_t bank_id) noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ReadBankChunk), bank_id};
}

// 0xC7 - Consulta de bytes disponíveis no buffer do modo Roll (199 dec)
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_query_roll_count() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ReadRollChunk)};
}

// C7 and C9 use the same big-endian byte count as C6.
[[nodiscard]] inline uint16_t decode_roll_count_response(std::span<const uint8_t> resp) noexcept {
    return decode_bank_length_response(resp);
}

// 0xC8 - Drena pacote de 64 bytes de amostras do modo Roll (200 dec)
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_drain_roll_chunk() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ReadRollAux)};
}

// 0xC9 - Consulta de bytes disponíveis no buffer do modo Scan
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_query_scan_count() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ReadScanChunk)};
}

// C9 byte count, big-endian.
[[nodiscard]] inline uint16_t decode_scan_count_response(std::span<const uint8_t> resp) noexcept {
    return decode_bank_length_response(resp);
}

// 0xCA - Drena pacote de 64 bytes de amostras do modo Scan
[[nodiscard]] constexpr std::array<uint8_t, 1> encode_drain_scan_chunk() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::ReadScanAux)};
}

// Desentrelaçamento de dados no modo Triggered (bancos 0x02 e 0x03)
// Transforma fluxo de palavras de 16 bits little-endian (12-bit ADC) nos 8 canais
inline void deinterleave_triggered_samples(
    std::span<const uint8_t> raw_bytes,
    std::span<const uint8_t> active_channel_indices,
    std::array<std::vector<core::RawSample>, ANALOG_INPUT_CHANNELS>& out_channels,
    std::optional<core::SampleRateCode> rate = std::nullopt
) {
    if (raw_bytes.size() < ADC_SAMPLE_WORD_BYTES || active_channel_indices.empty()) {
        return;
    }

    const size_t word_count = raw_bytes.size() / ADC_SAMPLE_WORD_BYTES;
    const uint8_t user_ch_count = static_cast<uint8_t>(active_channel_indices.size());
    const uint8_t physical_width = rate ? triggered_scan_width(*rate, user_ch_count) : round_physical_channels(user_ch_count);

    // dsoHTMiniReadNormalData restores chronological order for a single lane below 0x18.
    // Without timebase information the caller receives the original wire order.
    if (user_ch_count == 1 && rate && *rate < core::SampleRateCode::Rate_4kSa) {
        const auto channel = active_channel_indices.front();
        if (channel >= out_channels.size()) {
            return;
        }
        auto& samples = out_channels[channel];
        const size_t paired_words = word_count & ~size_t{1};
        for (size_t i = 0; i < word_count; ++i) {
            const size_t offset = ADC_SAMPLE_WORD_BYTES * (i < paired_words ? (i ^ 1U) : i);
            samples.push_back((raw_bytes[offset] | (raw_bytes[offset + 1] << 8)) & ADC_SAMPLE_WORD_MASK);
        }
        return;
    }

    size_t lane_slot = 0;
    for (size_t i = 0; i < word_count; ++i) {
        const size_t offset = i * ADC_SAMPLE_WORD_BYTES;
        uint16_t word = static_cast<uint16_t>(raw_bytes[offset] | (static_cast<uint16_t>(raw_bytes[offset + 1]) << 8));
        core::RawSample adc_12bit = word & ADC_SAMPLE_WORD_MASK;

        if (lane_slot < user_ch_count) {
            uint8_t ch = active_channel_indices[lane_slot];
            if (ch < ANALOG_INPUT_CHANNELS) {
                out_channels[ch].push_back(adc_12bit);
            }
        }
        // Se lane_slot >= user_ch_count, é canaleta dummy descartada

        lane_slot = (lane_slot + 1) % physical_width;
    }
}

// Enabled channels occupy the first positions in each continuous row.
inline void deinterleave_continuous_samples(core::AcquisitionMode mode,
    std::span<const uint8_t> raw_bytes,
    std::span<const uint8_t> active_channel_indices,
    std::array<std::vector<core::RawSample>, ANALOG_INPUT_CHANNELS>& out_channels
) {
    if (raw_bytes.size() < ADC_SAMPLE_WORD_BYTES || active_channel_indices.empty()) {
        return;
    }

    const size_t word_count = raw_bytes.size() / ADC_SAMPLE_WORD_BYTES;
    const size_t user_ch_count = active_channel_indices.size();
    const size_t row_width = continuous_row_words(mode, user_ch_count);
    if (!row_width) {
        return;
    }

    const size_t complete_rows = word_count / row_width;
    const size_t tail_words = word_count % row_width;
    for (size_t col = 0; col < user_ch_count; ++col) {
        const uint8_t channel = active_channel_indices[col];
        if (channel < out_channels.size() && out_channels[channel].empty()) {
            out_channels[channel].reserve(complete_rows + (col < tail_words));
        }
    }

    for (size_t row = 0; row < word_count; row += row_width) {
        const size_t available_channels = std::min(user_ch_count, word_count - row);
        for (size_t col = 0; col < available_channels; ++col) {
            const uint8_t channel = active_channel_indices[col];
            if (channel >= out_channels.size()) {
                continue;
            }
            const size_t offset = ADC_SAMPLE_WORD_BYTES * (row + col);
            const auto word = raw_bytes[offset] | (uint16_t(raw_bytes[offset + 1]) << 8);
            out_channels[channel].push_back(static_cast<core::RawSample>(word & ADC_SAMPLE_WORD_MASK));
        }
    }
}

inline void deinterleave_roll_samples(std::span<const uint8_t> raw_bytes,
        const std::vector<uint8_t>& active_channels,
        std::array<std::vector<core::RawSample>, ANALOG_INPUT_CHANNELS>& out_channels) {
    deinterleave_continuous_samples(core::AcquisitionMode::Roll, raw_bytes, active_channels, out_channels);
}

} // namespace hantek::protocol
