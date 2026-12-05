#include "hantek/core/samples.hpp"
#include "tools/benchmark_units.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <ctime>
#include <iostream>
#include <limits>
#include <random>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

using namespace hantek::core;
using Clock = std::chrono::steady_clock;
using Samples = std::vector<VoltageSample>;
using VoltageTable = std::array<VoltageSample, MAX_RAW_ADC_CODE + 1>;

double process_cpu_seconds() {
#ifdef _WIN32
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto ticks = [](FILETIME time) {
        return (static_cast<uint64_t>(time.dwHighDateTime) << bench::FILETIME_HIGH_WORD_BITS) |
            time.dwLowDateTime;
    };
    return static_cast<double>(ticks(kernel) + ticks(user)) / bench::FILETIME_TICKS_PER_SECOND;
#else
    return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#endif
}

void measure(std::string_view profile, std::string_view input, std::string_view method,
             std::span<const RawSample> codes, const auto& convert, double setup_ns = 0) {
    constexpr size_t warmup = 16;
    constexpr size_t trials = 250;
    Samples result;
    result.reserve(codes.size());
    for (size_t i = 0; i < warmup; ++i) {
        convert(codes, result);
    }
    std::array<double, trials> timings{};
    double checksum = 0.0;
    const double cpu_start = process_cpu_seconds();
    for (size_t i = 0; i < trials; ++i) {
        const auto start = Clock::now();
        convert(codes, result);
        timings[i] = std::chrono::duration<double, std::nano>(Clock::now() - start).count() /
            static_cast<double>(codes.size());
        checksum += result[i % result.size()];
    }
    const double cpu_seconds = process_cpu_seconds() - cpu_start;
    std::ranges::sort(timings);
    const auto percentile = [&](double p) { return timings[static_cast<size_t>(std::ceil(trials * p)) - 1]; };
    std::cout << profile << ',' << input << ',' << method << ',' << codes.size() << ',' << trials << ','
              << percentile(0.5) << ',' << percentile(0.95) << ',' << percentile(0.99) << ','
              << timings.back() << ',' << cpu_seconds << ',' << setup_ns << ',' << checksum << '\n';
}

bool benchmark_profile(std::string_view profile, const ChannelTransform& transform,
                       std::span<const RawSample> random, std::span<const RawSample> ramp) {
    VoltageTable table;
    const auto setup_start = Clock::now();
    for (size_t i = 0; i < table.size(); ++i) {
        table[i] = transform.raw_to_physical(static_cast<RawSample>(i));
    }
    const double setup_ns = std::chrono::duration<double, std::nano>(Clock::now() - setup_start).count();
    const auto product = [&](std::span<const RawSample> input, Samples& output) {
        convert_adc_to_physical(input, transform, output);
    };
    const auto lookup = [&](std::span<const RawSample> input, Samples& output) {
        output.resize(input.size());
        std::ranges::transform(input, output.begin(), [&](auto code) { return table[code]; });
    };
    const auto direct = [&](std::span<const RawSample> input, Samples& output) {
        output.resize(input.size());
        if (transform.voltage_curve.complete()) {
            const auto& curve = transform.voltage_curve;
            std::ranges::transform(input, output.begin(), [&](auto code) {
                const float counts = static_cast<float>(code) - transform.cal_zero;
                size_t right = 1;
                while (right + 1 < curve.size && curve.points[right].counts < counts) {
                    ++right;
                }
                const auto& a = curve.points[right - 1];
                const auto& b = curve.points[right];
                const float volts = std::lerp(a.volts, b.volts, (counts - a.counts) / (b.counts - a.counts));
                const float physical = volts * transform.probe_attenuation + transform.cal_offset;
                return transform.inverted ? -physical : physical;
            });
        } else {
            const float gain = transform.v_per_lsb * transform.cal_gain;
            std::ranges::transform(input, output.begin(), [&](auto code) {
                const float volts = (static_cast<float>(code) - transform.cal_zero) * gain;
                const float physical = volts * transform.probe_attenuation + transform.cal_offset;
                return transform.inverted ? -physical : physical;
            });
        }
    };

    // The ramp repeats the entire 12-bit domain, including extrapolated codes.
    const auto all_codes = ramp.first(table.size());
    const auto bits = [](float sample) { return std::bit_cast<uint32_t>(sample); };
    Samples reference;
    Samples alternative;
    product(all_codes, reference);
    direct(all_codes, alternative);
    if (!std::ranges::equal(reference, alternative, {}, bits, bits) ||
        !std::ranges::equal(reference, table, {}, bits, bits)) {
        std::cerr << "Conversion differs from the calibration reference for profile " << profile << '\n';
        return false;
    }
    for (size_t size : {size_t{500}, random.size()}) {
        const auto run = [&](std::string_view input, std::span<const RawSample> codes) {
            measure(profile, input, "product", codes, product);
            measure(profile, input, "lookup", codes, lookup, setup_ns);
            measure(profile, input, "direct", codes, direct);
        };
        run("ramp", ramp.first(size));
        run("random", random.first(size));
    }
    return true;
}

} // namespace

int main() {
    constexpr size_t long_block = size_t{16} * 1024;
    std::array<RawSample, long_block> random{};
    std::array<RawSample, long_block> ramp{};
    constexpr std::mt19937::result_type benchmark_seed = 42;
    constexpr auto random_code_mask = static_cast<std::mt19937::result_type>(MAX_RAW_ADC_CODE);
    constexpr auto ramp_code_mask = static_cast<size_t>(MAX_RAW_ADC_CODE);
    std::mt19937 rng(benchmark_seed);
    for (size_t i = 0; i < long_block; ++i) {
        random[i] = static_cast<RawSample>(rng() & random_code_mask);
        ramp[i] = static_cast<RawSample>(i & ramp_code_mask);
    }

    const ChannelTransform nominal;
    auto affine = nominal;
    affine.cal_gain = 1.025F;
    affine.cal_zero = 2039.5F;
    auto three = affine;
    three.voltage_curve.size = 3;
    three.voltage_curve.points[0] = {-400.0F, -0.3F};
    three.voltage_curve.points[2] = {200.0F, 0.5F};
    auto full = affine;
    full.voltage_curve.size = static_cast<uint32_t>(VoltageCurve::capacity);
    full.voltage_curve.points = {{{-1700, -16}, {-1200, -11}, {-700, -8}, {-200, -1}, {0, 0},
                                  {180, 1.2F}, {600, 7}, {1200, 12}, {1700, 16.5F}}};
    auto probe = full;
    probe.probe_attenuation = 10.0F;
    probe.cal_offset = 0.125F;
    probe.inverted = true;

    std::cout << "# ChannelTransform=" << sizeof(ChannelTransform)
              << ",SampleBatch=" << sizeof(SampleBatch)
              << ",table_per_channel=" << sizeof(VoltageTable) << '\n'
              << "profile,input,method,samples,repetitions,median_ns_per_sample,p95_ns_per_sample,"
                 "p99_ns_per_sample,max_ns_per_sample,cpu_seconds,setup_ns,checksum\n";
    for (const auto& [name, transform] : std::array{
             std::pair{"nominal", nominal}, std::pair{"affine", affine}, std::pair{"three", three},
             std::pair{"full", full}, std::pair{"full-probe-offset-inverted", probe}}) {
        if (!benchmark_profile(name, transform, random, ramp)) {
            return 1;
        }
    }
}
