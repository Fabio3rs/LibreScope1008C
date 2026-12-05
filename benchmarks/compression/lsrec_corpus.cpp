#include "benchmarks/compression/lsrec_corpus.hpp"
#include "hantek/recording/capture_writer.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <numeric>
#include <random>

namespace hantek::experimental {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;
constexpr double NANOSECONDS_PER_MILLISECOND = 1e6;
constexpr double NANOSECONDS_PER_SECOND = 1e9;
constexpr auto CHANNEL_SEED_MULTIPLIER = 0xD6E8FEB86659FD93ULL;
constexpr auto SAMPLE_SEED_MULTIPLIER = 0xA0761D6478BD642FULL;
constexpr float SYNTHETIC_ADC_ZERO_CODE = 2048.0F;
constexpr float SYNTHETIC_VOLTS_PER_LSB = 0.010F;

uint64_t splitmix64(uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

double uniform01(uint64_t& state) noexcept {
    constexpr int DISCARDED_LOW_BITS = 11;
    constexpr double BINARY64_SIGNIFICAND_STATES = 9007199254740992.0; // 2^53
    state = splitmix64(state);
    return static_cast<double>(state >> DISCARDED_LOW_BITS) * (1.0 / BINARY64_SIGNIFICAND_STATES);
}

double gaussian_approx(uint64_t& state) noexcept {
    // Sum of 6 uniforms centered at 0, variance = 0.5 -> scale by sqrt(2) for N(0,1)
    constexpr int UNIFORM_DRAWS = 6;
    constexpr double SUM_MEAN = 0.5 * UNIFORM_DRAWS;
    constexpr double STANDARD_DEVIATION_SCALE = 1.4142135623730951;
    double sum = 0.0;
    for (int i = 0; i < UNIFORM_DRAWS; ++i) {
        sum += uniform01(state);
    }
    return (sum - SUM_MEAN) * STANDARD_DEVIATION_SCALE;
}

float eval_synthetic_volts(
    SyntheticSignalKind kind,
    uint8_t channel_idx,
    uint64_t global_idx,
    uint64_t seed) noexcept {
    constexpr double WAVEFORM_REFERENCE_RATE_HZ = 200'000.0;
    const double t = static_cast<double>(global_idx) / WAVEFORM_REFERENCE_RATE_HZ;
    uint64_t rng = seed ^ (static_cast<uint64_t>(channel_idx) * CHANNEL_SEED_MULTIPLIER) ^
                   (global_idx * SAMPLE_SEED_MULTIPLIER);

    const auto effective_kind = [&]() -> SyntheticSignalKind {
        if (kind != SyntheticSignalKind::MixedChannels) {
            return kind;
        }
        constexpr int MIXED_SIGNAL_COUNT = 8;
        switch (channel_idx % MIXED_SIGNAL_COUNT) {
        case 0:
            return SyntheticSignalKind::Square;
        case 1:
            return SyntheticSignalKind::Sine;
        case 2:
            return SyntheticSignalKind::Ignition;
        case 3:
            return SyntheticSignalKind::CkpCmp;
        case 4:
            return SyntheticSignalKind::Pwm;
        case 5:
            return SyntheticSignalKind::DcNoise;
        case 6:
            return SyntheticSignalKind::Constant;
        default:
            return SyntheticSignalKind::Transients;
        }
    }();

    switch (effective_kind) {
    case SyntheticSignalKind::Constant: {
        constexpr float ODD_CHANNEL_LEVEL_V = 3.30F;
        return (channel_idx % 2 == 0) ? 0.0F : ODD_CHANNEL_LEVEL_V;
    }

    case SyntheticSignalKind::Sine: {
        constexpr double PEAK_V = 5.0;
        const double freq = 1000.0 * (1.0 + 0.25 * channel_idx);
        return static_cast<float>(PEAK_V * std::sin(kTwoPi * freq * t));
    }

    case SyntheticSignalKind::Square: {
        constexpr double NOISE_STDDEV_V = 0.01;
        const double phase = std::fmod(t * 1000.0 + 0.1 * channel_idx, 1.0);
        const float level = (phase < 0.5) ? 2.05F : -0.15F;
        return level + static_cast<float>(NOISE_STDDEV_V * gaussian_approx(rng));
    }

    case SyntheticSignalKind::Ramp: {
        constexpr double MIN_LEVEL_V = -5.0;
        constexpr double VOLTAGE_SPAN_V = 10.0;
        const double phase = std::fmod(t * 500.0 + 0.15 * channel_idx, 1.0);
        return static_cast<float>(MIN_LEVEL_V + VOLTAGE_SPAN_V * phase);
    }

    case SyntheticSignalKind::Pwm: {
        constexpr float HIGH_LEVEL_V = 5.0F;
        const double duty = 0.20 + 0.60 * (0.5 + 0.5 * std::sin(kTwoPi * 20.0 * t));
        const double phase = std::fmod(t * 2500.0, 1.0);
        return (phase < duty) ? HIGH_LEVEL_V : 0.0F;
    }

    case SyntheticSignalKind::Ignition: {
        // Periodic automotive ignition waveform: baseline 0 V, dwell -1.5 V, KV spike +16 V + damped ringdown
        constexpr uint64_t IGNITION_PERIOD_SAMPLES = 2000;
        constexpr int IGNITION_CHANNEL_DELAY_SAMPLES = 250;
        constexpr int DWELL_START_SAMPLE = 400;
        constexpr int SPARK_START_SAMPLE = 900;
        constexpr int RINGDOWN_START_SAMPLE = 915;
        constexpr int RINGDOWN_END_SAMPLE = 1200;
        constexpr double BASELINE_NOISE_STDDEV_V = 0.02;
        constexpr double DWELL_LEVEL_V = -1.5;
        constexpr double DWELL_NOISE_STDDEV_V = 0.03;
        constexpr double SPARK_PEAK_V = 16.0;
        constexpr double SPARK_PHASE_RADIANS = 3.14159265;
        constexpr double RINGDOWN_INITIAL_AMPLITUDE_V = 2.5;
        constexpr double RINGDOWN_DECAY_SAMPLES = 60.0;
        constexpr double RINGDOWN_RADIANS_PER_SAMPLE = 0.45;
        constexpr double RINGDOWN_OFFSET_V = 0.5;
        const uint64_t pos = (global_idx + channel_idx * IGNITION_CHANNEL_DELAY_SAMPLES) %
                             IGNITION_PERIOD_SAMPLES;
        if (pos < DWELL_START_SAMPLE) {
            return static_cast<float>(BASELINE_NOISE_STDDEV_V * gaussian_approx(rng));
        }
        if (pos < SPARK_START_SAMPLE) {
            return static_cast<float>(DWELL_LEVEL_V + DWELL_NOISE_STDDEV_V * gaussian_approx(rng));
        }
        if (pos < RINGDOWN_START_SAMPLE) {
            const double spark_samples = static_cast<double>(RINGDOWN_START_SAMPLE - SPARK_START_SAMPLE);
            const double x = static_cast<double>(pos - SPARK_START_SAMPLE) / spark_samples;
            return static_cast<float>(SPARK_PEAK_V * std::sin(SPARK_PHASE_RADIANS * x));
        }
        if (pos < RINGDOWN_END_SAMPLE) {
            const double dt = static_cast<double>(pos - RINGDOWN_START_SAMPLE);
            return static_cast<float>(RINGDOWN_INITIAL_AMPLITUDE_V * std::exp(-dt / RINGDOWN_DECAY_SAMPLES) *
                                      std::cos(dt * RINGDOWN_RADIANS_PER_SAMPLE) + RINGDOWN_OFFSET_V);
        }
        return static_cast<float>(BASELINE_NOISE_STDDEV_V * gaussian_approx(rng));
    }

    case SyntheticSignalKind::CkpCmp: {
        if (channel_idx % 2 == 0) {
            // 60-2 CKP reluctance/Hall waveform
            constexpr uint64_t SAMPLES_PER_TOOTH = 30;
            constexpr int TOOTH_POSITIONS_PER_REV = 60;
            constexpr int POPULATED_TEETH = 58;
            constexpr double TOOTH_PEAK_V = 4.5;
            constexpr uint64_t cycle = TOOTH_POSITIONS_PER_REV * SAMPLES_PER_TOOTH;
            const uint64_t pos = global_idx % cycle;
            const uint64_t tooth = pos / SAMPLES_PER_TOOTH;
            if (tooth >= POPULATED_TEETH) {
                return 0.0F;
            }
            const double ph = static_cast<double>(pos % SAMPLES_PER_TOOTH) / SAMPLES_PER_TOOTH;
            return static_cast<float>(TOOTH_PEAK_V * std::sin(kTwoPi * ph));
        } else {
            // CMP Hall pulse once per 2 revolutions (120 teeth)
            constexpr int CMP_PERIOD_SAMPLES = 120 * 30;
            constexpr int CMP_PULSE_START_SAMPLE = 300;
            constexpr int CMP_PULSE_END_SAMPLE = 750;
            constexpr float CMP_HIGH_LEVEL_V = 5.0F;
            const uint64_t pos = global_idx % CMP_PERIOD_SAMPLES;
            return (pos >= CMP_PULSE_START_SAMPLE && pos < CMP_PULSE_END_SAMPLE) ? CMP_HIGH_LEVEL_V : 0.0F;
        }
    }

    case SyntheticSignalKind::Transients: {
        constexpr int TRANSIENT_PERIOD_SAMPLES = 1024;
        constexpr int TRANSIENT_DURATION_SAMPLES = 6;
        constexpr double BASELINE_PEAK_V = 1.2;
        constexpr double BASELINE_HZ = 350.0;
        constexpr double TRANSIENT_PEAK_V = 12.0;
        constexpr double TRANSIENT_DECAY_PER_SAMPLE = 0.5;
        constexpr double NOISE_STDDEV_V = 0.02;
        double v = BASELINE_PEAK_V * std::sin(kTwoPi * BASELINE_HZ * t);
        const uint64_t offset = global_idx % TRANSIENT_PERIOD_SAMPLES;
        if (offset < TRANSIENT_DURATION_SAMPLES) {
            v += TRANSIENT_PEAK_V * std::exp(-static_cast<double>(offset) * TRANSIENT_DECAY_PER_SAMPLE);
        }
        return static_cast<float>(v + NOISE_STDDEV_V * gaussian_approx(rng));
    }

    case SyntheticSignalKind::DcNoise: {
        constexpr double DC_LEVEL_V = 1.25;
        constexpr double NOISE_STDDEV_V = 0.03;
        return static_cast<float>(DC_LEVEL_V + NOISE_STDDEV_V * gaussian_approx(rng));
    }

    case SyntheticSignalKind::RandomNoise: {
        constexpr double PEAK_V = 18.0;
        return static_cast<float>((uniform01(rng) * 2.0 - 1.0) * PEAK_V);
    }

    case SyntheticSignalKind::UniformAdc12: {
        const uint64_t code = splitmix64(rng) & 0x0FFFU;
        return (static_cast<float>(code) - SYNTHETIC_ADC_ZERO_CODE) * SYNTHETIC_VOLTS_PER_LSB;
    }

    case SyntheticSignalKind::MixedChannels:
        return 0.0F;
    }
    return 0.0F;
}

uint16_t eval_synthetic_raw16(
    SyntheticSignalKind kind,
    uint8_t channel_idx,
    uint64_t global_idx,
    uint64_t seed) noexcept {
    if (kind == SyntheticSignalKind::UniformAdc12) {
        uint64_t rng = seed ^ (static_cast<uint64_t>(channel_idx) * CHANNEL_SEED_MULTIPLIER) ^
                       (global_idx * SAMPLE_SEED_MULTIPLIER);
        return static_cast<uint16_t>(splitmix64(rng) & 0x0FFFU);
    }
    if (kind == SyntheticSignalKind::RandomNoise) {
        uint64_t rng = seed ^ (static_cast<uint64_t>(channel_idx) * 0x9E3779B97F4A7C15ULL) ^
                       (global_idx * 0xBF58476D1CE4E5B9ULL);
        constexpr auto ADC_CODE_COUNT = 4096ULL;
        return static_cast<uint16_t>(splitmix64(rng) % ADC_CODE_COUNT);
    }
    const float volts = eval_synthetic_volts(kind, channel_idx, global_idx, seed);
    const float code = std::clamp(SYNTHETIC_ADC_ZERO_CODE + volts / SYNTHETIC_VOLTS_PER_LSB,
                                  0.0F, static_cast<float>(core::MAX_RAW_ADC_CODE));
    return static_cast<uint16_t>(std::lround(code));
}

} // namespace

DistributionStats compute_distribution(std::vector<double>& values) {
    if (values.empty()) {
        return {};
    }
    std::ranges::sort(values);
    const double sum = std::accumulate(values.begin(), values.end(), 0.0);
    auto pct = [&](double f) {
        const size_t idx = std::min(values.size() - 1, static_cast<size_t>(std::ceil(f * values.size())) - 1);
        return values[idx];
    };
    return DistributionStats{
        .min = values.front(),
        .p50 = values[values.size() / 2],
        .p95 = pct(0.95),
        .p99 = pct(0.99),
        .max = values.back(),
        .mean = sum / static_cast<double>(values.size()),
    };
}

std::optional<LsrecFileCharacterization> characterize_lsrec_file(const std::filesystem::path& path) {
    std::error_code ec;
    const uint64_t file_size = std::filesystem::file_size(path, ec);
    if (ec) {
        return std::nullopt;
    }

    recording::CaptureReader reader(recording::CaptureReader::sequential_buffer_bytes);
    if (!reader.open(path)) {
        return std::nullopt;
    }
    const auto audit = reader.audit_integrity();

    LsrecFileCharacterization info;
    info.path = path.string();
    info.file_size_bytes = file_size;
    info.format_version = reader.header().version;
    info.storage_format = static_cast<recording::SampleStorageFormat>(reader.header().sample_format);
    info.channel_mask = reader.header().active_channels_mask;
    info.channel_count = reader.header().channel_count;
    info.nominal_aggregate_hz = reader.header().sample_rate_hz;
    info.nominal_channel_hz = recording::has_extended_capture_header(info.format_version) &&
                                      (reader.header().reserved_flags & recording::HAS_CHANNEL_RATE)
        ? reader.header().channel_rate_hz
        : reader.header().sample_rate_hz;
    info.integrity_status = audit.status;
    info.file_header_bytes = reader.header().header_size;
    info.has_completion_trailer = audit.has_completion_trailer;
    info.has_terminal_gap = audit.has_terminal_gap;

    RawLsrecHeaderInfo raw_hdr;
    std::vector<double> pts_vec;
    std::vector<double> payload_vec;
    std::vector<double> inter_block_ms_vec;
    std::optional<uint64_t> first_ts;
    std::optional<uint64_t> prev_ts;
    std::optional<uint64_t> last_ts;
    std::vector<uint8_t> trailer_bytes;

    (void)stream_lsrec_raw_blocks(
        path,
        raw_hdr,
        [&](const recording::BlockHeader& bh, std::span<const uint8_t>) {
            ++info.total_blocks;
            info.total_samples_per_channel += bh.points_per_channel;
            info.total_trailing_adc_words += bh.trailing_adc_words;
            info.block_header_bytes += sizeof(recording::BlockHeader);
            info.payload_bytes += bh.payload_bytes;
            pts_vec.push_back(static_cast<double>(bh.points_per_channel));
            payload_vec.push_back(static_cast<double>(bh.payload_bytes));
            if (!first_ts) {
                first_ts = bh.timestamp_ns;
            }
            if (prev_ts && bh.timestamp_ns >= *prev_ts) {
                inter_block_ms_vec.push_back(
                    static_cast<double>(bh.timestamp_ns - *prev_ts) / NANOSECONDS_PER_MILLISECOND);
            }
            prev_ts = bh.timestamp_ns;
            last_ts = bh.timestamp_ns;
            return true;
        },
        &trailer_bytes);

    info.trailer_bytes = trailer_bytes.size();
    const uint64_t metadata_bytes = info.file_header_bytes + info.block_header_bytes + info.trailer_bytes;
    info.metadata_overhead_percent = file_size > 0
        ? (100.0 * static_cast<double>(metadata_bytes) / static_cast<double>(file_size))
        : 0.0;
    info.points_per_block = compute_distribution(pts_vec);
    info.payload_bytes_per_block = compute_distribution(payload_vec);
    info.inter_block_ms = compute_distribution(inter_block_ms_vec);

    if (first_ts && last_ts && *last_ts > *first_ts) {
        info.duration_by_timestamps_s = static_cast<double>(*last_ts - *first_ts) / NANOSECONDS_PER_SECOND;
    }
    if (info.nominal_channel_hz > 0.0) {
        info.duration_by_nominal_rate_s = static_cast<double>(info.total_samples_per_channel) / info.nominal_channel_hz;
    }
    const double span_s = info.duration_by_timestamps_s > 0.0
        ? info.duration_by_timestamps_s
        : info.duration_by_nominal_rate_s;
    if (span_s > 0.0) {
        info.effective_block_rate_hz = static_cast<double>(info.total_blocks) / span_s;
        info.effective_write_bytes_per_sec = static_cast<double>(file_size) / span_s;
        info.effective_sample_rate_per_channel_hz = static_cast<double>(info.total_samples_per_channel) / span_s;
    }
    return info;
}

void generate_synthetic_samples_raw16(
    SyntheticSignalKind signal,
    uint8_t channel_count,
    size_t points_per_channel,
    uint64_t sample_offset,
    uint64_t seed,
    std::vector<uint16_t>& out_planar) {
    out_planar.resize(static_cast<size_t>(channel_count) * points_per_channel);
    for (uint8_t ch = 0; ch < channel_count; ++ch) {
        uint16_t* dst = out_planar.data() + static_cast<size_t>(ch) * points_per_channel;
        for (size_t i = 0; i < points_per_channel; ++i) {
            dst[i] = eval_synthetic_raw16(signal, ch, sample_offset + i, seed);
        }
    }
}

void generate_synthetic_samples_float32(
    SyntheticSignalKind signal,
    uint8_t channel_count,
    size_t points_per_channel,
    uint64_t sample_offset,
    uint64_t seed,
    std::vector<float>& out_planar) {
    out_planar.resize(static_cast<size_t>(channel_count) * points_per_channel);
    for (uint8_t ch = 0; ch < channel_count; ++ch) {
        float* dst = out_planar.data() + static_cast<size_t>(ch) * points_per_channel;
        for (size_t i = 0; i < points_per_channel; ++i) {
            dst[i] = eval_synthetic_volts(signal, ch, sample_offset + i, seed);
        }
    }
}

bool generate_synthetic_lsrec(
    const std::filesystem::path& output_path,
    const SyntheticCorpusSpec& spec) {
    const uint8_t ch_count = std::popcount(spec.channel_mask);
    if (ch_count == 0) {
        return false;
    }

    std::optional<recording::CaptureTransformExtension> transforms;
    if (spec.format == recording::SampleStorageFormat::RawAdc12_Int16) {
        transforms.emplace();
    }
    recording::ChannelRanges ranges{};
    for (size_t ch = 0; ch < ranges.size(); ++ch) {
        if (spec.channel_mask & (1U << ch)) {
            ranges[ch] = 3; // 20V
        }
    }
    const recording::CaptureSegmentIdentity identity{
        .session_uuid = {0x53, 0x59, 0x4E, 0x54, 0x48, 0x01, 0x40, 0x00,
                         0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01},
        .index = 1,
    };

    recording::CaptureWriter writer;
    if (!writer.open(
            output_path,
            spec.channel_rate_hz * ch_count,
            spec.channel_mask,
            spec.format,
            spec.channel_rate_hz,
            0,
            recording::CaptureCreation::Replace,
            ranges,
            false,
            transforms,
            identity)) {
        return false;
    }
    writer.enable_completion_trailer(true);

    size_t pts = spec.points_per_channel_override;
    if (pts == 0) {
        constexpr int ROLL_BASELINE_SAMPLES_PER_CHANNEL = 2;
        constexpr int TRIGGERED_MEDIUM_SAMPLES_PER_CHANNEL = 500;
        constexpr int TRIGGERED_FULL_MIN_SAMPLES_PER_CHANNEL = 500;
        constexpr int TRIGGERED_FULL_TARGET_TOTAL_SAMPLES = 4000;
        switch (spec.cadence) {
        case SyntheticCadence::RollSmall: pts = ROLL_BASELINE_SAMPLES_PER_CHANNEL; break;
        case SyntheticCadence::TriggeredMedium: pts = TRIGGERED_MEDIUM_SAMPLES_PER_CHANNEL; break;
        case SyntheticCadence::TriggeredFull:
            pts = std::max<size_t>(TRIGGERED_FULL_MIN_SAMPLES_PER_CHANNEL,
                                   TRIGGERED_FULL_TARGET_TOTAL_SAMPLES / ch_count);
            break;
        }
    }

    constexpr auto SYNTHETIC_FIRST_TIMESTAMP_NS = 1'700'000'000'000'000'000ULL;
    constexpr int ROLL_EXTRA_SAMPLE_PERIOD_BLOCKS = 3;
    uint64_t sample_offset = 0;
    uint64_t ts_ns = SYNTHETIC_FIRST_TIMESTAMP_NS;
    const uint64_t dt_ns = static_cast<uint64_t>(
        std::max(1.0, NANOSECONDS_PER_SECOND * static_cast<double>(pts) / std::max(1.0, spec.channel_rate_hz)));

    std::vector<uint16_t> raw_planar;
    std::vector<float> float_planar;

    for (size_t b = 0; b < spec.total_blocks; ++b) {
        const size_t block_pts = (spec.cadence == SyntheticCadence::RollSmall &&
                                  spec.points_per_channel_override == 0 &&
                                  (b % ROLL_EXTRA_SAMPLE_PERIOD_BLOCKS == 0))
            ? (pts + 1)
            : pts;

        core::SampleBatch batch{};
        batch.sequence_id = b;
        batch.host_timestamp_ns = ts_ns;
        batch.sample_rate_hz = spec.channel_rate_hz;
        batch.time_quality = core::TimeQuality::HostMonotonic;

        if (spec.format == recording::SampleStorageFormat::RawAdc12_Int16) {
            generate_synthetic_samples_raw16(spec.signal, ch_count, block_pts, sample_offset, spec.seed, raw_planar);
            size_t active_i = 0;
            for (size_t ch = 0; ch < recording::CAPTURE_CHANNEL_SLOTS; ++ch) {
                if (!(spec.channel_mask & (1U << ch))) {
                    continue;
                }
                batch.transforms[ch] = transforms->channels[ch].to_transform();
                batch.raw_channels[ch].assign(
                    raw_planar.data() + active_i * block_pts,
                    raw_planar.data() + (active_i + 1) * block_pts);
                ++active_i;
            }
        } else {
            generate_synthetic_samples_float32(spec.signal, ch_count, block_pts, sample_offset, spec.seed, float_planar);
            size_t active_i = 0;
            for (size_t ch = 0; ch < recording::CAPTURE_CHANNEL_SLOTS; ++ch) {
                if (!(spec.channel_mask & (1U << ch))) {
                    continue;
                }
                batch.channels[ch].assign(
                    float_planar.data() + active_i * block_pts,
                    float_planar.data() + (active_i + 1) * block_pts);
                ++active_i;
            }
        }

        if (spec.include_trailing_adc_words && ch_count >= 2 && (b % 2 == 1)) {
            batch.physical_scan_width = ch_count;
            batch.trailing_adc_words.resize(ch_count - 1);
            for (size_t w = 0; w < batch.trailing_adc_words.size(); ++w) {
                batch.trailing_adc_words[w] = eval_synthetic_raw16(
                    spec.signal, static_cast<uint8_t>(w), sample_offset + block_pts, spec.seed);
            }
        }

        if (!writer.write_batch(batch)) {
            return false;
        }
        sample_offset += block_pts;
        ts_ns += dt_ns;
    }

    return writer.close(false, recording::ClosureReason::Normal, true, false).has_value();
}

bool parse_lsrec_raw_header(std::span<const uint8_t> bytes, RawLsrecHeaderInfo& out) {
    using namespace recording;
    out = {};
    auto& header = out.fixed;
    if (bytes.size() < sizeof(header)) {
        return false;
    }
    std::memcpy(&header, bytes.data(), sizeof(header));
    constexpr std::array signatures{CAPTURE_FILE_MAGIC, CAPTURE_FILE_MAGIC_V2, CAPTURE_FILE_MAGIC_V3,
                                    CAPTURE_FILE_MAGIC_V4, CAPTURE_FILE_MAGIC_V5, CAPTURE_FILE_MAGIC_V6};
    if (header.header_size < sizeof(header) || header.header_size > bytes.size() ||
        header.header_size > MAX_EMBEDDED_LSREC_HEADER_BYTES ||
        header.version < CAPTURE_FORMAT_VERSION || header.version > CAPTURE_FORMAT_VERSION_6 ||
        header.magic != signatures[header.version - CAPTURE_FORMAT_VERSION] ||
        header.header_crc32 != Crc32::calculate(bytes.first(offsetof(CaptureFileHeader, header_crc32))) ||
        header.active_channels_mask == 0 ||
        header.channel_count != std::popcount(header.active_channels_mask)) {
        return false;
    }

    auto extensions = bytes.first(header.header_size).subspan(sizeof(header));
    const bool curves = header.version == CAPTURE_FORMAT_VERSION_6;
    const bool identity = header.version == CAPTURE_FORMAT_VERSION_5 ||
        (curves && extensions.size() == CAPTURE_AFFINE_TRANSFORM_BYTES +
            EMBEDDED_LSREC_CURVE_BYTES + sizeof(CaptureSegmentExtension));
    const bool affine = header.version == CAPTURE_FORMAT_VERSION_4 || curves ||
        (identity && extensions.size() == CAPTURE_AFFINE_TRANSFORM_BYTES + sizeof(CaptureSegmentExtension));
    const size_t expected = (affine ? CAPTURE_AFFINE_TRANSFORM_BYTES : 0) +
        (curves ? EMBEDDED_LSREC_CURVE_BYTES : 0) + (identity ? sizeof(CaptureSegmentExtension) : 0);
    if (extensions.size() != expected) {
        return false;
    }
    if (affine) {
        CaptureTransformExtension transform{};
        std::ranges::copy(extensions.first(CAPTURE_AFFINE_TRANSFORM_BYTES),
                          reinterpret_cast<uint8_t*>(&transform));
        if (header.sample_format != static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16) ||
            transform.crc32 != Crc32::calculate(extensions.first(offsetof(CaptureTransformExtension, crc32))) ||
            !std::ranges::all_of(transform.channels, valid_capture_transform)) {
            return false;
        }
        extensions = extensions.subspan(CAPTURE_AFFINE_TRANSFORM_BYTES);
        if (curves) {
            uint32_t crc{};
            const auto curve_data = extensions.first(sizeof(CaptureCurves));
            std::memcpy(&crc, extensions.data() + curve_data.size(), sizeof(crc));
            std::memcpy(&transform.curves, curve_data.data(), curve_data.size());
            if (crc != Crc32::calculate(curve_data) ||
                !std::ranges::all_of(transform.curves, valid_capture_curve)) {
                return false;
            }
            extensions = extensions.subspan(EMBEDDED_LSREC_CURVE_BYTES);
        }
        out.transforms = transform;
    }
    if (identity) {
        CaptureSegmentExtension segment{};
        std::ranges::copy(extensions, segment.begin());
        out.identity = decode_segment_identity(segment);
        if (!out.identity) {
            return false;
        }
    }
    out.raw_header_bytes.assign(bytes.begin(), bytes.begin() + header.header_size);
    return true;
}

bool read_lsrec_raw_header(std::istream& input, RawLsrecHeaderInfo& out) {
    recording::CaptureFileHeader fixed{};
    if (!input.read(reinterpret_cast<char*>(&fixed), sizeof(fixed)) ||
        fixed.header_size < sizeof(fixed) || fixed.header_size > MAX_EMBEDDED_LSREC_HEADER_BYTES) {
        return false;
    }
    std::vector<uint8_t> bytes(fixed.header_size);
    std::memcpy(bytes.data(), &fixed, sizeof(fixed));
    const auto extension_bytes = static_cast<std::streamsize>(bytes.size() - sizeof(fixed));
    if (!input.read(reinterpret_cast<char*>(bytes.data() + sizeof(fixed)), extension_bytes)) {
        return false;
    }
    return parse_lsrec_raw_header(bytes, out);
}

bool stream_lsrec_raw_blocks(
    const std::filesystem::path& path,
    RawLsrecHeaderInfo& out_header,
    const std::function<bool(const recording::BlockHeader&, std::span<const uint8_t>)>& on_block,
    std::vector<uint8_t>* out_trailer_bytes) {
    out_header = {};
    if (out_trailer_bytes) {
        out_trailer_bytes->clear();
    }

    std::ifstream is(path, std::ios::binary);
    if (!read_lsrec_raw_header(is, out_header)) {
        return false;
    }

    std::vector<uint8_t> payload;
    while (true) {
        recording::BlockHeader bh{};
        is.read(reinterpret_cast<char*>(&bh), sizeof(bh));
        const auto got = is.gcount();
        if (got == 0 && is.eof()) {
            break;
        }

        if (got >= static_cast<std::streamsize>(recording::USB_GAP_TRAILER.size()) &&
            std::memcmp(&bh, recording::USB_GAP_TRAILER.data(), recording::USB_GAP_TRAILER.size()) == 0) {
            if (out_trailer_bytes) {
                out_trailer_bytes->assign(
                    reinterpret_cast<const uint8_t*>(&bh),
                    reinterpret_cast<const uint8_t*>(&bh) + got);
            }
            break;
        }
        if (got >= static_cast<std::streamsize>(recording::CAPTURE_TRAILER_MAGIC.size()) &&
            std::memcmp(&bh, recording::CAPTURE_TRAILER_MAGIC.data(), recording::CAPTURE_TRAILER_MAGIC.size()) == 0) {
            std::vector<uint8_t> tr(sizeof(recording::CaptureCompletionTrailer));
            const size_t copied = std::min({static_cast<size_t>(got), tr.size(), sizeof(bh)});
            std::memcpy(tr.data(), &bh, copied);
            if (copied < tr.size()) {
                is.read(reinterpret_cast<char*>(tr.data() + copied), tr.size() - copied);
                if (is.gcount() !=
                    static_cast<std::streamsize>(tr.size() - copied)) {
                    break;
                }
            }
            if (out_trailer_bytes) {
                *out_trailer_bytes = std::move(tr);
            }
            break;
        }
        if (got != sizeof(bh) || bh.sync_marker != recording::BLOCK_SYNC_MARKER ||
            bh.payload_bytes > recording::MAX_BLOCK_PAYLOAD_BYTES) {
            break;
        }
        payload.resize(bh.payload_bytes);
        if (bh.payload_bytes > 0) {
            is.read(reinterpret_cast<char*>(payload.data()), bh.payload_bytes);
            if (is.gcount() != static_cast<std::streamsize>(bh.payload_bytes)) {
                break;
            }
        }
        if (!on_block(bh, payload)) {
            break;
        }
    }
    return true;
}

} // namespace hantek::experimental
