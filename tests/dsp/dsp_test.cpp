#include <gtest/gtest.h>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

#include "hantek/core/samples.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/dsp/measurements.hpp"

using namespace hantek;
using namespace hantek::dsp;

TEST(DspTest, DutyCycleMeasurement50Percent) {
    constexpr int PULSE_CYCLES = 3;
    constexpr int HIGH_SAMPLES = 50;
    constexpr int LOW_SAMPLES = 50;
    constexpr float HIGH_V = 5.0F;
    constexpr double SAMPLE_RATE_HZ = 100'000.0;
    std::vector<float> samples;
    samples.reserve(PULSE_CYCLES * (HIGH_SAMPLES + LOW_SAMPLES));
    for (int cycle = 0; cycle < PULSE_CYCLES; ++cycle) {
        for (int i = 0; i < HIGH_SAMPLES; ++i) {
            samples.push_back(HIGH_V);
        }
        for (int i = 0; i < LOW_SAMPLES; ++i) {
            samples.push_back(0.0F);
        }
    }

    auto meas = SignalProcessor::measure_pulse(samples, SAMPLE_RATE_HZ);
    ASSERT_TRUE(meas.has_value());
    EXPECT_NEAR(meas->duty_cycle_percent, 50.0F, 1.0F);
    EXPECT_NEAR(meas->period_sec, 0.001F, 1e-4F);
}

TEST(DspTest, DutyCycleMeasurement60Percent) {
    constexpr int PULSE_CYCLES = 3;
    constexpr int HIGH_SAMPLES = 60;
    constexpr int LOW_SAMPLES = 40;
    constexpr float HIGH_V = 5.0F;
    constexpr double SAMPLE_RATE_HZ = 100'000.0;
    std::vector<float> samples;
    for (int cycle = 0; cycle < PULSE_CYCLES; ++cycle) {
        for (int i = 0; i < HIGH_SAMPLES; ++i) {
            samples.push_back(HIGH_V);
        }
        for (int i = 0; i < LOW_SAMPLES; ++i) {
            samples.push_back(0.0F);
        }
    }

    auto meas = SignalProcessor::measure_pulse(samples, SAMPLE_RATE_HZ);
    ASSERT_TRUE(meas.has_value());
    EXPECT_NEAR(meas->duty_cycle_percent, 60.0F, 1.5F);
}

TEST(DspTest, PulseWidth25Percent) {
    constexpr int PULSE_CYCLES = 3;
    constexpr int HIGH_SAMPLES = 25;
    constexpr int LOW_SAMPLES = 75;
    constexpr float HIGH_V = 12.0F;
    constexpr double SAMPLE_RATE_HZ = 100'000.0;
    std::vector<float> samples;
    samples.reserve(PULSE_CYCLES * (HIGH_SAMPLES + LOW_SAMPLES));
    for (int cycle = 0; cycle < PULSE_CYCLES; ++cycle) {
        for (int i = 0; i < HIGH_SAMPLES; ++i) {
            samples.push_back(HIGH_V);
        }
        for (int i = 0; i < LOW_SAMPLES; ++i) {
            samples.push_back(0.0F);
        }
    }

    auto meas = SignalProcessor::measure_pulse(samples, SAMPLE_RATE_HZ);
    ASSERT_TRUE(meas.has_value());
    EXPECT_NEAR(meas->duty_cycle_percent, 25.0F, 1.0F);
}

TEST(DspTest, PulseDoesNotCrossInvalidSamples) {
    constexpr double SAMPLE_RATE_HZ = 1000.0;
    const auto gap = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> samples{0, 0, 1, 1, gap, 1, 0, 0, 1, 1};
    EXPECT_FALSE(SignalProcessor::measure_pulse(samples, SAMPLE_RATE_HZ));
    samples.insert(samples.end(), {0, 0, 1});
    const auto measured = SignalProcessor::measure_pulse(samples, SAMPLE_RATE_HZ);
    ASSERT_TRUE(measured.has_value());
    EXPECT_NEAR(measured->period_sec, 0.004, 1e-8);
    EXPECT_NEAR(measured->duty_cycle_percent, 50.0, 1e-6);
    EXPECT_FALSE(SignalProcessor::measure_pulse(samples, std::numeric_limits<double>::infinity()));
}

TEST(DspTest, SoftTriggerDetection) {
    std::vector<float> sine = {-2.0F, -1.0F, 0.1F,  1.5F,
                               2.0F,  1.5F,  -0.5F, -2.0F};

    auto trig_rise = SignalProcessor::find_trigger_point(
        sine, core::TriggerSlope::Rising, 0.0F);
    ASSERT_TRUE(trig_rise.has_value());
    EXPECT_EQ(*trig_rise, 2U);

    auto trig_fall = SignalProcessor::find_trigger_point(
        sine, core::TriggerSlope::Falling, 0.0F);
    ASSERT_TRUE(trig_fall.has_value());
    EXPECT_EQ(*trig_fall, 6U);
}

TEST(DspTest, DecimationAndInterpolation) {
    std::vector<float> in = {1.0F, 2.0F, 3.0F, 4.0F, 5.0F};

    auto dec = SignalProcessor::decimate(in, 3);
    ASSERT_EQ(dec.size(), 3U);
    EXPECT_NEAR(dec[0], 1.0F, 0.1F);
    EXPECT_NEAR(dec[1], 2.5F, 0.1F);
    EXPECT_NEAR(dec[2], 4.5F, 0.1F);

    std::vector<float> pair = {0.0F, 10.0F};
    auto interp = SignalProcessor::interpolate_linear_2x(pair);
    ASSERT_EQ(interp.size(), 3U);
    EXPECT_NEAR(interp[0], 0.0F, 1e-6F);
    EXPECT_NEAR(interp[1], 5.0F, 1e-6F);
    EXPECT_NEAR(interp[2], 10.0F, 1e-6F);
}

TEST(DspTest, PreMeasAndCalibratedVpp) {
    constexpr int ADC_FULL_SCALE_CODE = 4095;
    constexpr double SAMPLE_INTERVAL_S = 1e-6;
    std::vector<int16_t> adc_data = {
        100, 500, 2048, -100, -500, -2048, 1500, -1500, 2000, -2000
    };
    auto pt = SignalProcessor::pre_meas(adc_data);
    EXPECT_EQ(pt.max_peak(), 2048);
    EXPECT_EQ(pt.min_trough(), -2048);

    double vpp = SignalProcessor::calculate_calibrated_vpp(
        pt.max_peak(), pt.min_trough(), 1.0, ADC_FULL_SCALE_CODE);
    EXPECT_GT(vpp, 0.0);
    EXPECT_NEAR(vpp, (8.0 / 4095.0) * 4096.0, 0.1);

    std::vector<float> step = {0.0F, 0.0F, 0.1F, 0.5F, 0.9F, 1.0F, 1.0F};
    auto rise = SignalProcessor::calculate_rise_time(step, SAMPLE_INTERVAL_S);
    ASSERT_TRUE(rise.has_value());
    EXPECT_GT(*rise, 0.0);
}

TEST(DspTest, FftSinePeak) {
    constexpr double PEAK_V = 2.5;
    const double fs = 16000.0;
    const double f_target = 1000.0;
    const size_t n = 1024;
    std::vector<float> sine(n);
    for (size_t i = 0; i < n; ++i) {
        double t = static_cast<double>(i) / fs;
        sine[i] = static_cast<float>(PEAK_V * std::sin(2.0 * std::numbers::pi * f_target * t));
    }

    auto res = FftProcessor::compute(sine, fs, FftWindowType::Hanning, FftScaleType::Linear, n);
    ASSERT_FALSE(res.magnitudes.empty());
    EXPECT_GT(res.peak_frequency, 0.0);
    EXPECT_NEAR(res.peak_frequency, f_target, res.frequency_step * 1.5);
    EXPECT_GT(res.peak_magnitude, 1.0);
}

TEST(DspTest, FftDbvScalingAndWindows) {
    const double fs = 16000.0;
    const double f_target = 1000.0;
    const size_t n = 1024;
    std::vector<float> sine_1v_peak(n);
    for (size_t i = 0; i < n; ++i) {
        double t = static_cast<double>(i) / fs;
        sine_1v_peak[i] = static_cast<float>(1.0 * std::sin(2.0 * std::numbers::pi * f_target * t));
    }

    auto res_flattop_peak = FftProcessor::compute(sine_1v_peak, fs, FftWindowType::Flattop, FftScaleType::Decibels, n);
    EXPECT_NEAR(res_flattop_peak.peak_magnitude, 0.0, 0.2);

    auto res_flattop_rms = FftProcessor::compute(sine_1v_peak, fs, FftWindowType::Flattop, FftScaleType::DecibelsRms, n);
    EXPECT_NEAR(res_flattop_rms.peak_magnitude, -3.0103, 0.2);

    double delta_db = res_flattop_peak.peak_magnitude - res_flattop_rms.peak_magnitude;
    EXPECT_NEAR(delta_db, 3.0103, 0.05);

    constexpr float DC_V = 2.0F;
    std::vector<float> dc_signal(n, DC_V);
    auto res_dc = FftProcessor::compute(dc_signal, fs, FftWindowType::Rectangular, FftScaleType::Linear, n);
    EXPECT_NEAR(res_dc.magnitudes[0], 2.0, 1e-4);
}

TEST(DspTest, FftTwoCoherentTones) {
    constexpr size_t n = 1024;
    constexpr double fs = 64'000.0;
    constexpr size_t first_bin = 16, second_bin = 23;
    constexpr double DC_OFFSET_V = 0.25;
    constexpr double SECOND_TONE_PEAK_V = 0.4;
    std::vector<float> samples(n);
    for (size_t i = 0; i < n; ++i) {
        const auto phase = 2 * std::numbers::pi * i / n;
        samples[i] = static_cast<float>(DC_OFFSET_V + std::sin(first_bin * phase) +
                                        SECOND_TONE_PEAK_V * std::cos(second_bin * phase));
    }
    const auto result = FftProcessor::compute(samples, fs, FftWindowType::Rectangular,
                                               FftScaleType::Linear, n);
    ASSERT_TRUE(result.valid);
    ASSERT_EQ(result.magnitudes.size(), n / 2 + 1);
    EXPECT_EQ(result.peak_bin_index, first_bin);
    EXPECT_NEAR(result.peak_frequency, first_bin * fs / n, 1e-5);
    EXPECT_NEAR(result.magnitudes[0], 0.25, 1e-6);
    EXPECT_NEAR(result.magnitudes[first_bin], 1.0, 1e-6);
    EXPECT_NEAR(result.magnitudes[second_bin], 0.4, 1e-6);
    for (size_t bin = 1; bin < result.magnitudes.size(); ++bin) {
        if (bin != first_bin && bin != second_bin) {
            EXPECT_NEAR(result.magnitudes[bin], 0.0, 1e-6);
        }
    }
}

TEST(DspTest, FftNyquistBinScaling) {
    constexpr size_t n = 256;
    constexpr double fs = 16'000.0;
    std::vector<float> samples(n);
    for (size_t i = 0; i < n; ++i) {
        samples[i] = i % 2 == 0 ? 1.0F : -1.0F;
    }

    for (const auto scale : {FftScaleType::Linear, FftScaleType::Decibels, FftScaleType::DecibelsRms}) {
        const bool linear = scale == FftScaleType::Linear;
        const auto result = FftProcessor::compute(samples, fs, FftWindowType::Rectangular, scale, n);
        ASSERT_TRUE(result.valid);
        ASSERT_EQ(result.magnitudes.size(), n / 2 + 1);
        EXPECT_EQ(result.peak_bin_index, n / 2);
        EXPECT_EQ(result.peak_frequency, fs / 2);
        EXPECT_EQ(result.magnitudes.back(), (linear ? 1.0 : 0.0));
        for (size_t bin = 0; bin < n / 2; ++bin) {
            EXPECT_EQ(result.magnitudes[bin], (linear ? 0.0 : -120.0));
        }
    }
}

TEST(DspTest, BatchFrequencyPartialPeriods) {
    constexpr int CAPTURE_SAMPLES = 348;
    constexpr int PERIOD_SAMPLES = 100;
    constexpr int HIGH_SAMPLES = 50;
    constexpr float HIGH_V = 1.8F;
    constexpr float LOW_V = -0.2F;
    constexpr int SAMPLE_RATE_HZ = 100000;
    core::SampleBatch batch{};
    batch.sample_rate_hz = SAMPLE_RATE_HZ;
    for (size_t phase : {0, 25, 73}) {
        auto& samples = batch.channels[0];
        samples.clear();
        for (size_t i = 0; i < CAPTURE_SAMPLES; ++i) {
            samples.push_back((i + phase) % PERIOD_SAMPLES < HIGH_SAMPLES ? HIGH_V : LOW_V);
        }
        EXPECT_NEAR(batch.calculate_statistics(0).estimated_freq_hz, 1000.0, 0.01);
    }
    batch.channels[0] = {LOW_V, HIGH_V, HIGH_V, LOW_V};
    EXPECT_EQ(batch.calculate_statistics(0).estimated_freq_hz, 0.0);
    batch.channels[0] = {1, 0, 0, 0, 1, 0, 0};
    EXPECT_NEAR(batch.calculate_statistics(0).estimated_freq_hz, 25000.0, 0.01);
    batch.channels[0] = {0.5F, 1, 0, 0, 1};
    EXPECT_EQ(batch.calculate_statistics(0).estimated_freq_hz, 0.0);
}

TEST(DspTest, EdgeMeasurementsRejectNonfiniteInput) {
    const std::array<float, 6> pulse{0, 0, 1, 1, 0, 0};
    for (const double dt : {std::numeric_limits<double>::infinity(),
                            std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_FALSE(SignalProcessor::calculate_rise_time(pulse, dt));
        EXPECT_FALSE(SignalProcessor::calculate_fall_time(pulse, dt));
    }
    const auto inf = std::numeric_limits<float>::infinity();
    const std::array<float, 5> signal{-1, inf, -1, 1, -1};
    EXPECT_EQ(SignalProcessor::find_trigger_point(
                  signal, core::TriggerSlope::Rising, 0),
              3U);
    EXPECT_EQ(SignalProcessor::find_trigger_point(
                  signal, core::TriggerSlope::Falling, 0),
              4U);
    EXPECT_FALSE(SignalProcessor::find_trigger_point(signal, core::TriggerSlope::Falling, inf));
}

TEST(DspTest, ResamplingPreservesGapsAndFiniteValues) {
    const auto high = std::numeric_limits<float>::max();
    const auto gap = std::numeric_limits<float>::quiet_NaN();
    const std::array<float, 4> samples{high, high, 1.0F, gap};
    const auto reduced = SignalProcessor::decimate(samples, 2);
    ASSERT_EQ(reduced.size(), 2U);
    EXPECT_EQ(reduced[0], high);
    EXPECT_TRUE(std::isnan(reduced[1]));

    const std::array<float, 4> trace{1.0F, gap, 3.0F, 5.0F};
    const auto expanded = SignalProcessor::interpolate_linear_2x(trace);
    ASSERT_EQ(expanded.size(), 7U);
    EXPECT_EQ(expanded[0], 1.0F);
    EXPECT_EQ(expanded[4], 3.0F);
    EXPECT_EQ(expanded[5], 4.0F);
    EXPECT_EQ(expanded[6], 5.0F);
    EXPECT_TRUE(std::isnan(expanded[1]));
    EXPECT_TRUE(std::isnan(expanded[2]));
    EXPECT_TRUE(std::isnan(expanded[3]));
}
