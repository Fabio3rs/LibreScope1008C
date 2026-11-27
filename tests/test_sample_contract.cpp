#include <iostream>
#include <vector>
#include <cmath>
#include <numbers>
#include <cassert>
#include "hantek/core/samples.hpp"
#include "hantek/core/types.hpp"

using namespace hantek::core;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... ";
    try {
        test_func();
        std::cout << "OK\n";
        ++passed_tests;
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    } catch (...) {
        std::cout << "FAILED: unknown exception\n";
    }
}

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            throw std::runtime_error(std::string("Assertion failed: ") + #cond + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

#define TEST_ASSERT_NEAR(a, b, eps) \
    do { \
        if (std::abs((a) - (b)) > (eps)) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| <= " + #eps + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

void test_signal_source_contract() {
    SampleBatch batch{};
    TEST_ASSERT(batch.source == SignalSource::UsbHardware);
    TEST_ASSERT(to_string(SignalSource::UsbHardware) == "UsbHardware");
    TEST_ASSERT(to_string(SignalSource::Simulated) == "Simulated");
    TEST_ASSERT(to_string(SignalSource::RecordingReplay) == "RecordingReplay");
    TEST_ASSERT(to_string(SignalSource::ReferenceTrace) == "ReferenceTrace");
    TEST_ASSERT(to_string(SignalSource::MathChannel) == "MathChannel");

    batch.source = SignalSource::Simulated;
    TEST_ASSERT(batch.source == SignalSource::Simulated);
    batch.source = SignalSource::RecordingReplay;
    TEST_ASSERT(batch.source == SignalSource::RecordingReplay);
}

void test_time_quality_and_unknown_rate() {
    SampleBatch batch{};
    batch.sample_rate_hz = 100'000.0;
    batch.time_quality = TimeQuality::HardwareClock;
    TEST_ASSERT(batch.is_sample_rate_valid());

    // Generate 1 kHz square wave (100 samples per period at 100 kSa/s)
    for (size_t i = 0; i < 300; ++i) {
        batch.channels[0].push_back((i % 100 < 50) ? 2.0f : -2.0f);
    }

    // When sample rate is known and valid: frequency is accurately estimated and marked valid
    auto stats = batch.calculate_statistics(0);
    TEST_ASSERT(stats.valid);
    TEST_ASSERT(stats.freq_valid);
    TEST_ASSERT_NEAR(stats.estimated_freq_hz, 1000.0f, 0.1f);

    // G09 Rule: Unknown sample rate must impede reporting exact time measurements
    batch.time_quality = TimeQuality::Unknown;
    TEST_ASSERT(!batch.is_sample_rate_valid());
    auto stats_unknown = batch.calculate_statistics(0);
    TEST_ASSERT(stats_unknown.valid);
    TEST_ASSERT(!stats_unknown.freq_valid);
    TEST_ASSERT(stats_unknown.estimated_freq_hz == 0.0f);

    // G09 Rule: Negative, zero, or non-finite sample rate also invalidates rate
    batch.time_quality = TimeQuality::HardwareClock;
    batch.sample_rate_hz = 0.0;
    TEST_ASSERT(!batch.is_sample_rate_valid());
    TEST_ASSERT(!batch.calculate_statistics(0).freq_valid);

    batch.sample_rate_hz = -1000.0;
    TEST_ASSERT(!batch.is_sample_rate_valid());
    TEST_ASSERT(!batch.calculate_statistics(0).freq_valid);

    batch.sample_rate_hz = std::numeric_limits<double>::quiet_NaN();
    TEST_ASSERT(!batch.is_sample_rate_valid());
    TEST_ASSERT(!batch.calculate_statistics(0).freq_valid);

    for (const double rate : {1e-100, 1e100}) {
        batch.sample_rate_hz = rate;
        const auto extreme = batch.calculate_statistics(0);
        TEST_ASSERT(extreme.valid && extreme.vpp_volts == 4.0);
        TEST_ASSERT(!extreme.freq_valid && !extreme.pulse_valid && !extreme.transitions_valid);
        TEST_ASSERT(extreme.estimated_freq_hz == 0.0f && extreme.period_sec == 0.0f);
    }
}

void test_invariance_under_visual_transform_changes() {
    // Contract requirement: "A mesma sequência física mantém valores, duração e medidas
    // ao mudar zoom, pan, V/div ou origem de leitura."
    ChannelTransform transform{};
    transform.unit = PhysicalUnit::Volts;
    transform.v_per_lsb = 0.010f; // 10 mV/LSB (+/- 20V range)
    transform.cal_zero = 2048.0f;
    transform.cal_gain = 1.0f;
    transform.probe_attenuation = 10.0f; // 10X attenuation probe

    SampleBatch batch{};
    batch.sample_rate_hz = 50'000.0;
    batch.transforms[0] = transform;

    // 100 raw ADC counts sequence
    for (size_t i = 0; i < 200; ++i) {
        // Raw ADC oscillating between 2048 (0V) and 3048 (+1000 counts = +10V at 1X -> +100V with 10X)
        const RawSample count = (i % 40 < 20) ? 3048 : 2048;
        batch.raw_channels[0].push_back(count);
    }

    batch.apply_physical_conversion(0);
    const auto stats_before = batch.calculate_statistics(0);
    const auto values_before = batch.channels[0];

    // Alter visual display properties (zoom, pan, vertical shift in div)
    batch.transforms[0].display_offset_div = 3.5f;
    batch.transforms[0].display_v_per_div = 2.0f;
    batch.transforms[0].display_time_offset_s = 0.005f;

    // Physical values MUST be 100% invariant
    for (size_t i = 0; i < batch.raw_channels[0].size(); ++i) {
        const float phys = batch.transforms[0].raw_to_physical(batch.raw_channels[0][i]);
        TEST_ASSERT_NEAR(phys, values_before[i], 1e-6f);
    }

    const auto stats_after = batch.calculate_statistics(0);
    TEST_ASSERT_NEAR(stats_before.min_volts, stats_after.min_volts, 1e-6f);
    TEST_ASSERT_NEAR(stats_before.max_volts, stats_after.max_volts, 1e-6f);
    TEST_ASSERT_NEAR(stats_before.vpp_volts, stats_after.vpp_volts, 1e-6f);
    TEST_ASSERT_NEAR(stats_before.mean_volts, stats_after.mean_volts, 1e-6f);
    TEST_ASSERT_NEAR(stats_before.rms_volts, stats_after.rms_volts, 1e-6f);
    TEST_ASSERT_NEAR(stats_before.estimated_freq_hz, stats_after.estimated_freq_hz, 1e-6f);
}

void test_discontinuity_and_gaps_not_invented() {
    // Contract requirement: "Lacunas entre capturas precisam de representação própria.
    // Descontinuidades não são preenchidas por amostras inventadas."
    SampleBatch batch{};
    batch.sequence_id = 42;
    batch.has_discontinuity = true;
    batch.gap_duration_ns = 250'000'000; // 250 ms gap

    // Only genuine samples from acquisition are present
    batch.channels[0] = {1.0f, 2.0f, 3.0f};
    TEST_ASSERT(batch.has_discontinuity);
    TEST_ASSERT(batch.gap_duration_ns == 250'000'000);
    // Number of samples must be exactly what hardware/source produced, no padding
    TEST_ASSERT(batch.sample_count(0) == 3);
}

void test_transducer_current_clamp_physical_unit() {
    // CC-65 Current Clamp: 10 mV/A (100 A/V factor) on Range_400mV (0.0002 V/LSB)
    ChannelTransform clamp_tf{};
    clamp_tf.unit = PhysicalUnit::Amperes;
    clamp_tf.v_per_lsb = 0.0002f;
    clamp_tf.cal_zero = 2048.0f;
    clamp_tf.cal_gain = 1.0f;
    clamp_tf.probe_attenuation = 100.0f; // 100 A / V

    // 2548 counts = +500 counts -> 500 * 0.0002 V = 0.1 V -> 0.1 V * 100 A/V = 10.0 A
    const float current_a = clamp_tf.raw_to_physical(2548);
    TEST_ASSERT_NEAR(current_a, 10.0f, 1e-4f);

    // Roundtrip back to raw ADC
    const RawSample raw = clamp_tf.physical_to_raw(current_a);
    TEST_ASSERT(raw == 2548);
    TEST_ASSERT(to_string(clamp_tf.unit) == "A");
}

void test_trigger_position_and_interchannel_skew() {
    SampleBatch batch{};
    batch.trigger_sample_index = 1024;
    TEST_ASSERT(batch.trigger_sample_index.has_value());
    TEST_ASSERT(*batch.trigger_sample_index == 1024);

    // Multiplexed ADC sampling order causes inter-channel time skew
    // E.g. at 2.4 MSa/s aggregate, each subsequent channel is shifted by 1/2.4MHz = 416.67 ns
    for (size_t ch = 0; ch < 8; ++ch) {
        batch.channel_skew_ns[ch] = static_cast<double>(ch) * 416.666667;
    }
    TEST_ASSERT_NEAR(batch.channel_skew_ns[0], 0.0, 1e-4);
    TEST_ASSERT_NEAR(batch.channel_skew_ns[1], 416.6667, 1e-3);
    TEST_ASSERT_NEAR(batch.channel_skew_ns[7], 2916.6667, 1e-3);
}

int main() {
    std::cout << "=== Hantek 1008C - Unified Sample & Time Contract Tests (G09) ===\n";

    run_test("Signal Source contract and enumeration", test_signal_source_contract);
    run_test("Time Quality and unknown sample rate protection", test_time_quality_and_unknown_rate);
    run_test("Physical invariance under UI visual transform changes", test_invariance_under_visual_transform_changes);
    run_test("Discontinuity and gap representation without invented samples", test_discontinuity_and_gaps_not_invented);
    run_test("Current clamp CC-65 physical unit and roundtrip conversion", test_transducer_current_clamp_physical_unit);
    run_test("Trigger sample index and interchannel skew tracking", test_trigger_position_and_interchannel_skew);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All unified sample contract tests passed successfully!\n";
    return 0;
}
