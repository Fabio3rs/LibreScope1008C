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

namespace hantek::storage {

struct ScopeCsvCapture {
    double clock_setting_seconds{};
    unsigned probe_index{};
    unsigned volt_div_index{};
    std::vector<float> samples;
};

enum class ScopeCsvError { OpenFailed, InvalidHeader, InvalidSample, SampleCountMismatch, ReadFailed };

[[nodiscard]] inline std::expected<ScopeCsvCapture, ScopeCsvError> read_scope_csv(
    const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::unexpected(ScopeCsvError::OpenFailed);

    const auto parse = [](std::string_view text, auto& value) {
        if (text.empty()) return false;
        const auto last = text.data() + text.size();
        const auto result = std::from_chars(text.data(), last, value);
        return result.ec == std::errc{} && result.ptr == last;
    };
    std::string line;
    const auto next_line = [&] {
        if (!std::getline(input, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };
    const auto header = [&](std::string_view label, auto& value) {
        return next_line() && line.starts_with(label) &&
               parse(std::string_view(line).substr(label.size()), value);
    };

    ScopeCsvCapture capture;
    std::size_t count{};
    if (!header("#CLOCK=", capture.clock_setting_seconds) ||
        !std::isfinite(capture.clock_setting_seconds) || capture.clock_setting_seconds <= 0 ||
        !header("#SIZE=", count) || count == 0 ||
        !header("#PROBE=", capture.probe_index) ||
        !header("#VOLTDIV=", capture.volt_div_index))
        return std::unexpected(ScopeCsvError::InvalidHeader);

    while (next_line()) {
        if (capture.samples.size() == count) return std::unexpected(ScopeCsvError::SampleCountMismatch);
        const auto delimiter = line.find(',');
        float sample{};
        if (delimiter == std::string::npos || !parse(std::string_view(line).substr(0, delimiter), sample) ||
            !std::isfinite(sample))
            return std::unexpected(ScopeCsvError::InvalidSample);
        capture.samples.push_back(sample);
    }
    if (input.bad()) return std::unexpected(ScopeCsvError::ReadFailed);
    if (capture.samples.size() != count) return std::unexpected(ScopeCsvError::SampleCountMismatch);
    return capture;
}

} // namespace hantek::storage
