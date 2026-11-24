#pragma once
#include "hantek/core/types.hpp"

#include <cstdint>
#include <vector>
#include <array>
#include <span>
#include <cmath>
#include <numeric>
#include <optional>
#include <algorithm>

namespace hantek::core {

using RawSample = uint16_t;      // Amostra crua do ADC de 12 bits (0..4095)
using VoltageSample = float;     // Amostra convertida em Volts

inline void convert_adc_to_volts(std::span<const RawSample> counts, const ChannelConfig& config,
                                 std::vector<VoltageSample>& volts) {
    const auto gain = static_cast<float>(volts_per_lsb(config.range)) * config.probe_attenuation;
    volts.clear();
    volts.reserve(counts.size());
    for (auto count : counts)
        volts.push_back((static_cast<float>(count) - 2048.0f) * gain + config.offset_volts);
}

// Representação de transformação rastreável (G09): separa ganho/offset de calibração,
// fator de ponta/transdutor e parâmetros de exibição na interface visual.
struct ChannelTransform {
    PhysicalUnit unit{PhysicalUnit::Volts};
    float probe_attenuation{1.0f};  // Ponta de prova (1X, 10X, 20X) ou transdutor (ex. 100 A/V para CC-65)
    float cal_gain{1.0f};           // Ganho da calibração EEPROM
    float cal_zero{2048.0f};        // Ponto zero ADC da calibração EEPROM
    float v_per_lsb{0.010f};        // Resolução nominal do estágio ADC (V/LSB)
    float cal_offset{0.0f};         // Offset de calibração em Volts ou tara física
    bool inverted{false};           // Inversão lógica de sinal (G13)

    // Parâmetros estritamente VISUAIS de exibição na interface (NUNCA alteram o valor físico dos dados):
    float display_offset_div{0.0f}; // Posição vertical da grade em divisões
    float display_v_per_div{1.0f};  // Escala visual da grade (V/div)
    float display_time_offset_s{0.0f}; // Posição horizontal / pan

    // Conversão física pura (ADC raw -> grandeza física):
    [[nodiscard]] constexpr float raw_to_physical(RawSample raw) const noexcept {
        const float val = (static_cast<float>(raw) - cal_zero) * (v_per_lsb * cal_gain) * probe_attenuation + cal_offset;
        return inverted ? -val : val;
    }

    // Conversão inversa (física -> ADC raw esperado):
    [[nodiscard]] constexpr RawSample physical_to_raw(float physical_value) const noexcept {
        const float val = inverted ? -physical_value : physical_value;
        const float denom = (v_per_lsb * cal_gain) * probe_attenuation;
        if (denom == 0.0f) return static_cast<RawSample>(cal_zero);
        const float raw = cal_zero + ((val - cal_offset) / denom);
        return static_cast<RawSample>(std::clamp(raw, 0.0f, 4095.0f));
    }
};

inline void convert_adc_to_physical(std::span<const RawSample> counts, const ChannelTransform& transform,
                                    std::vector<VoltageSample>& physical) {
    physical.clear();
    physical.reserve(counts.size());
    for (auto count : counts)
        physical.push_back(transform.raw_to_physical(count));
}

struct ChannelStatistics {
    float min_volts{0.0f};
    float max_volts{0.0f};
    float vpp_volts{0.0f};
    float mean_volts{0.0f};
    float rms_volts{0.0f};
    float estimated_freq_hz{0.0f};
    bool valid{false};
    bool freq_valid{false}; // Indica se a estimativa de frequência é válida (exige taxa conhecida)
};

struct SampleBatch {
    // Identidade e proveniência (G09)
    uint64_t sequence_id{0};
    std::string session_id{""};
    SignalSource source{SignalSource::UsbHardware};
    uint32_t configuration_segment_id{0}; // Segmento de configuração homogênea

    // Temporização e qualidade
    double timestamp_seconds{0.0};
    double sample_rate_hz{0.0};
    TimeQuality time_quality{TimeQuality::HardwareClock};
    uint64_t utc_anchor_ns{0};                     // Âncora UTC absoluta (nanossegundos desde Unix epoch)
    std::optional<uint64_t> host_timestamp_ns{};   // Relógio monotônico do host (steady_clock) ao enfileirar/gravar
    std::optional<uint64_t> host_arrival_ns{};     // Instante de chegada no host via USB (com jitter de driver)

    // Trigger e alinhamento temporal entre canais
    std::optional<size_t> trigger_sample_index{};  // Posição de disparo do trigger dentro do lote
    std::array<double, 8> channel_skew_ns{};       // Desvio temporal intercanal conhecido devido ao ADC multiplexado

    // Descontinuidades e lacunas temporais (gaps)
    bool has_discontinuity{false};                 // Indica perda de pacotes, estouro de buffer ou salto de tempo
    uint64_t gap_duration_ns{0};                   // Duração estimada do intervalo ausente em nanossegundos

    // Canais de dados
    std::array<std::vector<VoltageSample>, 8> channels;
    std::array<std::vector<RawSample>, 8> raw_channels;
    std::array<ChannelTransform, 8> transforms;

    // Final partial multiplexed scan of a finite hardware sweep, in wire lane order.
    std::vector<RawSample> trailing_adc_words;
    uint8_t physical_scan_width{0};

    [[nodiscard]] bool is_sample_rate_valid() const noexcept {
        return std::isfinite(sample_rate_hz) && sample_rate_hz > 0.0 && time_quality != TimeQuality::Unknown;
    }

    // The two representations describe the same channel samples. A partial
    // physical scan remains separate until its channel mapping is known.
    [[nodiscard]] size_t sample_count(size_t ch) const noexcept {
        if (ch >= channels.size()) return 0;
        return std::max(channels[ch].size(), raw_channels[ch].size());
    }

    [[nodiscard]] bool is_channel_active(size_t ch) const noexcept {
        return sample_count(ch) != 0;
    }

    [[nodiscard]] bool empty() const noexcept {
        for (size_t ch = 0; ch < channels.size(); ++ch) {
            if (is_channel_active(ch)) return false;
        }
        return true;
    }

    [[nodiscard]] bool has_voltage_samples(size_t ch) const noexcept {
        return ch < channels.size() && !channels[ch].empty();
    }

    [[nodiscard]] size_t max_voltage_sample_count() const noexcept {
        size_t count = 0;
        for (const auto& samples : channels) count = std::max(count, samples.size());
        return count;
    }

    // Converte amostras cruas para grandezas físicas com o ChannelTransform correspondente
    void apply_physical_conversion(size_t ch) {
        if (ch >= channels.size() || raw_channels[ch].empty()) return;
        const auto& raw = raw_channels[ch];
        auto& phys = channels[ch];
        phys.resize(raw.size());
        const auto& tf = transforms[ch];
        for (size_t i = 0; i < raw.size(); ++i) {
            phys[i] = tf.raw_to_physical(raw[i]);
        }
    }

    void apply_all_physical_conversions() {
        for (size_t ch = 0; ch < 8; ++ch) {
            if (!raw_channels[ch].empty() && channels[ch].empty()) {
                apply_physical_conversion(ch);
            }
        }
    }

    [[nodiscard]] ChannelStatistics calculate_statistics(size_t ch) const noexcept {
        ChannelStatistics stats{};
        if (!has_voltage_samples(ch)) {
            return stats;
        }

        const auto& s = channels[ch];
        const size_t n = s.size();

        float min_v = s[0];
        float max_v = s[0];
        double sum = 0.0;
        double sum_sq = 0.0;

        for (float v : s) {
            if (v < min_v) min_v = v;
            if (v > max_v) max_v = v;
            sum += v;
            sum_sq += static_cast<double>(v) * v;
        }

        stats.valid = true;
        stats.min_volts = min_v;
        stats.max_volts = max_v;
        stats.vpp_volts = max_v - min_v;
        stats.mean_volts = static_cast<float>(sum / n);
        stats.rms_volts = static_cast<float>(std::sqrt(sum_sq / n));

        // Estimativa simples de frequência por contagem de cruzamento por zero/média (com histerese)
        // Regra do contrato G09: taxa desconhecida ou inválida impede medidas temporais apresentadas como exatas
        if (is_sample_rate_valid() && stats.vpp_volts > 0.05f) {
            const float threshold = stats.mean_volts;
            const float hysteresis = stats.vpp_volts * 0.1f;
            struct Edges { size_t count{}, first{}, last{}; };
            Edges rising, falling;
            enum class Level { Unknown, Low, High };
            auto level = Level::Unknown;
            for (size_t i = 0; i < n; ++i) {
                auto next = level;
                if (s[i] > threshold + hysteresis) next = Level::High;
                else if (s[i] < threshold - hysteresis) next = Level::Low;
                if (next == level) continue;
                if (level != Level::Unknown) {
                    auto& edges = next == Level::High ? rising : falling;
                    if (edges.count++ == 0) edges.first = i;
                    edges.last = i;
                }
                level = next;
            }

            const auto& edges = rising.count > 1 ? rising : falling;
            if (edges.count > 1) {
                const double periods_per_sample = static_cast<double>(edges.count - 1) / (edges.last - edges.first);
                stats.estimated_freq_hz = static_cast<float>(sample_rate_hz * periods_per_sample);
                stats.freq_valid = true;
            }
        }

        return stats;
    }
};

} // namespace hantek::core
