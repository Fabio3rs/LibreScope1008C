#pragma once
#include <filesystem>

#include <string>
#include <string_view>
#include <vector>
#include <expected>
#include <optional>
#include <cstdint>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::dsp {

struct ReferenceAcquisition {
    float cal_gain;
    float cal_zero;
    float v_per_lsb;
    float cal_offset;
    bool inverted;
    double channel_skew_ns;
};

struct ReferenceTiming {
    core::TimeQuality quality{core::TimeQuality::Unknown};
    // Original host-domain block stamp. Its epoch is unrelated to the REF display axis.
    std::optional<uint64_t> host_timestamp_ns;
    bool gap_before{false};
    std::optional<uint64_t> gap_duration_ns;
};

struct ReferenceTrace {
    static constexpr uint32_t DEFAULT_COLOR_RGBA = 0xFFFFFFFF;

    std::string name{"REF"};
    std::string source_description;
    std::vector<float> samples;
    double sample_rate_hz{0.0};
    core::PhysicalUnit unit{core::PhysicalUnit::Volts};
    core::ChannelStatistics statistics{};

    core::VoltageRange nominal_range{core::VoltageRange::Range_20V};
    float probe_attenuation{1.0F};
    // Descreve a conversão aplicada às amostras físicas durante a aquisição.
    std::optional<ReferenceAcquisition> acquisition;
    std::optional<ReferenceTiming> timing;

    // Parâmetros de apresentação visual (desacoplados dos dados físicos)
    bool visible{true};
    double display_volt_div{1.0};
    double display_offset_volts{0.0};
    uint32_t color_rgba{DEFAULT_COLOR_RGBA}; // Branco opaco

    [[nodiscard]] bool empty() const noexcept { return samples.empty(); }
    [[nodiscard]] size_t size() const noexcept { return samples.size(); }
    [[nodiscard]] double duration_seconds() const noexcept {
        return (sample_rate_hz > 0.0) ? (static_cast<double>(samples.size()) / sample_rate_hz) : 0.0;
    }
};

class ReferenceManager {
public:
    /**
     * @brief Captura um canal de um lote de amostras como nova curva de referência estática
     */
    [[nodiscard]] static ReferenceTrace capture_from_channel(
        int channel_index,
        const core::SampleBatch& batch,
        const core::ChannelTransform& transform,
        std::string_view name = "REF");

    /**
     * @brief Carrega uma curva de referência a partir de um arquivo binário .rfc
     */
    [[nodiscard]] static std::expected<ReferenceTrace, std::string> load_rfc_file(
        const std::filesystem::path& filepath,
        core::VoltageRange fallback_range = core::VoltageRange::Range_20V,
        double fallback_sample_rate = 0.0);

    /**
     * @brief Salva a curva de referência no formato binário .rfc
     */
    [[nodiscard]] static std::expected<void, std::string> save_rfc_file(
        const ReferenceTrace& ref,
        const std::filesystem::path& filepath);

    /**
     * @brief Carrega um canal de um arquivo AMR como curva de referência estática
     */
    [[nodiscard]] static std::expected<ReferenceTrace, std::string> load_from_amr_file(
        const std::filesystem::path& filepath,
        int channel_index,
        double fallback_sample_rate = 0.0);
};

} // namespace hantek::dsp
