#pragma once

#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_reader.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hantek::experimental {

// Bound the header reads performed by the experimental LSREC tools.
inline constexpr int MAX_EMBEDDED_LSREC_HEADER_BYTES = 4096;
inline constexpr size_t EMBEDDED_LSREC_CURVE_BYTES = sizeof(recording::CaptureCurves) + sizeof(uint32_t);

struct DistributionStats {
    double min{0.0};
    double p50{0.0};
    double p95{0.0};
    double p99{0.0};
    double max{0.0};
    double mean{0.0};
};

struct LsrecFileCharacterization {
    std::string path;
    uint64_t file_size_bytes{0};
    uint32_t format_version{0};
    recording::SampleStorageFormat storage_format{recording::SampleStorageFormat::Float32_Volts};
    uint8_t channel_mask{0};
    uint8_t channel_count{0};
    double nominal_aggregate_hz{0.0};
    double nominal_channel_hz{0.0};
    recording::CaptureIntegrityStatus integrity_status{recording::CaptureIntegrityStatus::Corrupted};
    uint64_t total_blocks{0};
    uint64_t total_samples_per_channel{0};
    uint64_t total_trailing_adc_words{0};
    uint64_t file_header_bytes{0};
    uint64_t block_header_bytes{0};
    uint64_t trailer_bytes{0};
    uint64_t payload_bytes{0};
    double metadata_overhead_percent{0.0};
    double duration_by_timestamps_s{0.0};
    double duration_by_nominal_rate_s{0.0};
    double effective_block_rate_hz{0.0};
    double effective_write_bytes_per_sec{0.0};
    double effective_sample_rate_per_channel_hz{0.0};
    DistributionStats points_per_block;
    DistributionStats payload_bytes_per_block;
    DistributionStats inter_block_ms;
    bool has_completion_trailer{false};
    bool has_terminal_gap{false};
};

[[nodiscard]] std::optional<LsrecFileCharacterization> characterize_lsrec_file(
    const std::filesystem::path& path);

enum class SyntheticSignalKind : uint8_t {
    Constant = 0,
    Sine = 1,
    Square = 2,
    Ramp = 3,
    Pwm = 4,
    Ignition = 5,
    CkpCmp = 6,
    Transients = 7,
    DcNoise = 8,
    RandomNoise = 9,
    UniformAdc12 = 10,
    MixedChannels = 11,
};

enum class SyntheticCadence : uint8_t {
    RollSmall = 0,     // 2..3 samples/ch per block (~44-90 blocks/s)
    TriggeredMedium = 1, // 500 samples/ch per block
    TriggeredFull = 2,   // 4000 samples/ch per block (1000 for 4ch, 500 for 8ch)
};

[[nodiscard]] constexpr std::string_view to_string(SyntheticSignalKind kind) noexcept {
    switch (kind) {
    case SyntheticSignalKind::Constant: return "constant";
    case SyntheticSignalKind::Sine: return "sine";
    case SyntheticSignalKind::Square: return "square";
    case SyntheticSignalKind::Ramp: return "ramp";
    case SyntheticSignalKind::Pwm: return "pwm";
    case SyntheticSignalKind::Ignition: return "ignition";
    case SyntheticSignalKind::CkpCmp: return "ckp_cmp";
    case SyntheticSignalKind::Transients: return "transients";
    case SyntheticSignalKind::DcNoise: return "dc_noise";
    case SyntheticSignalKind::RandomNoise: return "random_noise";
    case SyntheticSignalKind::UniformAdc12: return "uniform_adc12";
    case SyntheticSignalKind::MixedChannels: return "mixed_channels";
    }
    return "unknown";
}

struct SyntheticCorpusSpec {
    static constexpr auto DEFAULT_CHANNEL_MASK = 0x0F;
    static constexpr double DEFAULT_CHANNEL_RATE_HZ = 200'000.0;
    static constexpr int DEFAULT_BLOCKS = 200;
    static constexpr auto DEFAULT_SEED = 0x4C535245433031ULL;

    SyntheticSignalKind signal{SyntheticSignalKind::MixedChannels};
    SyntheticCadence cadence{SyntheticCadence::TriggeredMedium};
    recording::SampleStorageFormat format{recording::SampleStorageFormat::RawAdc12_Int16};
    uint8_t channel_mask{DEFAULT_CHANNEL_MASK};
    double channel_rate_hz{DEFAULT_CHANNEL_RATE_HZ};
    size_t total_blocks{DEFAULT_BLOCKS};
    size_t points_per_channel_override{0}; // 0 = auto from cadence
    uint64_t seed{DEFAULT_SEED};
    bool include_trailing_adc_words{false};
};

[[nodiscard]] bool generate_synthetic_lsrec(
    const std::filesystem::path& output_path,
    const SyntheticCorpusSpec& spec);

// Generates deterministic planar samples in memory without disk I/O.
void generate_synthetic_samples_raw16(
    SyntheticSignalKind signal,
    uint8_t channel_count,
    size_t points_per_channel,
    uint64_t sample_offset,
    uint64_t seed,
    std::vector<uint16_t>& out_planar);

void generate_synthetic_samples_float32(
    SyntheticSignalKind signal,
    uint8_t channel_count,
    size_t points_per_channel,
    uint64_t sample_offset,
    uint64_t seed,
    std::vector<float>& out_planar);

struct RawLsrecBlock {
    recording::BlockHeader header{};
    std::vector<uint8_t> payload;
};

struct RawLsrecHeaderInfo {
    recording::CaptureFileHeader fixed{};
    std::optional<recording::CaptureTransformExtension> transforms;
    std::optional<recording::CaptureSegmentIdentity> identity;
    std::vector<uint8_t> raw_header_bytes;

    // Use only when the embedded LSREC has a transform extension.
    [[nodiscard]] core::ChannelTransform calibrated_transform(size_t channel) const noexcept {
        auto transform = transforms->channels[channel].to_transform();
        transform.voltage_curve = transforms->curves[channel];
        return transform;
    }
};

// The buffer may contain payload bytes after the embedded header.
[[nodiscard]] bool parse_lsrec_raw_header(std::span<const uint8_t> bytes, RawLsrecHeaderInfo& out);
[[nodiscard]] bool read_lsrec_raw_header(std::istream& input, RawLsrecHeaderInfo& out);

// Streaming raw-block visitor over any LSREC file (bounded RAM).
[[nodiscard]] bool stream_lsrec_raw_blocks(
    const std::filesystem::path& path,
    RawLsrecHeaderInfo& out_header,
    const std::function<bool(const recording::BlockHeader&, std::span<const uint8_t>)>& on_block,
    std::vector<uint8_t>* out_trailer_bytes = nullptr);

[[nodiscard]] DistributionStats compute_distribution(std::vector<double>& values);

} // namespace hantek::experimental
