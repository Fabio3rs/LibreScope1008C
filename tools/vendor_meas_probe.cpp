// Differential probe for the vendor MeasDll.dll (Windows x86 only).
//
// Loads the DLL from the path given on the command line; the DLL is never
// redistributed. Prototypes were verified in Ghidra against MeasDll.dll
// (image base 0x10000000): all exports used here are __stdcall, confirmed by
// their RET n instructions, and take ADC counts as int16, not volts.
//
// Output: one JSON object per line, one per synthetic case, with the vendor
// results next to the analytic expectation computed here.

#include <windows.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <string>
#include <vector>

namespace {

using PreMeasFn = void(__stdcall*)(int16_t* max5, int16_t* min5, const int16_t* data, int32_t count);
using ExtremeFn = double(__stdcall*)(const int16_t* extreme, double volts_per_div, int16_t divisor);
using VppFn = double(__stdcall*)(const int16_t* max5, const int16_t* min5, double volts_per_div, int16_t divisor);
using FindPeriodFn = void(__stdcall*)(uint32_t* edges, const int16_t* max5, const int16_t* min5,
                                      const int16_t* data, uint32_t count);
using FrequencyFn = double(__stdcall*)(const uint32_t* edges, double sample_interval);
using AverageFn = double(__stdcall*)(const int16_t* data, uint32_t count);

struct Vendor {
    PreMeasFn pre_meas;
    ExtremeFn max_volt;   // same entry as CalMinVolt (0x10001800): element [0]
    ExtremeFn top_volt;   // same entry as CalBaseVolt (0x10001870): element [4]
    VppFn vpp;
    FindPeriodFn find_period;
    FrequencyFn frequency;
    AverageFn average;
};

template<class Fn>
bool resolve(HMODULE module, const char* name, Fn& target) {
    target = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(module, name)));
    if (!target) std::fprintf(stderr, "missing export %s\n", name);
    return target != nullptr;
}

struct Case {
    std::string name;
    std::vector<int16_t> data;
    double sample_rate_hz;
    int16_t expected_min, expected_max;
    double expected_frequency_hz; // 0 when not periodic
};

std::vector<Case> cases() {
    std::vector<Case> result;
    {
        Case c{"ramp_rising", {}, 100'000.0, -1000, 999, 0.0};
        for (int i = 0; i < 2000; ++i) c.data.push_back(static_cast<int16_t>(-1000 + i));
        result.push_back(std::move(c));
    }
    {
        Case c{"ramp_falling", {}, 100'000.0, -1000, 999, 0.0};
        for (int i = 0; i < 2000; ++i) c.data.push_back(static_cast<int16_t>(999 - i));
        result.push_back(std::move(c));
    }
    {
        // Global minimum in the first five samples, then a small sine.
        Case c{"early_minimum", {}, 100'000.0, -2000, 500, 0.0};
        c.data = {-2000, 0, 0, 0, 0};
        for (int i = 0; i < 2000; ++i)
            c.data.push_back(static_cast<int16_t>(std::lround(500 * std::sin(2 * std::numbers::pi * i / 100.0))));
        c.expected_frequency_hz = 1000.0;
        result.push_back(std::move(c));
    }
    for (const int period : {100, 101, 37}) {
        Case c{"sine_period_" + std::to_string(period), {}, 100'000.0, -1000, 1000, 100'000.0 / period};
        for (int i = 0; i < 4000; ++i)
            c.data.push_back(static_cast<int16_t>(std::lround(1000 * std::sin(2 * std::numbers::pi * i / period))));
        int16_t lo = 32767, hi = -32768;
        for (auto v : c.data) { lo = std::min(lo, v); hi = std::max(hi, v); }
        c.expected_min = lo;
        c.expected_max = hi;
        result.push_back(std::move(c));
    }
    {
        Case c{"square_1khz", {}, 200'000.0, -100, 300, 1000.0};
        for (int i = 0; i < 4000; ++i) c.data.push_back((i / 100) % 2 ? int16_t{-100} : int16_t{300});
        result.push_back(std::move(c));
    }
    return result;
}

void print_array(const char* key, const int16_t* values) {
    std::printf("\"%s\":[%d,%d,%d,%d,%d]", key, values[0], values[1], values[2], values[3], values[4]);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: vendor_meas_probe <path to MeasDll.dll>\n");
        return 2;
    }
    const HMODULE module = LoadLibraryExA(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!module) {
        std::fprintf(stderr, "LoadLibrary failed: %lu\n", GetLastError());
        return 1;
    }
    Vendor v{};
    if (!resolve(module, "PreMeas", v.pre_meas) || !resolve(module, "CalMaxVolt", v.max_volt) ||
        !resolve(module, "CalTopVolt", v.top_volt) || !resolve(module, "CalVpp", v.vpp) ||
        !resolve(module, "FindPeriod", v.find_period) || !resolve(module, "CalFrequency", v.frequency) ||
        !resolve(module, "CalAverage", v.average))
        return 1;

    // 1 V/div over 8 divisions spread on 8000 counts: one count is 1 mV.
    constexpr double volts_per_div = 1.0;
    constexpr int16_t divisor = 8000;
    for (const auto& c : cases()) {
        std::array<int16_t, 5> max5{}, min5{};
        v.pre_meas(max5.data(), min5.data(), c.data.data(), static_cast<int32_t>(c.data.size()));
        std::array<uint32_t, 3> edges{};
        v.find_period(edges.data(), max5.data(), min5.data(), c.data.data(), static_cast<uint32_t>(c.data.size()));
        double sum = 0;
        for (auto x : c.data) sum += x;
        std::printf("{\"case\":\"%s\",\"samples\":%zu,", c.name.c_str(), c.data.size());
        print_array("pre_meas_max", max5.data());
        std::printf(",");
        print_array("pre_meas_min", min5.data());
        std::printf(",\"cal_max_volt\":%.9g,\"cal_min_volt\":%.9g,\"cal_top_volt\":%.9g,\"cal_base_volt\":%.9g,"
                    "\"cal_vpp\":%.9g,\"cal_average\":%.9g,\"find_period\":[%u,%u,%u],\"cal_frequency\":%.9g,"
                    "\"expected_min\":%d,\"expected_max\":%d,\"expected_mean\":%.9g,\"expected_frequency_hz\":%.9g}\n",
                    v.max_volt(max5.data(), volts_per_div, divisor), v.max_volt(min5.data(), volts_per_div, divisor),
                    v.top_volt(max5.data(), volts_per_div, divisor), v.top_volt(min5.data(), volts_per_div, divisor),
                    v.vpp(max5.data(), min5.data(), volts_per_div, divisor),
                    v.average(c.data.data(), static_cast<uint32_t>(c.data.size())),
                    edges[0], edges[1], edges[2], v.frequency(edges.data(), 1.0 / c.sample_rate_hz),
                    c.expected_min, c.expected_max, sum / static_cast<double>(c.data.size()),
                    c.expected_frequency_hz);
    }
    FreeLibrary(module);
    return 0;
}
