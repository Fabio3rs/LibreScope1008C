#include "hantek/dsp/fft_processor.hpp"
#include <cmath>
#include <numbers>
#include <algorithm>
#include <numeric>
#include <utility>

namespace hantek::dsp {

namespace {

// Inversão de bits para ordenação Radix-2
size_t reverse_bits(size_t val, int bits) {
    size_t result = 0;
    for (int i = 0; i < bits; ++i) {
        result = (result << 1) | (val & 1);
        val >>= 1;
    }
    return result;
}

// Próxima potência de 2
size_t next_power_of_two(size_t n) {
    if (n <= 1) {
        return 1;
    }
    size_t p = 1;
    while (p < n) {
        p <<= 1;
    }
    return p;
}

struct Radix2Plan {
    std::vector<size_t> reversed;
    std::vector<std::complex<double>> twiddles;
};

const Radix2Plan& radix2_plan(size_t n) {
    thread_local Radix2Plan plan;
    if (plan.reversed.size() == n) {
        return plan;
    }

    Radix2Plan next;
    next.reversed.resize(n);
    next.twiddles.resize(n - 1);
    int stages = 0;
    for (size_t temp = n; temp > 1; temp >>= 1) {
        ++stages;
    }
    for (size_t i = 0; i < n; ++i) {
        next.reversed[i] = reverse_bits(i, stages);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const size_t half = len / 2;
        for (size_t j = 0; j < half; ++j) {
            const double angle = -2.0 * std::numbers::pi * static_cast<double>(j) / static_cast<double>(len);
            next.twiddles[half - 1 + j] = {std::cos(angle), std::sin(angle)};
        }
    }
    plan = std::move(next);
    return plan;
}

} // namespace

std::vector<double> FftProcessor::generate_window(size_t n, FftWindowType type) {
    std::vector<double> w(n, 1.0);
    if (n <= 1) {
        return w;
    }

    const double n_minus_1 = static_cast<double>(n - 1);
    const double pi2 = 2.0 * std::numbers::pi;
    const double dVar1 = pi2 / n_minus_1;

    switch (type) {
    case FftWindowType::Rectangular:
        // Todos coeficientes = 1.0
        break;

    case FftWindowType::Hanning:
        // HTFFTDll: 0.5 - 0.5 * cos(i * dVar1)
        for (size_t i = 0; i < n; ++i) {
            w[i] = 0.5 - 0.5 * std::cos(static_cast<double>(i) * dVar1);
        }
        break;

    case FftWindowType::Hamming:
        // HTFFTDll: 0.54 - 0.46 * cos(i * dVar1)
        for (size_t i = 0; i < n; ++i) {
            w[i] = 0.54 - 0.46 * std::cos(static_cast<double>(i) * dVar1);
        }
        break;

    case FftWindowType::Blackman:
        // HTFFTDll: 0.42 - 0.5 * cos(x) + 0.08 * cos(2x)
        for (size_t i = 0; i < n; ++i) {
            double x = static_cast<double>(i) * dVar1;
            w[i] = 0.42 - 0.5 * std::cos(x) + 0.08 * std::cos(2.0 * x);
        }
        break;

    case FftWindowType::Bartlett:
        // Symmetric Bartlett window. The vendor window at code 4 is a descending ramp.
        for (size_t i = 0; i < n / 2; ++i) {
            w[i] = (2.0 * static_cast<double>(i)) / n_minus_1;
        }
        for (size_t i = n / 2; i < n; ++i) {
            w[i] = 2.0 - (2.0 * static_cast<double>(i)) / n_minus_1;
        }
        break;

    case FftWindowType::Flattop:
        // Five-term flat-top window. The measured vendor coefficients differ.
        for (size_t i = 0; i < n; ++i) {
            double x = static_cast<double>(i) * dVar1;
            w[i] = 0.5 * (1.0 - 1.93 * std::cos(x) + 1.29 * std::cos(2.0 * x)
                         - 0.388 * std::cos(3.0 * x) + 0.0322 * std::cos(4.0 * x));
        }
        break;
    }

    return w;
}

FftResult FftProcessor::compute(
    std::span<const float> samples,
    double sample_rate,
    FftWindowType window,
    FftScaleType scale,
    size_t target_size,
    size_t start_offset,
    size_t count,
    FftOutput output
) {
    FftResult result;
    std::span<const float> slice = samples;
    if (start_offset < samples.size()) {
        slice = samples.subspan(start_offset);
        if (count > 0 && count < slice.size()) {
            slice = slice.subspan(0, count);
        }
    } else if (start_offset > 0) {
        return result;
    }

    if (slice.size() < MIN_INPUT_SAMPLES || !std::isfinite(sample_rate) || sample_rate <= 0.0) {
        return result;
    }

    constexpr int MIN_REQUESTED_FFT_SAMPLES = 16;
    constexpr int MIN_AUTO_FFT_SAMPLES = 256;
    size_t n = target_size;
    if (n < MIN_REQUESTED_FFT_SAMPLES || (n & (n - 1)) != 0) {
        n = next_power_of_two(slice.size());
        if (n < MIN_AUTO_FFT_SAMPLES) {
            n = MIN_AUTO_FFT_SAMPLES;
        }
        if (n > MAX_FFT_SAMPLES) {
            n = MAX_FFT_SAMPLES;
        }
    } else {
        if (n < MIN_REQUESTED_FFT_SAMPLES) {
            n = MIN_REQUESTED_FFT_SAMPLES;
        }
        if (n > MAX_FFT_SAMPLES) {
            n = MAX_FFT_SAMPLES;
        }
    }

    const auto copy_len = std::min(slice.size(), n);
    const double frequency_step = sample_rate / static_cast<double>(n);
    const double window_duration = static_cast<double>(copy_len) / sample_rate;
    if (frequency_step <= 0.0 || !std::isfinite(window_duration)) {
        return result;
    }
    // Each worker keeps only its last plan and window, without shared locks.
    const auto& plan = radix2_plan(n);
    struct WindowCoefficients {
        std::vector<double> values;
        FftWindowType type{};
        double sum{};
    };
    thread_local WindowCoefficients coefficients;
    if (coefficients.values.size() != copy_len || coefficients.type != window) {
        coefficients.values = generate_window(copy_len, window);
        coefficients.type = window;
        const double sum = std::accumulate(coefficients.values.begin(), coefficients.values.end(), 0.0);
        coefficients.sum = sum > 0.0 ? sum : 1.0;
    }
    const double window_sum = coefficients.sum;

    // Preencher buffer complexo com janela aplicada
    thread_local std::vector<std::complex<double>> buffer;
    buffer.resize(n);
    if (copy_len < n) {
        std::ranges::fill(buffer, std::complex<double>{});
    }
    for (size_t i = 0; i < copy_len; ++i) {
        if (!std::isfinite(slice[i])) {
            return result;
        }
        buffer[plan.reversed[i]] = {static_cast<double>(slice[i]) * coefficients.values[i], 0.0};
    }

    // Borboletas Cooley-Tukey (Decimation In Time) com tabela de twiddles por estágio (sem drift)
    for (size_t len = 2; len <= n; len <<= 1) {
        const size_t half_len = len >> 1;
        const auto* twiddles = plan.twiddles.data() + (half_len - 1);
        for (size_t i = 0; i < n; i += len) {
            for (size_t j = 0; j < half_len; ++j) {
                const std::complex<double> u = buffer[i + j];
                const std::complex<double> v = buffer[i + j + half_len] * twiddles[j];
                buffer[i + j] = u + v;
                buffer[i + j + half_len] = u - v;
            }
        }
    }

    // Extrair magnitudes e fases dos bins positivos (0 até N/2)
    const size_t num_bins = n / 2 + 1;
    result.magnitudes.resize(num_bins, 0.0);
    const bool include_phase = output == FftOutput::MagnitudeAndPhase;
    if (include_phase) {
        result.phases.resize(num_bins, 0.0);
    }
    result.frequency_step = frequency_step;
    result.window_duration = window_duration;
    result.nyquist_frequency = sample_rate * 0.5;

    // Escala unilateral de pico. DC e Nyquist têm peso unitário.
    constexpr double INTERIOR_BIN_WINDOW_SUM_WEIGHT = 0.5;
    const double norm = 1.0 / (window_sum * INTERIOR_BIN_WINDOW_SUM_WEIGHT);

    constexpr double NEAR_ZERO_MAGNITUDE_V = 1e-12;
    constexpr double NEAR_ZERO_DISPLAY_DB = -120.0;
    constexpr double AMPLITUDE_DECIBEL_FACTOR = 20.0;
    constexpr double PEAK_SEARCH_INITIAL_MAGNITUDE = -1e9;
    double max_mag = PEAK_SEARCH_INITIAL_MAGNITUDE;
    size_t max_idx = 0;

    for (size_t k = 0; k < num_bins; ++k) {
        double mag = std::abs(buffer[k]) * norm;
        const bool edge_bin = k == 0 || k == n / 2;
        if (edge_bin) {
            mag = std::abs(buffer[k]) / window_sum;
        }

        if (scale == FftScaleType::Decibels) {
            // Referência de 1 V pico, com valor de exibição definido para bins quase nulos.
            if (mag <= NEAR_ZERO_MAGNITUDE_V) {
                mag = NEAR_ZERO_DISPLAY_DB;
            } else {
                mag = AMPLITUDE_DECIBEL_FACTOR * std::log10(mag);
            }
        } else if (scale == FftScaleType::DecibelsRms) {
            // Padrão dBV referenciado a 1 V RMS (senoide V_rms = V_peak / sqrt(2) para AC)
            double mag_rms = edge_bin ? mag : (mag / std::numbers::sqrt2);
            if (mag_rms <= NEAR_ZERO_MAGNITUDE_V) {
                mag = NEAR_ZERO_DISPLAY_DB;
            } else {
                mag = AMPLITUDE_DECIBEL_FACTOR * std::log10(mag_rms);
            }
        } else if (scale == FftScaleType::LinearRms) {
            // Escala linear RMS (V_rms = V_peak / sqrt(2) para componentes AC)
            mag = edge_bin ? mag : (mag / std::numbers::sqrt2);
        }

        result.magnitudes[k] = mag;
        if (include_phase) {
            result.phases[k] = std::arg(buffer[k]);
        }

        if (mag > max_mag) {
            max_mag = mag;
            max_idx = k;
        }
    }

    result.peak_bin_index = max_idx;
    result.peak_frequency = static_cast<double>(max_idx) * result.frequency_step;
    result.peak_magnitude = max_mag;
    result.valid = true;

    return result;
}

} // namespace hantek::dsp
