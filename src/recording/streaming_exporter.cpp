#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/core/amr_layout.hpp"
#include "hantek/core/staged_output.hpp"
#include "hantek/storage/scope_csv.hpp"

#include <fstream>
#include <iomanip>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <array>
#include <charconv>
#include <locale>
#include <optional>
#include <bit>

namespace hantek::recording {

namespace {

constexpr int MIN_EXPORT_CHUNK_SAMPLES = 256;

template <typename Float>
void write_fixed_decimal(std::ostream& os, Float value, int precision) {
    constexpr int FIXED_DECIMAL_BUFFER_BYTES = 128;
    char buffer[FIXED_DECIMAL_BUFFER_BYTES];
    if constexpr (requires { std::to_chars(buffer, buffer + sizeof(buffer), value,
                                           std::chars_format::fixed, precision); }) {
        if (precision >= 0 && precision < static_cast<int>(sizeof(buffer))) {
            const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                              std::chars_format::fixed, precision);
            if (result.ec == std::errc{}) {
                os.write(buffer, result.ptr - buffer);
                return;
            }
        }
    }
    os << std::fixed << std::setprecision(precision) << value;
}

bool legacy_chunk_supported(const std::vector<CaptureWindowSpan>& spans, uint8_t mask,
                            double rate_hz) {
    for (const auto& span : spans) {
        if ((span.channel_mask & mask) != mask ||
            span.sample_rate_hz != rate_hz ||
            span.time_quality == core::TimeQuality::Unknown ||
            span.gap_before) {
            return false;
        }
    }
    return true;
}

} // namespace

StreamingExporter::StreamingExporter() = default;
StreamingExporter::~StreamingExporter() = default;

std::expected<ExportSummary, core::DeviceError> StreamingExporter::export_to_file(
    IndexedCaptureReader& reader,
    const std::filesystem::path& output_path,
    const ExportOptions& options,
    ProgressCallback progress_cb,
    const std::atomic<bool>* cancel_flag
) {
    if (!reader.is_open()) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (cancel_flag && cancel_flag->load()) {
        return std::unexpected(core::DeviceError::OperationCancelled);
    }

    const uint64_t total_in_reader = reader.total_samples_per_channel();
    if (total_in_reader == 0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const uint64_t start = options.start_sample.value_or(0);
    if (start >= total_in_reader) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const uint64_t available = total_in_reader - start;
    const uint64_t count = options.sample_count ? std::min(*options.sample_count, available) : available;
    if (count == 0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const uint8_t effective_mask = reader.channel_mask(start, count) & options.channel_mask;
    if (effective_mask == 0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const auto units = reader.channel_units(start, count, effective_mask);
    if (!units) {
        return std::unexpected(core::DeviceError::NotSupported);
    }
    if (options.format == ExportFileFormat::ScopeCsv &&
        (!options.scope_csv_settings || options.keep_partial_on_error || !std::has_single_bit(effective_mask) ||
         count < 2 || count > static_cast<uint64_t>(std::numeric_limits<int32_t>::max()) ||
         !storage::valid_scope_csv_scale(options.scope_csv_settings->probe_index,
                                         options.scope_csv_settings->volt_div_index) ||
         !storage::valid_scope_csv_clock(options.scope_csv_settings->seconds_per_division))) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    if (options.format != ExportFileFormat::Csv &&
        (std::ranges::any_of(*units, [](auto unit) { return unit != core::PhysicalUnit::Volts; }) ||
         std::ranges::any_of(reader.terminal_gap_offsets(), [start, count](uint64_t offset) {
            return offset > start && offset - start <= count;
        }))) {
        return std::unexpected(core::DeviceError::NotSupported);
    }

    core::StagedOutput staging;
    if (!staging.prepare(output_path)) {
        return std::unexpected(core::DeviceError::IoError);
    }

    auto write = [&]() -> std::expected<ExportSummary, core::DeviceError> {
        switch (options.format) {
        case ExportFileFormat::Csv:
            return export_csv(reader, staging.file(), options, start, count, effective_mask, *units,
                              progress_cb, cancel_flag);
        case ExportFileFormat::LegacyTsv:
            return export_tsv(reader, staging.file(), options, start, count, effective_mask, progress_cb, cancel_flag);
        case ExportFileFormat::Amr:
            return export_amr(reader, staging.file(), options, start, count, effective_mask, progress_cb, cancel_flag);
        case ExportFileFormat::ScopeCsv:
            return export_scope_csv(reader, staging.file(), options, start, count, effective_mask, progress_cb, cancel_flag);
        }
        return std::unexpected(core::DeviceError::NotSupported);
    };
    auto result = write();
    if (result && cancel_flag && cancel_flag->load()) {
        result = std::unexpected(core::DeviceError::OperationCancelled);
    }
    std::error_code error;
    if (result || (options.keep_partial_on_error && std::filesystem::exists(staging.file(), error))) {
        if (!staging.publish(output_path)) {
            return std::unexpected(core::DeviceError::IoError);
        }
    }
    if (result) {
        result->output_path = output_path;
    }
    return result;
}

std::expected<ExportSummary, core::DeviceError> StreamingExporter::export_csv(
    IndexedCaptureReader& reader,
    const std::filesystem::path& output_path,
    const ExportOptions& options,
    uint64_t start_sample,
    uint64_t total_samples,
    uint8_t effective_mask,
    const std::array<core::PhysicalUnit, CAPTURE_CHANNEL_SLOTS>& units,
    ProgressCallback progress_cb,
    const std::atomic<bool>* cancel_flag
) {
    constexpr int CSV_OUTPUT_BUFFER_BYTES = 64 * 1024;
    std::array<char, CSV_OUTPUT_BUFFER_BYTES> output_buffer;
    std::ofstream os;
    os.rdbuf()->pubsetbuf(output_buffer.data(), output_buffer.size());
    os.open(output_path, std::ios::binary | std::ios::trunc);
    if (!os.is_open()) {
        return std::unexpected(core::DeviceError::IoError);
    }
    os.imbue(std::locale::classic());

    auto cleanup_on_abort = [&]() {
        os.close();
        if (!options.keep_partial_on_error) {
            std::error_code ec;
            std::filesystem::remove(output_path, ec);
        }
    };


    // 1. Cabeçalho descritivo com metadados estruturados
    os << "# LibreScope1008C Export\n";
    os << "# Format: CSV RFC 4180\n";
    double current_rate = reader.sample_rate_hz_at(start_sample);
    os << "# InitialSampleRateHz: " << std::fixed << std::setprecision(3) << current_rate << "\n";
    os << "# StartSampleIndex: " << start_sample << '\n';
    os << "# SelectedSamplesPerChannel: " << total_samples << '\n';
    os << "# TimeReference: ";
    switch (options.time_reference) {
        case TimeReference::RelativeSeconds: os << "RelativeSeconds (from selection start, excluding gaps)\n"; break;
        case TimeReference::AbsoluteTimestamp:
            os << "AbsoluteTimestamp (host block stamp + estimated sample offset; clock domain unspecified; may overlap or regress)\n";
            break;
        case TimeReference::SampleIndex: os << "SampleIndex\n"; break;
    }
    const bool all_volts = std::ranges::all_of(units, [](auto unit) {
        return unit == core::PhysicalUnit::Volts;
    });
    os << (all_volts ? "# Units: Volts\n" : "# Units: per channel (see column headers)\n");
    bool gap_at_end = false;
    for (const auto offset : reader.terminal_gap_offsets()) {
        if (offset > start_sample && offset - start_sample <= total_samples) {
            os << "# TerminalGapAtSampleIndex: " << offset << '\n';
            gap_at_end |= offset - start_sample == total_samples;
        }
    }
    os << "# ActiveChannels: ";
    bool first_ch = true;
    for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (effective_mask & (1U << ch)) {
            if (!first_ch) {
                os << ",";
            }
            os << "CH" << (ch + 1);
            first_ch = false;
        }
    }
    os << "\n";

    // 2. Linha com nomes de colunas
    switch (options.time_reference) {
        case TimeReference::RelativeSeconds: os << "Time_s"; break;
        case TimeReference::AbsoluteTimestamp: os << "HostTime_s"; break;
        case TimeReference::SampleIndex: os << "SampleIndex"; break;
    }
    for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (effective_mask & (1U << ch)) {
            os << ",CH" << (ch + 1);
            const auto symbol = core::to_string(units[ch]);
            if (!symbol.empty()) {
                os << '_' << symbol;
            }
        }
    }
    if (options.include_gap_column) {
        os << ",Gap";
    }
    os << "\n";

    const size_t chunk_limit = std::max<size_t>(MIN_EXPORT_CHUNK_SAMPLES, options.chunk_samples);
    uint64_t samples_written = 0;
    // Interior boundaries also appear as gap_before on the following span.
    size_t gaps_recorded = gap_at_end ? 1 : 0;
    long double elapsed = 0;
    bool duration_known = true;
    std::optional<uint64_t> previous_host_time_ns;
    std::optional<core::TimeQuality> previous_source_time_quality;
    uint64_t host_time_regressions = 0;
    std::vector<CaptureWindowSpan> spans;

    while (samples_written < total_samples) {
        if (cancel_flag && cancel_flag->load()) {
            cleanup_on_abort();
            return std::unexpected(core::DeviceError::OperationCancelled);
        }

        const uint64_t current_sample = start_sample + samples_written;
        const uint64_t take = std::min<uint64_t>(chunk_limit, total_samples - samples_written);

        auto batch_res = reader.read_window(current_sample, take, 0, &spans, effective_mask);
        if (!batch_res) {
            cleanup_on_abort();
            return std::unexpected(batch_res.error());
        }

        const auto& batch = *batch_res;

        for (const auto& span : spans) {
            gaps_recorded += span.gap_before;
            if (span.gap_before && !options.include_gap_column) {
                os << "# GapBeforeSampleIndex: " << current_sample + span.window_offset << '\n';
            }
            if (!std::isfinite(span.sample_rate_hz) || span.sample_rate_hz <= 0) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::InvalidParameter);
            }
            if (span.sample_rate_hz != current_rate) {
                current_rate = span.sample_rate_hz;
                os << "# SampleRateHzAtSampleIndex: " << current_sample + span.window_offset << ' ';
                constexpr int SPAN_RATE_DECIMALS = 9;
                write_fixed_decimal(os, current_rate, SPAN_RATE_DECIMALS);
                os << '\n';
            }
            const bool known_timing = span.time_quality != core::TimeQuality::Unknown;
            if (!known_timing && options.time_reference == TimeReference::RelativeSeconds) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::NotSupported);
            }
            duration_known &= known_timing;
            if (options.time_reference == TimeReference::AbsoluteTimestamp &&
                previous_source_time_quality != span.time_quality) {
                os << "# SourceTimeQualityAtSampleIndex: " << current_sample + span.window_offset
                   << ' ' << core::to_string(span.time_quality) << '\n';
                previous_source_time_quality = span.time_quality;
            }
            for (uint64_t offset = 0; offset < span.sample_count; ++offset) {
                const auto i = span.window_offset + offset;
                if (options.time_reference == TimeReference::RelativeSeconds) {
                    const auto t = elapsed + static_cast<long double>(offset) / span.sample_rate_hz;
                    constexpr int RELATIVE_TIME_DECIMALS = 9;
                    write_fixed_decimal(os, t, RELATIVE_TIME_DECIMALS);
                } else if (options.time_reference == TimeReference::AbsoluteTimestamp) {
                    const auto ns = span.estimated_host_time_ns(offset);
                    if (ns) {
                        if (previous_host_time_ns && *ns < *previous_host_time_ns) {
                            ++host_time_regressions;
                            os << "# HostTimeRegressionAtSampleIndex: " << current_sample + i << '\n';
                        }
                        constexpr int NANOSECONDS_PER_SECOND = 1'000'000'000;
                        constexpr int NANOSECOND_DECIMALS = 9;
                        os << *ns / NANOSECONDS_PER_SECOND << '.' << std::setfill('0') << std::setw(NANOSECOND_DECIMALS)
                           << *ns % NANOSECONDS_PER_SECOND << std::setfill(' ');
                    }
                    previous_host_time_ns = ns;
                } else {
                    os << current_sample + i;
                }

                for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
                    if (!(effective_mask & (1U << ch))) {
                        continue;
                    }
                    os << ',';
                    if ((span.channel_mask & (1U << ch)) &&
                        std::isfinite(batch.channels[ch][i])) {
                        write_fixed_decimal(os, batch.channels[ch][i],
                                            options.float_precision);
                    }
                }
                if (options.include_gap_column) {
                    os << ',' << (offset == 0 && span.gap_before ? 1 : 0);
                }
                os << '\n';
            }
            if (known_timing) {
                elapsed += static_cast<long double>(span.sample_count) /
                           span.sample_rate_hz;
            }
        }

        if (!os.good()) {
            cleanup_on_abort();
            return std::unexpected(core::DeviceError::IoError);
        }

        samples_written += take;

        if (progress_cb) {
            ExportProgress prog;
            prog.samples_written = samples_written;
            prog.total_samples = total_samples;
            prog.progress_fraction = static_cast<double>(samples_written) / static_cast<double>(total_samples);
            if (!progress_cb(prog)) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::OperationCancelled);
            }
        }
    }

    os.flush();
    const auto final_pos = os.tellp();
    os.close();

    if (os.fail()) {
        cleanup_on_abort();
        return std::unexpected(core::DeviceError::IoError);
    }

    size_t active_ch_count = 0;
    for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (effective_mask & (1U << ch)) {
            ++active_ch_count;
        }
    }

    ExportSummary summary;
    summary.samples_written_per_channel = samples_written;
    summary.active_channels_count = active_ch_count;
    summary.bytes_written = (final_pos >= 0) ? static_cast<uint64_t>(final_pos) : 0;
    summary.duration_seconds = duration_known ? static_cast<double>(elapsed) : 0.0;
    summary.gaps_recorded = gaps_recorded;
    summary.host_time_regressions = host_time_regressions;
    summary.output_path = output_path;

    return summary;
}

std::expected<ExportSummary, core::DeviceError> StreamingExporter::export_scope_csv(
    IndexedCaptureReader& reader, const std::filesystem::path& output_path,
    const ExportOptions& options, uint64_t start_sample, uint64_t total_samples,
    uint8_t effective_mask, ProgressCallback progress_cb, const std::atomic<bool>* cancel_flag) {
    std::ofstream out(output_path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return std::unexpected(core::DeviceError::IoError);
    }
    out.imbue(std::locale::classic());
    const auto& settings = *options.scope_csv_settings;
    out << "#CLOCK=" << std::setprecision(std::numeric_limits<double>::max_digits10)
        << settings.seconds_per_division << "\r\n#SIZE=" << total_samples << "\r\n";
    // The vendor parses as double. Keep the same value in its floating-point conversion.
    const auto channel = std::countr_zero(effective_mask);
    const auto rate = reader.sample_rate_hz_at(start_sample);
    const auto chunk = std::max<size_t>(MIN_EXPORT_CHUNK_SAMPLES, options.chunk_samples);
    std::vector<CaptureWindowSpan> spans;
    uint64_t written = 0;
    bool known_timing = true;
    while (written < total_samples) {
        if (cancel_flag && cancel_flag->load()) {
            return std::unexpected(core::DeviceError::OperationCancelled);
        }
        const auto take = std::min<uint64_t>(chunk, total_samples - written);
        const auto batch = reader.read_window(start_sample + written, take, 0, &spans, effective_mask);
        if (!batch) {
            return std::unexpected(batch.error());
        }
        for (const auto& span : spans) {
            if ((span.channel_mask & effective_mask) != effective_mask ||
                span.sample_rate_hz != rate || span.gap_before) {
                return std::unexpected(core::DeviceError::NotSupported);
            }
            known_timing &= span.time_quality != core::TimeQuality::Unknown;
        }
        for (const auto sample : batch->channels[channel]) {
            if (!storage::scope_csv_sample_representable(
                    sample, settings.probe_index, settings.volt_div_index)) {
                return std::unexpected(core::DeviceError::NotSupported);
            }
            out << sample;
            if (written == 0) {
                out << ",#PROBE=" << settings.probe_index;
            } else if (written == 1) {
                out << ",#VOLTDIV=" << settings.volt_div_index;
            } else {
                out << ",0,0";
            }
            out << "\r\n";
            ++written;
        }
        if (!out) {
            return std::unexpected(core::DeviceError::IoError);
        }
        if (progress_cb &&
            !progress_cb({written, total_samples,
                          static_cast<double>(written) / total_samples})) {
            return std::unexpected(core::DeviceError::OperationCancelled);
        }
    }
    const auto size = out.tellp();
    out.close();
    if (!out || size < 0) {
        return std::unexpected(core::DeviceError::IoError);
    }
    ExportSummary summary;
    summary.samples_written_per_channel = written;
    summary.active_channels_count = 1;
    summary.bytes_written = static_cast<uint64_t>(size);
    summary.duration_seconds = known_timing && rate > 0 ? written / rate : 0;
    return summary;
}

std::expected<ExportSummary, core::DeviceError> StreamingExporter::export_tsv(
    IndexedCaptureReader& reader,
    const std::filesystem::path& output_path,
    const ExportOptions& options,
    uint64_t start_sample,
    uint64_t total_samples,
    uint8_t effective_mask,
    ProgressCallback progress_cb,
    const std::atomic<bool>* cancel_flag
) {
    std::ofstream os(output_path, std::ios::binary | std::ios::trunc);
    if (!os.is_open()) {
        return std::unexpected(core::DeviceError::IoError);
    }

    auto cleanup_on_abort = [&]() {
        os.close();
        if (!options.keep_partial_on_error) {
            std::error_code ec;
            std::filesystem::remove(output_path, ec);
        }
    };

    const double rate_hz = reader.sample_rate_hz_at(start_sample);
    const double dt = 1.0 / rate_hz;

    size_t active_ch_count = 0;
    int single_ch_idx = -1;
    for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (effective_mask & (1U << ch)) {
            ++active_ch_count;
            single_ch_idx = static_cast<int>(ch);
        }
    }

    const bool is_single_channel = (active_ch_count == 1);

    if (is_single_channel) {
        // Formato legado Scope.exe monocanal (.txt)
        os << "#CHANNEL:CH" << (single_ch_idx + 1) << "\n";
        constexpr int LEGACY_CLOCK_DECIMALS = 9;
        os << std::fixed << std::setprecision(LEGACY_CLOCK_DECIMALS);
        os << "#CLOCK=" << dt << "\n";
        os << "#SIZE=" << total_samples << "\n";
        os << "#PROBE=1\n";
        os << "#VOLTDIV=1.0000\n";
        os << "#UNITS:V\n\n";
    } else {
        // Formato multicanal tab-separated (.tsv)
        bool first = true;
        for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
            if (effective_mask & (1U << ch)) {
                if (!first) {
                    os << "\t";
                }
                os << "CH" << (ch + 1);
                first = false;
            }
        }
        os << "\n";
    }

    const size_t chunk_limit = std::max<size_t>(MIN_EXPORT_CHUNK_SAMPLES, options.chunk_samples);
    uint64_t samples_written = 0;
    std::vector<CaptureWindowSpan> spans;
    os << std::fixed << std::setprecision(options.float_precision);

    while (samples_written < total_samples) {
        if (cancel_flag && cancel_flag->load()) {
            cleanup_on_abort();
            return std::unexpected(core::DeviceError::OperationCancelled);
        }

        const uint64_t current_sample = start_sample + samples_written;
        const uint64_t take = std::min<uint64_t>(chunk_limit, total_samples - samples_written);

        auto batch_res = reader.read_window(current_sample, take, 0, &spans, effective_mask);
        if (!batch_res) {
            cleanup_on_abort();
            return std::unexpected(batch_res.error());
        }

        if (!legacy_chunk_supported(spans, effective_mask, rate_hz)) {
            cleanup_on_abort();
            return std::unexpected(core::DeviceError::NotSupported);
        }

        const auto& batch = *batch_res;

        for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
            if (!(effective_mask & (1U << ch))) {
                continue;
            }
            const auto& samples = batch.channels[ch];
            if (samples.size() != take || !std::ranges::all_of(samples, [](float value) {
                    return std::isfinite(value);
                })) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::NotSupported);
            }
        }
        for (uint64_t i = 0; i < take; ++i) {
            if (is_single_channel) {
                os << batch.channels[single_ch_idx][i] << "\n";
            } else {
                bool first = true;
                for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
                    if (!(effective_mask & (1U << ch))) {
                        continue;
                    }
                    if (!first) {
                        os << "\t";
                    }
                    os << batch.channels[ch][i];
                    first = false;
                }
                os << "\n";
            }
        }

        if (!os.good()) {
            cleanup_on_abort();
            return std::unexpected(core::DeviceError::IoError);
        }

        samples_written += take;

        if (progress_cb) {
            ExportProgress prog;
            prog.samples_written = samples_written;
            prog.total_samples = total_samples;
            prog.progress_fraction = static_cast<double>(samples_written) / static_cast<double>(total_samples);
            if (!progress_cb(prog)) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::OperationCancelled);
            }
        }
    }

    os.flush();
    const auto final_pos = os.tellp();
    os.close();

    if (os.fail()) {
        cleanup_on_abort();
        return std::unexpected(core::DeviceError::IoError);
    }

    ExportSummary summary;
    summary.samples_written_per_channel = samples_written;
    summary.active_channels_count = active_ch_count;
    summary.bytes_written = (final_pos >= 0) ? static_cast<uint64_t>(final_pos) : 0;
    summary.duration_seconds = static_cast<double>(samples_written) * dt;
    summary.gaps_recorded = 0;
    summary.output_path = output_path;

    return summary;
}

std::expected<ExportSummary, core::DeviceError> StreamingExporter::export_amr(
    IndexedCaptureReader& reader,
    const std::filesystem::path& output_path,
    const ExportOptions& options,
    uint64_t start_sample,
    uint64_t total_samples,
    uint8_t effective_mask,
    ProgressCallback progress_cb,
    const std::atomic<bool>* cancel_flag
) {
    if (total_samples > std::numeric_limits<uint32_t>::max()) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    std::ofstream fs(output_path, std::ios::binary | std::ios::trunc);
    if (!fs.is_open()) {
        return std::unexpected(core::DeviceError::IoError);
    }

    auto cleanup_on_abort = [&]() {
        fs.close();
        if (!options.keep_partial_on_error) {
            std::error_code ec;
            std::filesystem::remove(output_path, ec);
        }
    };

    std::vector<size_t> active_channels;
    for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (effective_mask & (1U << ch)) {
            active_channels.push_back(ch);
        }
    }

    const uint16_t num_channels = static_cast<uint16_t>(active_channels.size());
    const uint32_t num_points = static_cast<uint32_t>(total_samples);

    // 1. Assinatura mágica UTF-16LE para "HTK-DSO-AM" (20 bytes)
    fs.write(reinterpret_cast<const char*>(core::amr_layout::FLOAT_SIGNATURE), sizeof(core::amr_layout::FLOAT_SIGNATURE));

    // 2. Canais (2 bytes) e Pontos (4 bytes)
    fs.write(reinterpret_cast<const char*>(&num_channels), sizeof(uint16_t));
    fs.write(reinterpret_cast<const char*>(&num_points), sizeof(uint32_t));

    // 3. Espaço reservado para as escalas min/max (num_channels * 16 bytes)
    std::vector<double> placeholder_scales(num_channels * core::amr_layout::SCALE_VALUES_PER_CHANNEL, 0.0);
    const size_t scales_offset = core::amr_layout::HEADER_BYTES;
    fs.write(reinterpret_cast<const char*>(placeholder_scales.data()), placeholder_scales.size() * sizeof(double));

    if (!fs.good()) {
        cleanup_on_abort();
        return std::unexpected(core::DeviceError::IoError);
    }

    // 4. Gravação streaming por canal de todas as amostras
    struct ChannelScales {
        double max_voltage{-std::numeric_limits<double>::infinity()};
        double min_voltage{std::numeric_limits<double>::infinity()};
    };
    std::vector<ChannelScales> scales(num_channels);

    const size_t chunk_limit = std::max<size_t>(MIN_EXPORT_CHUNK_SAMPLES, options.chunk_samples);
    uint64_t total_channel_work = static_cast<uint64_t>(num_channels) * num_points;
    uint64_t channel_work_done = 0;
    const double rate_hz = reader.sample_rate_hz_at(start_sample);
    std::vector<CaptureWindowSpan> spans;

    for (size_t i = 0; i < active_channels.size(); ++i) {
        const size_t ch = active_channels[i];
        uint64_t samples_written_this_ch = 0;

        while (samples_written_this_ch < total_samples) {
            if (cancel_flag && cancel_flag->load()) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::OperationCancelled);
            }

            const uint64_t current_sample = start_sample + samples_written_this_ch;
            const uint64_t take = std::min<uint64_t>(chunk_limit, total_samples - samples_written_this_ch);

            auto batch_res = reader.read_window(current_sample, take, 0, &spans,
                                                static_cast<uint8_t>(1U << ch));
            if (!batch_res) {
                cleanup_on_abort();
                return std::unexpected(batch_res.error());
            }

            if (!legacy_chunk_supported(spans, effective_mask, rate_hz)) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::NotSupported);
            }

            const auto& batch = *batch_res;
            const auto& samples = batch.channels[ch];
            if (samples.size() != take || !std::ranges::all_of(samples, [](float value) {
                    return std::isfinite(value);
                })) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::NotSupported);
            }
            fs.write(reinterpret_cast<const char*>(samples.data()), samples.size() * sizeof(float));
            for (const double value : samples) {
                scales[i].max_voltage = std::max(scales[i].max_voltage, value);
                scales[i].min_voltage = std::min(scales[i].min_voltage, value);
            }

            if (!fs.good()) {
                cleanup_on_abort();
                return std::unexpected(core::DeviceError::IoError);
            }

            samples_written_this_ch += take;
            channel_work_done += take;

            if (progress_cb) {
                ExportProgress prog;
                prog.samples_written = channel_work_done / num_channels;
                prog.total_samples = total_samples;
                prog.progress_fraction = static_cast<double>(channel_work_done) / static_cast<double>(total_channel_work);
                if (!progress_cb(prog)) {
                    cleanup_on_abort();
                    return std::unexpected(core::DeviceError::OperationCancelled);
                }
            }
        }
    }

    // 5. Atualiza as escalas min/max no cabeçalho
    fs.seekp(scales_offset, std::ios::beg);
    for (size_t i = 0; i < num_channels; ++i) {
        double mx = scales[i].max_voltage;
        double mn = scales[i].min_voltage;
        if (std::isinf(mx) || std::isinf(mn)) {
            mx = 0.0;
            mn = 0.0;
        }
        fs.write(reinterpret_cast<const char*>(&mx), sizeof(double));
        fs.write(reinterpret_cast<const char*>(&mn), sizeof(double));
    }

    fs.seekp(0, std::ios::end);
    const auto final_pos = fs.tellp();
    fs.flush();
    fs.close();

    if (fs.fail()) {
        cleanup_on_abort();
        return std::unexpected(core::DeviceError::IoError);
    }

    const double dt = (rate_hz > 0.0) ? (1.0 / rate_hz) : 1e-6;

    ExportSummary summary;
    summary.samples_written_per_channel = total_samples;
    summary.active_channels_count = num_channels;
    summary.bytes_written = (final_pos >= 0) ? static_cast<uint64_t>(final_pos) : 0;
    summary.duration_seconds = static_cast<double>(total_samples) * dt;
    summary.gaps_recorded = 0;
    summary.output_path = output_path;

    return summary;
}

} // namespace hantek::recording
