#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace hantek::test::vendor_measurements {

struct Case {
    std::string name;
    std::vector<int16_t> data;
    double sample_rate_hz;
    int16_t expected_min, expected_max;
    double expected_frequency_hz; // 0 when not periodic
};

inline std::vector<Case> cases() {
    constexpr double DEFAULT_SAMPLE_RATE_HZ = 100'000.0;
    std::vector<Case> result;
    constexpr int RAMP_SAMPLES = 2000;
    {
        Case c{"ramp_rising", {}, DEFAULT_SAMPLE_RATE_HZ, -1000, 999, 0.0};
        for (int i = 0; i < RAMP_SAMPLES; ++i) {
            c.data.push_back(static_cast<int16_t>(-1000 + i));
        }
        result.push_back(std::move(c));
    }
    {
        Case c{"ramp_falling", {}, DEFAULT_SAMPLE_RATE_HZ, -1000, 999, 0.0};
        for (int i = 0; i < RAMP_SAMPLES; ++i) {
            c.data.push_back(static_cast<int16_t>(999 - i));
        }
        result.push_back(std::move(c));
    }
    {
        // Global minimum in the first five samples, then a small sine.
        constexpr int TONE_SAMPLES = 2000;
        constexpr double PERIOD_SAMPLES = 100.0;
        constexpr int TONE_PEAK_COUNTS = 500;
        Case c{"early_minimum", {}, DEFAULT_SAMPLE_RATE_HZ, -2000, 500, 0.0};
        c.data = {-2000, 0, 0, 0, 0};
        for (int i = 0; i < TONE_SAMPLES; ++i) {
            c.data.push_back(static_cast<int16_t>(
                std::lround(TONE_PEAK_COUNTS * std::sin(2 * std::numbers::pi * i / PERIOD_SAMPLES))));
        }
        c.expected_frequency_hz = 1000.0;
        result.push_back(std::move(c));
    }
    for (const int period : {100, 101, 37}) {
        constexpr int TONE_SAMPLES = 4000;
        constexpr int TONE_PEAK_COUNTS = 1000;
        Case c{"sine_period_" + std::to_string(period), {}, DEFAULT_SAMPLE_RATE_HZ, -1000, 1000,
               DEFAULT_SAMPLE_RATE_HZ / period};
        for (int i = 0; i < TONE_SAMPLES; ++i) {
            c.data.push_back(static_cast<int16_t>(std::lround(
                TONE_PEAK_COUNTS * std::sin(2 * std::numbers::pi * i / period))));
        }
        int16_t lo = 32767, hi = -32768;
        for (auto v : c.data) { lo = std::min(lo, v); hi = std::max(hi, v); }
        c.expected_min = lo;
        c.expected_max = hi;
        result.push_back(std::move(c));
    }
    {
        constexpr double SAMPLE_RATE_HZ = 200'000.0;
        constexpr int CAPTURE_SAMPLES = 4000;
        constexpr int HALF_PERIOD_SAMPLES = 100;
        Case c{"square_1khz", {}, SAMPLE_RATE_HZ, -100, 300, 1000.0};
        for (int i = 0; i < CAPTURE_SAMPLES; ++i) {
            c.data.push_back((i / HALF_PERIOD_SAMPLES) % 2 ? int16_t{-100} : int16_t{300});
        }
        result.push_back(std::move(c));
    }
    return result;
}

} // namespace hantek::test::vendor_measurements
