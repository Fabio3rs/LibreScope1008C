// Differential probe for the vendor HTFFTDll.dll (Windows x86 only).
//
// dsoHTFFT at 0x10001350 is __stdcall (RET 0x14), verified in Ghidra:
//   int16 dsoHTFFT(const double* input, uint32 n, uint32 window,
//                  double* magnitudes /* n/2 */, int16 decibels);
// Window codes (FUN_100010c0): 0 rectangular, 1 Hann, 2 Hamming,
// 3 Blackman, 4 "Bartlett", 5 "flat top". The DLL is loaded from the path
// given by the user and never redistributed.
//
// Output: one JSON object per line with both magnitude spectra.

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>
#include "hantek/dsp/fft_processor.hpp"
#include "tests/fixtures/pcap_batch47_fixture.hpp"

namespace {
using FftFn = int16_t(__stdcall*)(const double* input, uint32_t n, uint32_t window, double* magnitudes,
                                  int16_t decibels);

struct Signal {
    std::string name;
    std::vector<double> samples;
};

std::vector<Signal> signals(uint32_t n, std::string_view extra) {
    std::vector<Signal> result;
    const auto tone = [n](double bin, double amplitude, double offset) {
        std::vector<double> s(n);
        for (uint32_t i = 0; i < n; ++i)
            s[i] = offset + amplitude * std::sin(2 * std::numbers::pi * bin * i / n);
        return s;
    };
    result.push_back({"sine_1vpk_bin64", tone(64.0, 1.0, 0.0)});
    result.push_back({"sine_1vpk_bin64_5", tone(64.5, 1.0, 0.0)});
    result.push_back({"dc_1v", tone(0.0, 0.0, 1.0)});
    if (extra == "--impulse") {
        std::vector<double> impulse(n);
        impulse[n / 8] = 1.0;
        result.push_back({"impulse_n_over_8", std::move(impulse)});
    }
    if (extra == "--nyquist") {
        std::vector<double> alternating(n);
        for (uint32_t i = 0; i < n; ++i)
            alternating[i] = i % 2 == 0 ? 1.0 : -1.0;
        result.push_back({"nyquist_1vpk", std::move(alternating)});
    }
    if (extra == "--two-tone") {
        auto mixed = tone(32.0, 1.0, 0.0);
        const auto second = tone(79.0, 0.25, 0.0);
        for (uint32_t i = 0; i < n; ++i) mixed[i] += second[i];
        result.push_back({"two_tones_bins32_79", std::move(mixed)});
    }
    if (extra == "--archived-ch1") {
        std::vector<double> samples(n);
        for (uint32_t i = 0; i < n; ++i) {
            const auto& bank = i < 250 ? hantek::test::kBatch47Bank2 : hantek::test::kBatch47Bank3;
            const auto offset = (i % 250) * 16;
            const int adc = (bank[offset] | (bank[offset + 1] << 8)) & 0x0FFF;
            samples[i] = (adc - 2048) / 2048.0;
        }
        result.push_back({"archived_ch1", std::move(samples)});
    }
    return result;
}

size_t print_magnitudes(std::span<const double> magnitudes) {
    size_t invalid = 0;
    for (size_t k = 0; k < magnitudes.size(); ++k) {
        if (k) std::putchar(',');
        if (std::isfinite(magnitudes[k])) std::printf("%.17g", magnitudes[k]);
        else {
            std::fputs("null", stdout);
            ++invalid;
        }
    }
    return invalid;
}
} // namespace

int main(int argc, char** argv) {
    const std::string_view size = argc >= 3 ? argv[2] : "1024";
    const auto extra = argc == 4 ? std::string_view(argv[3]) : std::string_view{};
    if (argc < 2 || argc > 4 ||
        (!extra.empty() && extra != "--impulse" && extra != "--nyquist" &&
         extra != "--two-tone" && extra != "--archived-ch1") ||
        (argc == 4 && extra.empty()) || (extra == "--archived-ch1" && size != "256") ||
        (size != "256" && size != "512" && size != "1024" && size != "2048")) {
        std::fprintf(stderr, "Usage: vendor_fft_probe <path to HTFFTDll.dll> [256|512|1024|2048] "
                             "[--impulse|--nyquist|--two-tone|--archived-ch1 (256 only)]\n");
        return 2;
    }
    const HMODULE module = LoadLibraryExA(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!module) {
        std::fprintf(stderr, "LoadLibrary failed: %lu\n", GetLastError());
        return 1;
    }
    const auto fft = reinterpret_cast<FftFn>(reinterpret_cast<void*>(GetProcAddress(module, "dsoHTFFT")));
    if (!fft) {
        std::fprintf(stderr, "missing export dsoHTFFT\n");
        FreeLibrary(module);
        return 1;
    }
    const uint32_t n = static_cast<uint32_t>(std::stoi(std::string(size)));
    bool complete = true;
    for (const auto& signal : signals(n, extra)) {
        const std::vector<float> samples(signal.samples.begin(), signal.samples.end());
        for (uint32_t window = 0; window <= 5; ++window) {
            for (int16_t decibels = 0; decibels <= 1; ++decibels) {
                std::vector<double> magnitudes(n / 2, std::nan(""));
                const auto status = fft(signal.samples.data(), n, window, magnitudes.data(), decibels);
                using namespace hantek::dsp;
                const auto result = FftProcessor::compute(samples, n, static_cast<FftWindowType>(window),
                    decibels ? FftScaleType::Decibels : FftScaleType::Linear, n, 0, 0, FftOutput::MagnitudeOnly);
                std::printf("{\"signal\":\"%s\",\"n\":%u,\"window\":%u,\"decibels\":%d,\"status\":%d,\"magnitudes\":[",
                            signal.name.c_str(), n, window, decibels, status);
                const auto invalid = print_magnitudes(magnitudes);
                std::printf("],\"vendor_nonfinite\":%zu,\"librescope_valid\":%s,\"librescope_magnitudes\":[",
                            invalid, result.valid ? "true" : "false");
                const auto invalid_local = print_magnitudes(result.magnitudes);
                std::printf("],\"librescope_nonfinite\":%zu}\n", invalid_local);
                complete &= status == 1 && invalid == 0 && result.valid && invalid_local == 0;
            }
        }
    }
    FreeLibrary(module);
    return complete && !std::ferror(stdout) ? 0 : 1;
}
