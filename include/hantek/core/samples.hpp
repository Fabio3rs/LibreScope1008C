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
#include <limits>
#include <iterator>

namespace hantek::core {

using RawSample = uint16_t;      // Amostra crua do ADC de 12 bits (0..4095)
using VoltageSample = float;     // Amostra convertida em Volts
inline constexpr RawSample MAX_RAW_ADC_CODE = 4095;

struct VoltageCurve {
    struct Point {
        float counts{};
        float volts{};
    };
    static constexpr size_t capacity = 9;
    std::array<Point, capacity> points{};
    uint32_t size{};

    [[nodiscard]] constexpr bool complete() const noexcept {
        return size >= 3 && size <= capacity && points.front().counts < 0 &&
               points[size - 1].counts > 0;
    }

    [[nodiscard]] bool valid() const noexcept {
        if (size > capacity) {
            return false;
        }
        bool has_zero = false;
        for (size_t i = 0; i < size; ++i) {
            const auto [counts, volts] = points[i];
            if (!std::isfinite(counts) || !std::isfinite(volts) ||
                std::abs(counts) > MAX_RAW_ADC_CODE ||
                (counts == 0) != (volts == 0) || (counts < 0) != (volts < 0) ||
                (i && (counts <= points[i - 1].counts || volts <= points[i - 1].volts))) {
                return false;
            }
            has_zero |= counts == 0;
        }
        return size == 0 || has_zero;
    }

    [[nodiscard]] constexpr float evaluate(float counts) const noexcept {
        const auto end = points.begin() + size - 1;
        const auto right = std::lower_bound(points.begin() + 1, end, counts,
            [](const Point& point, float value) { return point.counts < value; });
        const auto& left = *std::prev(right);
        return std::lerp(left.volts, right->volts, (counts - left.counts) / (right->counts - left.counts));
    }
};

// Representação de transformação rastreável (G09): separa ganho/offset de calibração,
// fator de ponta/transdutor e parâmetros de exibição na interface visual.
struct ChannelTransform {
    PhysicalUnit unit{PhysicalUnit::Volts};
    float probe_attenuation{1.0F}; // Ponta de prova (1X, 10X, 20X) ou
                                   // transdutor (ex. 100 A/V para CC-65)
    float cal_gain{1.0F};          // Ganho da calibração EEPROM
    float cal_zero{2048.0F};       // Ponto zero ADC da calibração EEPROM
    float v_per_lsb{0.010F};       // Resolução nominal do estágio ADC (V/LSB)
    float cal_offset{0.0F}; // Offset de calibração em Volts ou tara física
    bool inverted{false};           // Inversão lógica de sinal (G13)

    // Parâmetros estritamente VISUAIS de exibição na interface (NUNCA alteram o valor físico dos dados):
    float display_offset_div{0.0F};    // Posição vertical da grade em divisões
    float display_v_per_div{1.0F};     // Escala visual da grade (V/div)
    float display_time_offset_s{0.0F}; // Posição horizontal / pan
    VoltageCurve voltage_curve{};

    [[nodiscard]] static constexpr ChannelTransform from_config(const ChannelConfig& config) noexcept {
        ChannelTransform transform;
        transform.v_per_lsb = static_cast<float>(volts_per_lsb(config.range));
        transform.probe_attenuation = config.probe_attenuation;
        transform.cal_offset = config.offset_volts;
        return transform;
    }

    [[nodiscard]] constexpr float volts_to_physical(float volts) const noexcept {
        const float val = volts * probe_attenuation + cal_offset;
        return inverted ? -val : val;
    }

    // Conversão física pura (ADC raw -> grandeza física):
    [[nodiscard]] constexpr float raw_to_physical(RawSample raw) const noexcept {
        const float counts = static_cast<float>(raw) - cal_zero;
        const float volts = voltage_curve.complete() ? voltage_curve.evaluate(counts) : counts * (v_per_lsb * cal_gain);
        return volts_to_physical(volts);
    }

    // Conversão inversa (física -> ADC raw esperado):
    [[nodiscard]] constexpr RawSample physical_to_raw(float physical_value) const noexcept {
        const float val = inverted ? -physical_value : physical_value;
        if (voltage_curve.complete()) {
            const float volts = (val - cal_offset) / probe_attenuation;
            const auto end = voltage_curve.points.begin() + voltage_curve.size - 1;
            const auto right = std::lower_bound(voltage_curve.points.begin() + 1, end, volts,
                [](const VoltageCurve::Point& point, float value) { return point.volts < value; });
            const auto& left = *std::prev(right);
            const float counts = std::lerp(left.counts, right->counts, (volts - left.volts) / (right->volts - left.volts));
            return static_cast<RawSample>(std::clamp(cal_zero + counts, 0.0F, static_cast<float>(MAX_RAW_ADC_CODE)));
        }
        const float denom = (v_per_lsb * cal_gain) * probe_attenuation;
        if (denom == 0.0F) {
            return static_cast<RawSample>(cal_zero);
        }
        const float raw = cal_zero + ((val - cal_offset) / denom);
        return static_cast<RawSample>(std::clamp(raw, 0.0F, static_cast<float>(MAX_RAW_ADC_CODE)));
    }
};

inline void convert_adc_to_physical(std::span<const RawSample> counts, const ChannelTransform& transform,
                                    std::vector<VoltageSample>& physical) {
    physical.resize(counts.size());
    if (transform.voltage_curve.complete()) {
        std::ranges::transform(counts, physical.begin(), [&](RawSample raw) {
            const float delta = static_cast<float>(raw) - transform.cal_zero;
            return transform.volts_to_physical(transform.voltage_curve.evaluate(delta));
        });
    } else {
        const float gain = transform.v_per_lsb * transform.cal_gain;
        std::ranges::transform(counts, physical.begin(), [&](RawSample raw) {
            const float delta = static_cast<float>(raw) - transform.cal_zero;
            return transform.volts_to_physical(delta * gain);
        });
    }
}

struct ChannelStatistics {
    // 12 Medidas de Nível / Tensão:
    double vpp_volts{0.0};            // 1. Vpp (Pico a pico)
    float max_volts{0.0F};            // 2. Vmax (Máximo)
    float min_volts{0.0F};            // 3. Vmin (Mínimo)
    float mean_volts{0.0F};           // 4. Vmean (Média aritmética)
    double vamp_volts{0.0};           // 5. Vamp (Amplitude = Vtop - Vbase)
    float top_volts{0.0F};  // 6. Vtop (Nível superior / teto modal do pulso)
    float base_volts{0.0F}; // 7. Vbase (Nível inferior / base modal do pulso)
    float mid_volts{0.0F};  // 8. Vmid (Ponto intermediário 50%)
    float rms_volts{0.0F};  // 9. Vrms (RMS em toda a janela)
    float cycle_rms_volts{
        0.0F}; // 10. Vcrms (RMS de ciclo em número inteiro de períodos)
    double overshoot_percent{0.0};   // 11. Overshoot (% sobrelevação = (Vmax - Vtop)/Vamp * 100%)
    double preshoot_percent{0.0};    // 12. Preshoot (% pré-oscilação = (Vbase - Vmin)/Vamp * 100%)

    // 8 Medidas Temporais:
    float estimated_freq_hz{0.0F}; // 13. Frequência (Hz)
    float period_sec{0.0F};        // 14. Período (s)
    float rise_time_sec{0.0F};     // 15. Tempo de Subida (10% a 90%)
    float fall_time_sec{0.0F};     // 16. Tempo de Descida (90% a 10%)
    float pos_width_sec{
        0.0F}; // 17. Largura Positiva (+Width, tempo em nível alto)
    float neg_width_sec{
        0.0F}; // 18. Largura Negativa (-Width, tempo em nível baixo)
    float pos_duty_cycle{0.0F}; // 19. +Duty Cycle (% razão cíclica positiva)
    float neg_duty_cycle{0.0F}; // 20. -Duty Cycle (% razão cíclica negativa)

    // Sinalizadores de validade e saturação:
    bool valid{false};               // Se os dados básicos do canal são válidos
    bool freq_valid{false};          // Se frequência e período são válidos
    bool pulse_valid{false};         // Se largura de pulso e duty cycle são válidos
    bool transitions_valid{false};   // Se tempos de subida/descida são válidos
    bool rise_valid{false};
    bool fall_valid{false};
    bool cycle_rms_valid{false};     // Se Vcrms é válido (requer pelo menos 1 ciclo completo)
    bool overshoot_valid{false};     // Se overshoot / preshoot são válidos
    bool saturated{false};           // Se houve saturação/clipping nos limites do ADC
};

struct SampleBatch {
    static constexpr size_t CHANNEL_SLOTS = 8;

    // Identidade e proveniência (G09)
    uint64_t sequence_id{0};
    std::string session_id{};
    SignalSource source{SignalSource::UsbHardware};
    uint32_t configuration_segment_id{0}; // Segmento de configuração homogênea

    // Temporização e qualidade
    double timestamp_seconds{0.0};
    double sample_rate_hz{0.0};
    TimeQuality time_quality{TimeQuality::HardwareClock};
    uint64_t utc_anchor_ns{0};                     // Âncora UTC absoluta (nanossegundos desde Unix epoch)
    std::optional<uint64_t> host_timestamp_ns{};   // Carimbo de bloco no domínio do host. A época depende da origem.
    std::optional<uint64_t> host_arrival_ns{};     // Instante de chegada no host via USB (com jitter de driver)

    // Trigger e alinhamento temporal entre canais
    std::optional<size_t> trigger_sample_index{};  // Posição de disparo do trigger dentro do lote
    std::array<double, CHANNEL_SLOTS> channel_skew_ns{}; // Desvio temporal intercanal conhecido devido ao ADC multiplexado

    // Descontinuidades e lacunas temporais (gaps)
    bool has_discontinuity{false};                 // Indica perda de pacotes, estouro de buffer ou salto de tempo
    uint64_t gap_duration_ns{0};                   // Duração estimada do intervalo ausente em nanossegundos

    // Canais de dados
    std::array<std::vector<VoltageSample>, CHANNEL_SLOTS> channels;
    std::array<std::vector<RawSample>, CHANNEL_SLOTS> raw_channels;
    std::array<ChannelTransform, CHANNEL_SLOTS> transforms;

    // Final partial multiplexed scan of a finite hardware sweep, in wire lane order.
    std::vector<RawSample> trailing_adc_words;
    uint8_t physical_scan_width{0};

    // Copy provenance when constructing a slice without copying sample buffers or scan tails.
    void copy_metadata_from(const SampleBatch& source_batch) {
        sequence_id = source_batch.sequence_id;
        session_id = source_batch.session_id;
        source = source_batch.source;
        configuration_segment_id = source_batch.configuration_segment_id;
        timestamp_seconds = source_batch.timestamp_seconds;
        sample_rate_hz = source_batch.sample_rate_hz;
        time_quality = source_batch.time_quality;
        utc_anchor_ns = source_batch.utc_anchor_ns;
        host_timestamp_ns = source_batch.host_timestamp_ns;
        host_arrival_ns = source_batch.host_arrival_ns;
        trigger_sample_index = source_batch.trigger_sample_index;
        channel_skew_ns = source_batch.channel_skew_ns;
        has_discontinuity = source_batch.has_discontinuity;
        gap_duration_ns = source_batch.gap_duration_ns;
        transforms = source_batch.transforms;
    }

    [[nodiscard]] bool has_gap_before() const noexcept {
        return has_discontinuity || gap_duration_ns != 0;
    }

    [[nodiscard]] bool is_sample_rate_valid() const noexcept {
        return std::isfinite(sample_rate_hz) && sample_rate_hz > 0.0 && time_quality != TimeQuality::Unknown;
    }

    // The two representations describe the same channel samples. A partial
    // physical scan remains separate until its channel mapping is known.
    [[nodiscard]] size_t sample_count(size_t ch) const noexcept {
        if (ch >= channels.size()) {
            return 0;
        }
        return std::max(channels[ch].size(), raw_channels[ch].size());
    }

    [[nodiscard]] bool is_channel_active(size_t ch) const noexcept {
        return sample_count(ch) != 0;
    }

    [[nodiscard]] bool empty() const noexcept {
        for (size_t ch = 0; ch < channels.size(); ++ch) {
            if (is_channel_active(ch)) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] bool has_voltage_samples(size_t ch) const noexcept {
        return ch < channels.size() && !channels[ch].empty();
    }

    [[nodiscard]] size_t max_voltage_sample_count() const noexcept {
        size_t count = 0;
        for (const auto &samples : channels) {
            count = std::max(count, samples.size());
        }
        return count;
    }

    // Converte amostras cruas para grandezas físicas com o ChannelTransform correspondente
    void apply_physical_conversion(size_t ch) {
        if (ch >= channels.size() || raw_channels[ch].empty()) {
            return;
        }
        convert_adc_to_physical(raw_channels[ch], transforms[ch], channels[ch]);
    }

    void apply_all_physical_conversions() {
        for (size_t ch = 0; ch < raw_channels.size(); ++ch) {
            if (!raw_channels[ch].empty() && channels[ch].empty()) {
                apply_physical_conversion(ch);
            }
        }
    }

    [[nodiscard]] ChannelStatistics calculate_statistics(size_t ch) const noexcept {
        if (!has_voltage_samples(ch)) {
            return {};
        }
        auto stats = calculate_voltage_statistics(channels[ch], sample_rate_hz, time_quality);
        // Saturação nos limites do ADC de 12 bits, quando a origem inclui os códigos brutos.
        if (stats.valid) {
            stats.saturated = std::ranges::any_of(raw_channels[ch], [](RawSample raw) {
                constexpr int ADC_SATURATION_MARGIN_CODES = 10;
                return raw <= ADC_SATURATION_MARGIN_CODES || raw >= MAX_RAW_ADC_CODE - ADC_SATURATION_MARGIN_CODES;
            });
        }
        return stats;
    }

    [[nodiscard]] static ChannelStatistics calculate_voltage_statistics(
        std::span<const float> s, double sample_rate_hz, TimeQuality time_quality) noexcept {
        ChannelStatistics stats{};
        const size_t n = s.size();
        if (n == 0) {
            return stats;
        }

        // 1. Extremos básicos e somas para média e RMS
        float min_v = std::numeric_limits<float>::infinity();
        float max_v = -min_v;
        double sum = 0.0;
        double sum_sq = 0.0;
        size_t finite_count = 0;

        for (float v : s) {
            if (!std::isfinite(v)) {
                continue;
            }
            ++finite_count;
            if (v < min_v) {
                min_v = v;
            }
            if (v > max_v) {
                max_v = v;
            }
            sum += v;
            sum_sq += static_cast<double>(v) * v;
        }
        if (finite_count == 0) {
            return stats;
        }

        stats.valid = true;
        stats.min_volts = min_v;
        stats.max_volts = max_v;
        stats.vpp_volts = double(max_v) - min_v;
        stats.mean_volts = static_cast<float>(sum / finite_count);
        stats.rms_volts = static_cast<float>(std::sqrt(sum_sq / finite_count));

        // 2. Vtop e Vbase (detecção modal por histograma de 100 bins conforme IEEE 181)
        constexpr float MIN_HISTOGRAM_PEAK_TO_PEAK_V = 0.02F;
        constexpr int MIN_HISTOGRAM_FINITE_SAMPLES = 10;
        if (stats.vpp_volts < MIN_HISTOGRAM_PEAK_TO_PEAK_V || finite_count < MIN_HISTOGRAM_FINITE_SAMPLES) {
            constexpr float MIN_EXTREMA_OVERSHOOT_AMPLITUDE_V = 0.005F;
            stats.top_volts = max_v;
            stats.base_volts = min_v;
            stats.vamp_volts = stats.vpp_volts;
            stats.mid_volts = std::midpoint(min_v, max_v);
            stats.overshoot_valid = (stats.vamp_volts > MIN_EXTREMA_OVERSHOOT_AMPLITUDE_V);
            stats.overshoot_percent = 0.0F;
            stats.preshoot_percent = 0.0F;
        } else {
            constexpr int HISTOGRAM_BINS = 100;
            std::array<size_t, HISTOGRAM_BINS> hist{};
            std::array<double, HISTOGRAM_BINS> bin_sum{};
            const double inv_bin_w = static_cast<double>(HISTOGRAM_BINS) / (double(max_v) - double(min_v));

            const auto add_to_histogram = [&](float v) {
                const int bin = std::min(static_cast<int>((double(v) - double(min_v)) * inv_bin_w),
                                         HISTOGRAM_BINS - 1);
                ++hist[bin];
                bin_sum[bin] += v;
            };
            if (finite_count == n) {
                std::ranges::for_each(s, add_to_histogram);
            } else {
                for (float v : s) {
                    if (std::isfinite(v)) {
                        add_to_histogram(v);
                    }
                }
            }

            // Split at the sample mean so an isolated extreme cannot move both
            // populated modes into the same half of the histogram.
            const auto split = static_cast<size_t>(std::clamp(
                (sum / finite_count - min_v) * inv_bin_w, 1.0, static_cast<double>(hist.size() - 1)));
            size_t top_bin = split;
            size_t max_top_count = 0;
            for (size_t b = split; b < hist.size(); ++b) {
                if (hist[b] > max_top_count) {
                    max_top_count = hist[b];
                    top_bin = b;
                }
            }

            size_t base_bin = 0;
            size_t max_base_count = 0;
            for (size_t b = 0; b < split; ++b) {
                if (hist[b] > max_base_count) {
                    max_base_count = hist[b];
                    base_bin = b;
                }
            }

            // Calcula média das amostras nos bins modais
            float vtop = (max_top_count > 0) ? static_cast<float>(bin_sum[top_bin] / hist[top_bin]) : max_v;
            float vbase = (max_base_count > 0) ? static_cast<float>(bin_sum[base_bin] / hist[base_bin]) : min_v;

            // Se distribuição não tiver modos separados (ex: senoide pura, triângulo), usa extremos
            const double flat_bin_count = static_cast<double>(finite_count) / hist.size();
            if (vtop <= vbase || max_top_count < 2 || max_base_count < 2 ||
                max_top_count <= 2 * flat_bin_count || max_base_count <= 2 * flat_bin_count) {
                vtop = max_v;
                vbase = min_v;
            }

            stats.top_volts = vtop;
            stats.base_volts = vbase;
            stats.vamp_volts = double(vtop) - vbase;
            stats.mid_volts = std::midpoint(vbase, vtop);

            // 3. Overshoot e Preshoot
            constexpr float MIN_HISTOGRAM_OVERSHOOT_AMPLITUDE_V = 0.01F;
            if (stats.vamp_volts > MIN_HISTOGRAM_OVERSHOOT_AMPLITUDE_V) {
                stats.overshoot_valid = true;
                stats.overshoot_percent = (max_v > stats.top_volts) ?
                    ((double(max_v) - stats.top_volts) / stats.vamp_volts * 100.0) : 0.0;
                stats.preshoot_percent = (min_v < stats.base_volts) ?
                    ((double(stats.base_volts) - min_v) / stats.vamp_volts * 100.0) : 0.0;
            }
        }

        // 4. Medidas Temporais e Vcrms via interpolação linear dos cruzamentos
        // Timing uses the longest continuous run. Retain sample spacing and
        // avoid pairing edges on opposite sides of a gap.
        std::span<const float> timing_samples(s);
        if (finite_count != n) {
            size_t best_begin = 0, best_size = 0, run_begin = 0;
            for (size_t i = 0; i < n; ++i) {
                if (!std::isfinite(s[i])) {
                    run_begin = i + 1;
                } else if (i + 1 - run_begin > best_size) {
                    best_begin = run_begin;
                    best_size = i + 1 - run_begin;
                }
            }
            timing_samples = timing_samples.subspan(best_begin, best_size);
        }
        double timing_base = stats.base_volts;
        double timing_top = stats.top_volts;
        if (finite_count != n && timing_samples.size() >= 4) {
            const auto extremes = std::ranges::minmax_element(timing_samples);
            timing_base = *extremes.min;
            timing_top = *extremes.max;
        }
        const double timing_amplitude = timing_top - timing_base;
        constexpr double MIN_BATCH_TIMING_AMPLITUDE_V = 0.02;
        if (std::isfinite(sample_rate_hz) && sample_rate_hz > 0.0 && time_quality != TimeQuality::Unknown &&
            timing_amplitude > MIN_BATCH_TIMING_AMPLITUDE_V && timing_samples.size() >= 4) {
            const auto s = timing_samples;
            const auto n = s.size();
            const double dt = 1.0 / sample_rate_hz;
            const auto positive_float = [](double value) {
                return value > 0.0 && value <= std::numeric_limits<float>::max()
                           ? static_cast<float>(value)
                           : 0.0F;
            };
            const double thresh = std::midpoint(timing_base, timing_top);
            const double h = timing_amplitude * 0.05; // Histerese de 5% para rejeição de ruído

            std::vector<double> rising_edges;
            std::vector<double> falling_edges;
            constexpr int SAMPLES_PER_EDGE_ESTIMATE = 10;
            constexpr int EDGE_RESERVE_HEADROOM = 16;
            constexpr int MAX_INITIAL_EDGE_RESERVE = 512;
            const auto edge_reserve = std::min<size_t>(n / SAMPLES_PER_EDGE_ESTIMATE + EDGE_RESERVE_HEADROOM,
                                                       MAX_INITIAL_EDGE_RESERVE);
            rising_edges.reserve(edge_reserve);
            falling_edges.reserve(edge_reserve);

            enum class State { Unknown, Low, High };
            State state = State::Unknown;
            double crossing = -1.0;

            for (size_t i = 0; i < n; ++i) {
                const double val = s[i];
                if (state == State::Unknown) {
                    if (val > thresh + h) {
                        state = State::High;
                    } else if (val < thresh - h) {
                        state = State::Low;
                    }
                    continue;
                }
                const double previous = s[i - 1];
                const bool rising = state == State::Low;
                const bool beyond_midpoint = rising ? val > thresh : val < thresh;
                if (!beyond_midpoint) {
                    crossing = -1.0;
                    continue;
                }
                if (rising ? previous <= thresh : previous >= thresh) {
                    crossing = static_cast<double>(i - 1) +
                               (thresh - previous) / (val - previous);
                }
                if (rising ? val <= thresh + h : val >= thresh - h) {
                    continue;
                }
                if (crossing >= 0.0) {
                    (rising ? rising_edges : falling_edges).push_back(crossing);
                }
                state = rising ? State::High : State::Low;
                crossing = -1.0;
            }

            // 5. Frequência e Período
            const auto& frequency_edges = rising_edges.size() >= 2 ? rising_edges : falling_edges;
            if (frequency_edges.size() >= 2) {
                const double samples_per_period = (frequency_edges.back() - frequency_edges.front()) /
                    static_cast<double>(frequency_edges.size() - 1);
                const auto period = positive_float(samples_per_period / sample_rate_hz);
                const auto frequency = positive_float(sample_rate_hz / samples_per_period);
                if (period > 0.0F && frequency > 0.0F) {
                    stats.period_sec = period;
                    stats.estimated_freq_hz = frequency;
                    stats.freq_valid = true;
                }
            }

            // 6. Larguras de Pulso (+Width, -Width) e Duty Cycles (+Duty, -Duty)
            const bool starts_on_rising = rising_edges.size() >= falling_edges.size();
            const auto& cycle_edges = starts_on_rising ? rising_edges : falling_edges;
            const auto& opposite_edges = starts_on_rising ? falling_edges : rising_edges;
            double sum_high = 0.0, sum_low = 0.0;
            size_t cycles = 0, opposite = 0;
            for (size_t i = 1; i < cycle_edges.size(); ++i) {
                const double start = cycle_edges[i - 1];
                const double end = cycle_edges[i];
                while (opposite < opposite_edges.size() &&
                       opposite_edges[opposite] <= start) {
                    ++opposite;
                }
                if (opposite == opposite_edges.size() ||
                    opposite_edges[opposite] >= end) {
                    continue;
                }
                const double first = opposite_edges[opposite] - start;
                const double second = end - opposite_edges[opposite];
                sum_high += starts_on_rising ? first : second;
                sum_low += starts_on_rising ? second : first;
                ++cycles;
            }
            if (cycles > 0) {
                stats.pos_width_sec = positive_float(sum_high * dt / cycles);
                stats.neg_width_sec = positive_float(sum_low * dt / cycles);
                stats.pos_duty_cycle = static_cast<float>(100.0 * sum_high / (sum_high + sum_low));
                stats.neg_duty_cycle = 100.0F - stats.pos_duty_cycle;
                stats.pulse_valid =
                    stats.pos_width_sec > 0.0F && stats.neg_width_sec > 0.0F;
            }

            // 7. Vcrms (RMS de ciclo sobre número inteiro de períodos)
            if (cycle_edges.size() >= 2) {
                const double start = cycle_edges.front();
                const double end = cycle_edges.back();
                if (end > start) {
                    double cycle_sum_sq = 0.0;
                    const auto partial_energy = [&](size_t i, double left, double right) {
                        const double a = std::lerp(double(s[i]), double(s[i + 1]), left - i);
                        const double b = std::lerp(double(s[i]), double(s[i + 1]), right - i);
                        return (right - left) * (a * a + a * b + b * b) / 3.0;
                    };
                    size_t i = static_cast<size_t>(start);
                    if (start > static_cast<double>(i)) {
                        cycle_sum_sq += partial_energy(i, start, std::min(end, static_cast<double>(i + 1)));
                        ++i;
                    }
                    // Interior intervals have unit width and exact sample endpoints.
                    const auto final_full = static_cast<size_t>(end);
                    double interior_energy = 0.0;
                    for (; i < final_full; ++i) {
                        const double a = s[i];
                        const double b = s[i + 1];
                        interior_energy += a * a + a * b + b * b;
                    }
                    cycle_sum_sq += interior_energy / 3.0;
                    if (static_cast<double>(i) < end) {
                        cycle_sum_sq +=
                            partial_energy(i, static_cast<double>(i), end);
                    }
                    stats.cycle_rms_volts = static_cast<float>(std::sqrt(cycle_sum_sq / (end - start)));
                    stats.cycle_rms_valid = true;
                }
            } else {
                stats.cycle_rms_volts = stats.rms_volts;
            }

            // 8. Tempos de Subida (Rise Time) e Descida (Fall Time) entre 10% e 90%
            {
                const double v10 = timing_base + 0.10 * timing_amplitude;
                const double v90 = timing_base + 0.90 * timing_amplitude;

                double sum_rise = 0.0;
                size_t count_rise = 0;
                double sum_fall = 0.0;
                size_t count_fall = 0;

                double rise_start = -1.0;
                double fall_start = -1.0;
                for (size_t i = 1; i < n; ++i) {
                    const double previous = s[i - 1];
                    const double current = s[i];
                    const auto crossing = [&](double level) {
                        return static_cast<double>(i - 1) + (level - previous) / (current - previous);
                    };
                    if (current > previous) {
                        if (current >= v90) {
                            fall_start = -1.0;
                        }
                        if (previous <= v10 && current > v10) {
                            rise_start = crossing(v10);
                        }
                        if (rise_start >= 0.0 && previous < v90 && current >= v90) {
                            sum_rise += (crossing(v90) - rise_start) * dt;
                            ++count_rise;
                            rise_start = -1.0;
                        }
                    } else if (current < previous) {
                        if (current <= v10) {
                            rise_start = -1.0;
                        }
                        if (previous >= v90 && current < v90) {
                            fall_start = crossing(v90);
                        }
                        if (fall_start >= 0.0 && previous > v10 && current <= v10) {
                            sum_fall += (crossing(v10) - fall_start) * dt;
                            ++count_fall;
                            fall_start = -1.0;
                        }
                    }
                }

                if (count_rise > 0) {
                    stats.rise_time_sec = positive_float(sum_rise / count_rise);
                    stats.rise_valid = stats.rise_time_sec > 0.0F;
                }
                if (count_fall > 0) {
                    stats.fall_time_sec = positive_float(sum_fall / count_fall);
                    stats.fall_valid = stats.fall_time_sec > 0.0F;
                }
                stats.transitions_valid = stats.rise_valid || stats.fall_valid;
            }
        }

        return stats;
    }
};

} // namespace hantek::core
