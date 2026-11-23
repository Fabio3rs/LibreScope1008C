#pragma once

#include <cstdint>
#include <vector>
#include <array>
#include <span>
#include <cmath>
#include <numeric>
#include <algorithm>

namespace hantek::core {

using RawSample = uint16_t;      // Amostra crua do ADC de 12 bits (0..4095)
using VoltageSample = float;     // Amostra convertida em Volts

struct ChannelStatistics {
    float min_volts{0.0f};
    float max_volts{0.0f};
    float vpp_volts{0.0f};
    float mean_volts{0.0f};
    float rms_volts{0.0f};
    float estimated_freq_hz{0.0f};
    bool valid{false};
};

struct SampleBatch {
    uint64_t sequence_id{0};
    double timestamp_seconds{0.0};
    double sample_rate_hz{0.0};
    std::array<std::vector<VoltageSample>, 8> channels;
    std::array<std::vector<RawSample>, 8> raw_channels;
    // Final partial multiplexed scan of a finite hardware sweep, in wire lane order.
    std::vector<RawSample> trailing_adc_words;
    uint8_t physical_scan_width{0};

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
        if (stats.vpp_volts > 0.05f && sample_rate_hz > 0.0) {
            const float threshold = stats.mean_volts;
            const float hysteresis = stats.vpp_volts * 0.1f;
            size_t edge_count = 0;
            size_t first_edge = 0;
            size_t last_edge = 0;
            bool armed = s[0] < threshold - hysteresis;

            for (size_t i = 1; i < n; ++i) {
                if (armed && s[i] > threshold + hysteresis) {
                    if (edge_count == 0) first_edge = i;
                    last_edge = i;
                    ++edge_count;
                    armed = false;
                } else if (s[i] < threshold - hysteresis) {
                    armed = true;
                }
            }

            if (edge_count > 1) {
                const double periods_per_sample = static_cast<double>(edge_count - 1) / (last_edge - first_edge);
                stats.estimated_freq_hz = static_cast<float>(sample_rate_hz * periods_per_sample);
            }
        }

        return stats;
    }
};

} // namespace hantek::core
