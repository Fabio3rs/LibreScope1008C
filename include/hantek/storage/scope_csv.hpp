#pragma once

#include <charconv>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>

namespace hantek::storage {

struct ScopeCsvCapture {
    double clock_setting_seconds{};
    unsigned probe_index{};
    unsigned volt_div_index{};
    std::vector<float> samples;
};

enum class ScopeCsvError {
    OpenFailed, InvalidHeader, InvalidSample, SampleCountMismatch, ReadFailed, TooFewSamples,
    IncompatibleScale, IncompatibleClock
};

// Scope.exe 1.0.30 probe lookup (0x00438920) and HTNTLVDll dsoGetVoltDIVFactor.
inline constexpr std::array scope_probe_factors{1, 10, 100, 1000, 10000, 20, 10, 100, 100, 1000, 100, 1000, 1, 1};
inline constexpr std::array scope_vertical_factors{
    414.4F, 207.2F, 82.98F, 41.44F, 20.72F, 8.298F, 4.144F, 2.072F, 0.8298F};
// Scope.exe 1.0.30 timebase table at acquisition object +0x11720.
inline constexpr std::array scope_seconds_per_division{
    1e-9, 2e-9, 5e-9, 1e-8, 2e-8, 5e-8, 1e-7, 2e-7, 5e-7, 1e-6, 2e-6, 5e-6,
    1e-5, 2e-5, 5e-5, 1e-4, 2e-4, 5e-4, 1e-3, 2e-3, 5e-3, 1e-2, 2e-2, 5e-2,
    0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0,
    1000.0, 2000.0, 5000.0, 10000.0, 20000.0};

[[nodiscard]] inline bool valid_scope_csv_clock(double seconds_per_division) noexcept {
    for (const double setting : scope_seconds_per_division) {
        // Allow binary representation error, without silently changing the display setting.
        if (std::abs(seconds_per_division - setting) <=
            4 * std::numeric_limits<double>::epsilon() * setting) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] constexpr bool valid_scope_csv_scale(unsigned probe, unsigned vertical) noexcept {
    return probe < scope_probe_factors.size() && vertical < scope_vertical_factors.size();
}

namespace scope_csv_detail {

// Coefficients of the nominal Scope.exe export formula and its inverse.
inline constexpr double ADC_ZERO_OFFSET_CODES = 2048.0;
inline constexpr double ADC_SPAN_V = 3.3;
inline constexpr double ADC_MAX_CODE = 4095.0;
inline constexpr double ADC_MIDPOINT_V = 1.65;
inline constexpr double VERTICAL_SCALE_NUMERATOR = 10.0;

} // namespace scope_csv_detail

// Nominal conversion used by Scope.exe 1.0.30 when exporting a signed sample
// (0x00442E00). The probe factor determines the resulting physical unit.
[[nodiscard]] inline std::optional<float> scope_export_raw_to_physical(
    std::int16_t sample, unsigned probe, unsigned vertical) noexcept {
    if (!valid_scope_csv_scale(probe, vertical)) {
        return std::nullopt;
    }
    using namespace scope_csv_detail;
    const double adc_voltage = (static_cast<double>(sample) + ADC_ZERO_OFFSET_CODES) * ADC_SPAN_V / ADC_MAX_CODE;
    return static_cast<float>((adc_voltage - ADC_MIDPOINT_V) * VERTICAL_SCALE_NUMERATOR /
                              scope_vertical_factors[vertical] * scope_probe_factors[probe]);
}

[[nodiscard]] inline bool scope_csv_sample_representable(double sample, unsigned probe, unsigned vertical) noexcept {
    if (!valid_scope_csv_scale(probe, vertical)) {
        return false;
    }
    using namespace scope_csv_detail;
    const double code = std::trunc((sample / scope_probe_factors[probe] * scope_vertical_factors[vertical] /
                                    VERTICAL_SCALE_NUMERATOR + ADC_MIDPOINT_V) * ADC_MAX_CODE /
                                    ADC_SPAN_V - ADC_ZERO_OFFSET_CODES);
    return code >= std::numeric_limits<int16_t>::min() && code <= std::numeric_limits<int16_t>::max();
}

// The optional stream must be staged by the caller until parsing has succeeded.
[[nodiscard]] inline std::expected<ScopeCsvCapture, ScopeCsvError> parse_scope_csv(
    std::istream& input, std::ostream* compatible_output = nullptr) {
    const auto parse = [](std::string_view text, auto &value) {
        if (text.empty()) {
            return false;
        }
        const auto last = text.data() + text.size();
        const auto result = std::from_chars(text.data(), last, value);
        return result.ec == std::errc{} && result.ptr == last;
    };
    std::string line;
    const auto next_line = [&] {
        if (!std::getline(input, line)) {
            return false;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return true;
    };
    const auto header = [&](std::string_view label, auto& value) {
        return next_line() && line.starts_with(label) &&
               parse(std::string_view(line).substr(label.size()), value);
    };
    const auto write_line = [&](std::string_view value) {
        if (compatible_output) {
            *compatible_output << value << "\r\n";
        }
    };

    ScopeCsvCapture capture;
    std::size_t count{};
    if (!header("#CLOCK=", capture.clock_setting_seconds) ||
        !std::isfinite(capture.clock_setting_seconds) ||
        capture.clock_setting_seconds <= 0) {
        return std::unexpected(ScopeCsvError::InvalidHeader);
    }
    if (compatible_output &&
        !valid_scope_csv_clock(capture.clock_setting_seconds)) {
        return std::unexpected(ScopeCsvError::IncompatibleClock);
    }
    write_line(line);
    if (!header("#SIZE=", count) || count == 0) {
        return std::unexpected(ScopeCsvError::InvalidHeader);
    }
    if (compatible_output && count < 2) {
        return std::unexpected(ScopeCsvError::TooFewSamples);
    }
    write_line(line);

    const auto layout_field = [&](std::string_view label, unsigned &value,
                                  std::string &field) {
        if (!next_line()) {
            return false;
        }
        const std::string_view row(line);
        const auto separator = row.find(',');
        const auto metadata = separator == row.npos ? row : row.substr(separator + 1);
        if (!metadata.starts_with(label) ||
            !parse(metadata.substr(label.size()), value)) {
            return false;
        }
        if (separator != row.npos) {
            float sample{};
            if (!parse(row.substr(0, separator), sample) ||
                !std::isfinite(sample)) {
                return false;
            }
            capture.samples.push_back(sample);
        }
        field = metadata;
        return true;
    };
    std::string probe, volt_div;
    if (!layout_field("#PROBE=", capture.probe_index, probe)) {
        return std::unexpected(ScopeCsvError::InvalidHeader);
    }
    const bool hybrid = !capture.samples.empty();
    if (hybrid) {
        write_line(line);
    }
    const auto compatible_sample = [&](std::string_view token) {
        if (!compatible_output) {
            return true;
        }
        double sample{};
        return parse(token, sample) &&
            scope_csv_sample_representable(sample, capture.probe_index, capture.volt_div_index);
    };
    const std::string first_hybrid_sample = compatible_output && hybrid ? line.substr(0, line.find(',')) : "";
    if (!layout_field("#VOLTDIV=", capture.volt_div_index, volt_div) ||
        capture.samples.size() != (hybrid ? 2U : 0U)) {
        return std::unexpected(ScopeCsvError::InvalidHeader);
    }
    if (hybrid) {
        if (count < 2) {
            return std::unexpected(ScopeCsvError::TooFewSamples);
        }
        if (!compatible_sample(first_hybrid_sample) ||
            !compatible_sample(
                std::string_view(line).substr(0, line.find(',')))) {
            return std::unexpected(ScopeCsvError::IncompatibleScale);
        }
        write_line(line);
    }

    while (next_line()) {
        if (capture.samples.size() == count) {
            return std::unexpected(ScopeCsvError::SampleCountMismatch);
        }
        const auto delimiter = line.find(',');
        float sample{};
        if (delimiter == std::string::npos ||
            !parse(std::string_view(line).substr(0, delimiter), sample) ||
            !std::isfinite(sample)) {
            return std::unexpected(ScopeCsvError::InvalidSample);
        }
        if (!compatible_sample(std::string_view(line).substr(0, delimiter))) {
            return std::unexpected(ScopeCsvError::IncompatibleScale);
        }
        if (compatible_output && capture.samples.size() < 2) {
            // Scope 1.0.30 also reads these two positional metadata lines as samples.
            *compatible_output << std::string_view(line).substr(0, delimiter) << ','
                               << (capture.samples.empty() ? probe : volt_div) << "\r\n";
        } else {
            write_line(line);
        }
        capture.samples.push_back(sample);
    }
    if (input.bad()) {
        return std::unexpected(ScopeCsvError::ReadFailed);
    }
    if (capture.samples.size() != count) {
        return std::unexpected(ScopeCsvError::SampleCountMismatch);
    }
    return capture;
}

[[nodiscard]] inline std::expected<ScopeCsvCapture, ScopeCsvError> read_scope_csv(
    const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return std::unexpected(ScopeCsvError::OpenFailed);
    }
    return parse_scope_csv(input);
}

} // namespace hantek::storage
