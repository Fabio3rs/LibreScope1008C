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
    std::vector<Case> result;
    {
        Case c{"ramp_rising", {}, 100'000.0, -1000, 999, 0.0};
        for (int i = 0; i < 2000; ++i) {
            c.data.push_back(static_cast<int16_t>(-1000 + i));
        }
        result.push_back(std::move(c));
    }
    {
        Case c{"ramp_falling", {}, 100'000.0, -1000, 999, 0.0};
        for (int i = 0; i < 2000; ++i) {
            c.data.push_back(static_cast<int16_t>(999 - i));
        }
        result.push_back(std::move(c));
    }
    {
        // Global minimum in the first five samples, then a small sine.
        Case c{"early_minimum", {}, 100'000.0, -2000, 500, 0.0};
        c.data = {-2000, 0, 0, 0, 0};
        for (int i = 0; i < 2000; ++i) {
            c.data.push_back(static_cast<int16_t>(
                std::lround(500 * std::sin(2 * std::numbers::pi * i / 100.0))));
        }
        c.expected_frequency_hz = 1000.0;
        result.push_back(std::move(c));
    }
    for (const int period : {100, 101, 37}) {
        Case c{"sine_period_" + std::to_string(period), {}, 100'000.0, -1000, 1000, 100'000.0 / period};
        for (int i = 0; i < 4000; ++i) {
            c.data.push_back(static_cast<int16_t>(std::lround(
                1000 * std::sin(2 * std::numbers::pi * i / period))));
        }
        int16_t lo = 32767, hi = -32768;
        for (auto v : c.data) { lo = std::min(lo, v); hi = std::max(hi, v); }
        c.expected_min = lo;
        c.expected_max = hi;
        result.push_back(std::move(c));
    }
    {
        Case c{"square_1khz", {}, 200'000.0, -100, 300, 1000.0};
        for (int i = 0; i < 4000; ++i) {
            c.data.push_back((i / 100) % 2 ? int16_t{-100} : int16_t{300});
        }
        result.push_back(std::move(c));
    }
    return result;
}

} // namespace hantek::test::vendor_measurements
