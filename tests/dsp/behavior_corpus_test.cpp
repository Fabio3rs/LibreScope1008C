#include <gtest/gtest.h>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "fixtures/corpus_signals.hpp"
#include "fixtures/vendor_measurement_signals.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/dsp/measurements.hpp"
#include "support/test_paths.hpp"
#include "vendor/json11/json11.hpp"

using namespace hantek;
using namespace hantek::dsp;
using namespace hantek::test;

TEST(BehaviorCorpusTest, DcConstantSignal) {
    constexpr float DC_V = 2.5F;
    constexpr int CAPTURE_SAMPLES = 1000;
    constexpr double SAMPLE_RATE_HZ = 100000.0;
    auto sig = SignalCorpusGenerator::generate_dc(DC_V, CAPTURE_SAMPLES, SAMPLE_RATE_HZ);

    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);

    ASSERT_TRUE(stats.valid);
    EXPECT_NEAR(stats.max_volts, sig.expected_vmax, 1e-4);
    EXPECT_NEAR(stats.min_volts, sig.expected_vmin, 1e-4);
    EXPECT_NEAR(stats.vpp_volts, sig.expected_vpp, 1e-4);
    EXPECT_NEAR(stats.rms_volts, sig.expected_vrms, 1e-3);
    EXPECT_EQ(stats.estimated_freq_hz, 0.0);

    auto pt = SignalProcessor::pre_meas(sig.raw_adc);
    EXPECT_NEAR(pt.max_peak(), sig.raw_adc[0], 1);
    EXPECT_NEAR(pt.min_trough(), sig.raw_adc[0], 1);
}

TEST(BehaviorCorpusTest, SineCoherent) {
    constexpr double TONE_HZ = 1000.0;
    constexpr int CAPTURE_SAMPLES = 2000;
    constexpr double SAMPLE_RATE_HZ = 100000.0;
    auto sig = SignalCorpusGenerator::generate_sine(TONE_HZ, 1.0, 0.0, CAPTURE_SAMPLES, SAMPLE_RATE_HZ);

    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);

    ASSERT_TRUE(stats.valid);
    EXPECT_NEAR(stats.max_volts, sig.expected_vmax, 0.02);
    EXPECT_NEAR(stats.min_volts, sig.expected_vmin, 0.02);
    EXPECT_NEAR(stats.vpp_volts, sig.expected_vpp, 0.04);
    EXPECT_NEAR(stats.rms_volts, sig.expected_vrms, 0.02);
    EXPECT_NEAR(stats.estimated_freq_hz, sig.expected_freq_hz, 2.0);

    auto pt = SignalProcessor::pre_meas(sig.raw_adc);
    int16_t expected_adc_peak = static_cast<int16_t>((1.0F / 20.0F) * 2047.0F);
    EXPECT_NEAR(pt.max_peak(), expected_adc_peak, 2);
    EXPECT_NEAR(pt.min_trough(), -expected_adc_peak, 2);
}

TEST(BehaviorCorpusTest, RampMonotonic) {
    constexpr float RAMP_ENDPOINT_V = 10.0F;
    constexpr int CAPTURE_SAMPLES = 1000;
    constexpr double SAMPLE_RATE_HZ = 100000.0;
    auto sig_inc = SignalCorpusGenerator::generate_ramp_increasing(
        -RAMP_ENDPOINT_V, RAMP_ENDPOINT_V, CAPTURE_SAMPLES, SAMPLE_RATE_HZ);

    core::SampleBatch batch_inc{};
    batch_inc.sample_rate_hz = sig_inc.sample_rate_hz;
    batch_inc.channels[0] = sig_inc.volts;
    auto stats_inc = batch_inc.calculate_statistics(0);

    ASSERT_TRUE(stats_inc.valid);
    EXPECT_NEAR(stats_inc.min_volts, sig_inc.expected_vmin, 1e-3);
    EXPECT_NEAR(stats_inc.max_volts, sig_inc.expected_vmax, 1e-3);
    EXPECT_NEAR(stats_inc.vpp_volts, sig_inc.expected_vpp, 1e-3);
    EXPECT_NEAR(stats_inc.mean_volts, sig_inc.expected_vmean, 1e-2);
    EXPECT_EQ(stats_inc.estimated_freq_hz, 0.0);

    auto sig_dec = SignalCorpusGenerator::generate_ramp_decreasing(
        RAMP_ENDPOINT_V, -RAMP_ENDPOINT_V, CAPTURE_SAMPLES, SAMPLE_RATE_HZ);
    core::SampleBatch batch_dec{};
    batch_dec.sample_rate_hz = sig_dec.sample_rate_hz;
    batch_dec.channels[0] = sig_dec.volts;
    auto stats_dec = batch_dec.calculate_statistics(0);

    ASSERT_TRUE(stats_dec.valid);
    EXPECT_NEAR(stats_dec.min_volts, sig_dec.expected_vmin, 1e-3);
    EXPECT_NEAR(stats_dec.max_volts, sig_dec.expected_vmax, 1e-3);
    EXPECT_NEAR(stats_dec.vpp_volts, sig_dec.expected_vpp, 1e-3);
}

TEST(BehaviorCorpusTest, PulseDutyCycles) {
    constexpr double PULSE_HZ = 1000.0;
    constexpr double HIGH_V = 5.0;
    constexpr int PULSE_CYCLES = 10;
    constexpr double SAMPLE_RATE_HZ = 100000.0;
    auto sig20 = SignalCorpusGenerator::generate_pulse(PULSE_HZ, HIGH_V, 0.0, 20.0, PULSE_CYCLES, SAMPLE_RATE_HZ);
    auto meas20 = SignalProcessor::measure_pulse(sig20.volts, sig20.sample_rate_hz);
    ASSERT_TRUE(meas20.has_value());
    EXPECT_NEAR(meas20->duty_cycle_percent, 20.0F, 1.0F);
    EXPECT_NEAR(meas20->period_sec, 0.001F, 1e-5F);
    EXPECT_NEAR(meas20->positive_width_sec, 0.0002F, 1e-5F);
    EXPECT_NEAR(meas20->negative_width_sec, 0.0008F, 1e-5F);

    auto sig80 = SignalCorpusGenerator::generate_pulse(PULSE_HZ, HIGH_V, 0.0, 80.0, PULSE_CYCLES, SAMPLE_RATE_HZ);
    auto meas80 = SignalProcessor::measure_pulse(sig80.volts, sig80.sample_rate_hz);
    ASSERT_TRUE(meas80.has_value());
    EXPECT_NEAR(meas80->duty_cycle_percent, 80.0F, 1.0F);
    EXPECT_NEAR(meas80->positive_width_sec, 0.0008F, 1e-5F);
    EXPECT_NEAR(meas80->negative_width_sec, 0.0002F, 1e-5F);
}

TEST(BehaviorCorpusTest, ClippedSine) {
    constexpr double TONE_HZ = 1000.0;
    constexpr double UNCLIPPED_PEAK_V = 5.0;
    constexpr double CLIP_LIMIT_V = 2.5;
    constexpr int CAPTURE_SAMPLES = 2000;
    constexpr double SAMPLE_RATE_HZ = 100000.0;
    auto sig = SignalCorpusGenerator::generate_clipped_sine(
        TONE_HZ, UNCLIPPED_PEAK_V, CLIP_LIMIT_V, CAPTURE_SAMPLES, SAMPLE_RATE_HZ);

    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);

    ASSERT_TRUE(stats.valid);
    EXPECT_NEAR(stats.max_volts, 2.5, 1e-3);
    EXPECT_NEAR(stats.min_volts, -2.5, 1e-3);
    EXPECT_NEAR(stats.vpp_volts, 5.0, 1e-3);
    EXPECT_NEAR(stats.estimated_freq_hz, 1000.0, 5.0);
}

TEST(BehaviorCorpusTest, FewPointsAndIncomplete) {
    auto sig = SignalCorpusGenerator::generate_few_points();

    core::SampleBatch batch{};
    batch.sample_rate_hz = sig.sample_rate_hz;
    batch.channels[0] = sig.volts;
    auto stats = batch.calculate_statistics(0);

    ASSERT_TRUE(stats.valid);
    EXPECT_NEAR(stats.max_volts, 3.0, 1e-4);
    EXPECT_NEAR(stats.min_volts, 1.0, 1e-4);
    EXPECT_NEAR(stats.vpp_volts, 2.0, 1e-4);
    EXPECT_NEAR(stats.mean_volts, 2.0, 1e-4);
    EXPECT_EQ(stats.estimated_freq_hz, 0.0);

    auto meas = SignalProcessor::measure_pulse(sig.volts, sig.sample_rate_hz);
    EXPECT_FALSE(meas.has_value());
}

TEST(BehaviorCorpusTest, VersionedVendorMeasurementInputs) {
    constexpr float INPUT_VOLTS_PER_COUNT = 0.001F;
    constexpr double EXPECTED_VOLTS_PER_COUNT = 0.001;
    constexpr double FREQUENCY_RELATIVE_TOLERANCE = 0.001;
    std::ifstream corpus(::test::source_dir() / "docs/reverse-engineering/fixtures/vendor-meas-20261125.jsonl");
    ASSERT_TRUE(bool(corpus));
    for (const auto& input : vendor_measurements::cases()) {
        std::string line;
        ASSERT_TRUE(bool(std::getline(corpus, line)));
        std::string error;
        const auto observed = json11::Json::parse(line, error);
        ASSERT_TRUE(error.empty());
        EXPECT_EQ(observed["case"].string_value(), input.name);
        EXPECT_EQ(observed["samples"].number_value(), input.data.size());
        std::vector<float> volts;
        volts.reserve(input.data.size());
        for (auto count : input.data) {
            volts.push_back(count * INPUT_VOLTS_PER_COUNT);
        }
        const auto stats = SignalProcessor::calculate_all_measurements(volts, input.sample_rate_hz);
        const auto extrema = SignalProcessor::pre_meas(input.data);
        ASSERT_TRUE(stats.valid);
        EXPECT_EQ(extrema.min_trough(), observed["expected_min"].number_value());
        EXPECT_EQ(extrema.max_peak(), observed["expected_max"].number_value());
        EXPECT_NEAR(stats.min_volts, input.expected_min * EXPECTED_VOLTS_PER_COUNT, 1e-6);
        EXPECT_NEAR(stats.max_volts, input.expected_max * EXPECTED_VOLTS_PER_COUNT, 1e-6);
        EXPECT_NEAR(stats.mean_volts, observed["expected_mean"].number_value() * EXPECTED_VOLTS_PER_COUNT, 1e-6);
        if (input.expected_frequency_hz > 0) {
            EXPECT_TRUE(stats.freq_valid);
            EXPECT_NEAR(stats.estimated_freq_hz, input.expected_frequency_hz,
                        input.expected_frequency_hz * FREQUENCY_RELATIVE_TOLERANCE);
        } else {
            EXPECT_FALSE(stats.freq_valid);
        }
    }
    std::string extra;
    EXPECT_FALSE(std::getline(corpus, extra));
    EXPECT_TRUE(corpus.eof());
}
