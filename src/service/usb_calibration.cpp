#include "hantek/service/usb_calibration.hpp"

#include "hantek/core/staged_output.hpp"
#include "vendor/json11/json11.hpp"

#include <fstream>
#ifndef _WIN32
#include <cstdio>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hantek::service {
namespace {
using Calibration = calibration::UsbProfile;
using json11::Json;

std::expected<std::string, std::string> read_profile_text(const std::filesystem::path& file) {
    constexpr size_t MAX_PROFILE_BYTES = 32768;
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) {
        return std::unexpected("O perfil USB deve ser um arquivo regular acessível.");
    }
    std::string contents(MAX_PROFILE_BYTES + 1, '\0');
#ifdef _WIN32
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        return std::unexpected("Não foi possível abrir o perfil USB.");
    }
    input.read(contents.data(), static_cast<std::streamsize>(contents.size()));
    const auto bytes = static_cast<size_t>(input.gcount());
    const bool failed = input.bad();
#else
    // A file can be replaced between checking its type and opening it.
    const int descriptor = ::open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (descriptor < 0) {
        return std::unexpected("Não foi possível abrir o perfil USB.");
    }
    struct stat status{};
    if (::fstat(descriptor, &status) != 0 || !S_ISREG(status.st_mode)) {
        ::close(descriptor);
        return std::unexpected("O perfil USB deve ser um arquivo regular acessível.");
    }
    const auto close = [](std::FILE* stream) { std::fclose(stream); };
    std::unique_ptr<std::FILE, decltype(close)> input(::fdopen(descriptor, "rb"), close);
    if (!input) {
        ::close(descriptor);
        return std::unexpected("Não foi possível abrir o perfil USB.");
    }
    const auto bytes = std::fread(contents.data(), 1, contents.size(), input.get());
    const bool failed = std::ferror(input.get()) != 0;
#endif
    if (failed || bytes > MAX_PROFILE_BYTES) {
        return std::unexpected("Leitura ou tamanho inválido do perfil USB.");
    }
    contents.resize(bytes);
    return contents;
}

bool read_matrix(const Json& json, std::array<Calibration::RangeValues, 3>& matrix, float low, float high) {
    const auto& ranges = json.array_items();
    if (ranges.size() != matrix.size()) {
        return false;
    }
    for (size_t range = 0; range < ranges.size(); ++range) {
        const auto& channels = ranges[range].array_items();
        if (channels.size() != matrix[range].size()) {
            return false;
        }
        for (size_t channel = 0; channel < channels.size(); ++channel) {
            const auto& entry = channels[channel];
            const double value = entry.number_value();
            if (!entry.is_number() || !(value >= low && value <= high)) {
                return false;
            }
            matrix[range][channel] = static_cast<float>(value);
        }
    }
    return true;
}

Json encode_matrix(const std::array<Calibration::RangeValues, 3>& matrix) {
    Json::array ranges;
    for (const auto& row : matrix) {
        Json::array channels;
        for (const auto value : row) {
            channels.emplace_back(static_cast<double>(value));
        }
        ranges.emplace_back(std::move(channels));
    }
    return ranges;
}
bool read_curves(const Json& json, Calibration& profile) {
    const auto& ranges = json.array_items();
    if (ranges.size() != profile.curves.size()) {
        return false;
    }
    for (size_t range = 0; range < ranges.size(); ++range) {
        const auto& channels = ranges[range].array_items();
        if (channels.size() != profile.curves[range].size()) {
            return false;
        }
        for (size_t channel = 0; channel < channels.size(); ++channel) {
            auto& curve = profile.curves[range][channel];
            const auto& points = channels[channel].array_items();
            if (!channels[channel].is_array() || points.size() > curve.capacity) {
                return false;
            }
            for (const auto& point : points) {
                const auto& pair = point.array_items();
                if (pair.size() != 2 || !pair[0].is_number() || !pair[1].is_number()) {
                    return false;
                }
                curve.points[curve.size++] = {static_cast<float>(pair[0].number_value()),
                                               static_cast<float>(pair[1].number_value())};
            }
            if (!curve.valid() || (curve.complete() &&
                (!std::isfinite(curve.evaluate(-core::MAX_RAW_ADC_CODE)) ||
                 !std::isfinite(curve.evaluate(core::MAX_RAW_ADC_CODE))))) {
                return false;
            }
        }
    }
    return true;
}

Json encode_curves(const Calibration& profile) {
    Json::array ranges;
    for (const auto& row : profile.curves) {
        Json::array channels;
        for (const auto& curve : row) {
            Json::array points;
            for (size_t i = 0; i < curve.size; ++i) {
                const auto& point = curve.points[i];
                points.emplace_back(Json::array{point.counts, point.volts});
            }
            channels.emplace_back(std::move(points));
        }
        ranges.emplace_back(std::move(channels));
    }
    return ranges;
}
} // namespace

std::expected<Calibration, std::string> read_usb_calibration(const std::filesystem::path& file) {
    const auto contents = read_profile_text(file);
    if (!contents) {
        return std::unexpected(contents.error());
    }
    std::string error;
    const auto json = Json::parse(*contents, error);
    Calibration profile;
    profile.device_id = json["device_id"].string_value();
    if (!error.empty() || json["format"].string_value() != "LibreScope1008C USB calibration" ||
        (json["version"] != Json(1) && json["version"] != Json(2)) ||
        (json["version"] == Json(2) && !read_curves(json["curves"], profile)) ||
        !(profile.device_id.starts_with("serial:") || profile.device_id.starts_with("factory:")) ||
        !read_matrix(json["zero"], profile.zero, Calibration::minimum_zero, Calibration::maximum_zero) ||
        !read_matrix(json["gain"], profile.gain, Calibration::minimum_gain, Calibration::maximum_gain)) {
        return std::unexpected("Perfil de calibração USB inválido.");
    }
    if (json["zero_temperature"].is_number() && std::isfinite(json["zero_temperature"].number_value())) {
        profile.zero_temperature = json["zero_temperature"].number_value();
    }
    const auto timestamp = json["zero_timestamp"].number_value();
    if (timestamp >= 0 && timestamp < 1e12) {
        profile.zero_timestamp = static_cast<int64_t>(timestamp);
    }
    return profile;
}

std::expected<void, std::string> write_usb_calibration(const std::filesystem::path& file,
                                                      const Calibration& profile) {
    for (const auto& row : profile.curves) {
        if (!std::ranges::all_of(row, &core::VoltageCurve::valid)) {
            return std::unexpected("Pontos de calibração inválidos.");
        }
    }
    if (profile.device_id.empty()) {
        return std::unexpected("Não foi possível identificar o aparelho.");
    }
    core::StagedOutput staged;
    if (!staged.prepare(file)) {
        return std::unexpected("Não foi possível criar o perfil. Verifique se o destino já existe.");
    }
    const bool has_curves = std::ranges::any_of(profile.curves, [](const auto& row) {
        return std::ranges::any_of(row, [](const auto& curve) { return curve.size != 0; });
    });
    Json::object fields{{"format", "LibreScope1008C USB calibration"}, {"version", has_curves ? 2 : 1},
        {"device_id", profile.device_id}, {"zero", encode_matrix(profile.zero)}, {"gain", encode_matrix(profile.gain)}};
    if (has_curves) {
        fields.emplace("curves", encode_curves(profile));
    }
    if (profile.zero_temperature) {
        fields.emplace("zero_temperature", *profile.zero_temperature);
    }
    if (profile.zero_timestamp) {
        fields.emplace("zero_timestamp", static_cast<double>(profile.zero_timestamp));
    }
    const Json json(std::move(fields));
    std::ofstream output(staged.file(), std::ios::binary);
    output << json.dump() << '\n';
    output.close();
    if (!output || !staged.publish(file)) {
        return std::unexpected("Não foi possível salvar o perfil USB.");
    }
    return {};
}

} // namespace hantek::service
