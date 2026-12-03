#include <gtest/gtest.h>
#include <memory>
#include "support/temp_directory.hpp"
#include <iostream>
#include <vector>
#include <filesystem>
#include <chrono>
#include <fstream>
#include <sstream>
#include <cmath>
#include <cassert>
#include <locale>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/core/amr_parser.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/storage/scope_csv.hpp"

namespace {
thread_local const std::filesystem::path* g_StreamingExportTest_dir = nullptr;
const std::filesystem::path& StreamingExportTest_temp_dir() {
    return g_StreamingExportTest_dir ? *g_StreamingExportTest_dir : test::temp_directory();
}
}

using namespace hantek;
using namespace hantek::recording;

namespace {




void safe_remove(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

constexpr int DEFAULT_FIXTURE_BATCH_SAMPLES = 500;
constexpr int ALL_CHANNELS_MASK = 0xFF;

core::SampleBatch make_batch(uint64_t seq, size_t points = DEFAULT_FIXTURE_BATCH_SAMPLES,
                             uint8_t channel_mask = ALL_CHANNELS_MASK) {
    constexpr double FIXTURE_BATCH_STEP_S = 0.01;
    constexpr unsigned long long FIRST_HOST_TIMESTAMP_NS = 1'000'000'000ULL;
    constexpr unsigned long long FIXTURE_HOST_BATCH_STEP_NS = 10'000'000ULL;
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 50'000.0;
    constexpr float CHANNEL_DC_STEP_V = 0.5F;
    constexpr float WAVE_PHASE_STEP_RAD = 0.01F;
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * FIXTURE_BATCH_STEP_S;
    b.host_timestamp_ns = FIRST_HOST_TIMESTAMP_NS + seq * FIXTURE_HOST_BATCH_STEP_NS;
    b.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HardwareClock;
    for (size_t ch = 0; ch < b.channels.size(); ++ch) {
        if (channel_mask & (1U << ch)) {
            b.channels[ch].resize(points);
            for (size_t i = 0; i < points; ++i) {
                b.channels[ch][i] = static_cast<float>(
                    (ch + 1) * CHANNEL_DC_STEP_V + std::sin((i + seq * points) * WAVE_PHASE_STEP_RAD));
            }
        }
    }
    return b;
}

void test_csv_numeric_locale() {
    const auto source = StreamingExportTest_temp_dir() / "csv_numeric_locale.lsrec";
    const auto output = StreamingExportTest_temp_dir() / "csv_numeric_locale.csv";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 50'000.0, 1, SampleStorageFormat::Float32_Volts)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 2, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));
    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));

    struct CommaDecimal : std::numpunct<char> {
        char do_decimal_point() const override { return ','; }
    };
    struct RestoreLocale {
        std::locale previous;
        ~RestoreLocale() { std::locale::global(previous); }
    } restore{std::locale::global(std::locale(std::locale::classic(), new CommaDecimal))};

    ExportOptions options;
    constexpr int STREAM_FALLBACK_DECIMAL_PRECISION = 150;
    options.float_precision = STREAM_FALLBACK_DECIMAL_PRECISION;
    StreamingExporter exporter;
    EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(reader, output, options)));
    std::ifstream csv(output);
    const std::string contents{std::istreambuf_iterator<char>(csv), {}};
    EXPECT_TRUE(static_cast<bool>(contents.find("# InitialSampleRateHz: 50000.000\n") != std::string::npos));
    EXPECT_TRUE(static_cast<bool>(contents.find("\n0.000000000,0.5") != std::string::npos));
}

void test_export_unknown_clock() {
    using core::TimeQuality;
    const auto source = StreamingExportTest_temp_dir() / "unknown-clock.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 50'000.0, 1, SampleStorageFormat::Float32_Volts)));
    auto batch = make_batch(0, 2, 1);
    batch.time_quality = TimeQuality::Unknown;
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch) && writer.close()));
    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    StreamingExporter exporter;
    const auto output = source.parent_path() / "unknown-clock.csv";
    auto result = exporter.export_to_file(reader, output);
    EXPECT_TRUE(static_cast<bool>(!result && result.error() == core::DeviceError::NotSupported));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(output)));

    ExportOptions options;
    options.time_reference = TimeReference::AbsoluteTimestamp;
    result = exporter.export_to_file(reader, output, options);
    EXPECT_TRUE(static_cast<bool>(result && result->duration_seconds == 0));
    std::ifstream csv(output);
    const std::string contents{std::istreambuf_iterator<char>(csv), {}};
    EXPECT_TRUE(static_cast<bool>(contents.find("\n1.000000000,0.50000,0\n,0.51000,0\n") != std::string::npos));
    EXPECT_TRUE(static_cast<bool>(contents.find("# SourceTimeQualityAtSampleIndex: 0 Unknown\n") != std::string::npos));
    options.time_reference = TimeReference::SampleIndex;
    const auto indexed = exporter.export_to_file(reader, source.parent_path() / "unknown-index.csv", options);
    EXPECT_TRUE(static_cast<bool>(indexed && indexed->samples_written_per_channel == 2 && indexed->duration_seconds == 0));
}

void test_terminal_gap_export() {
    constexpr int BLOCK_SAMPLES = 12;
    const auto source = StreamingExportTest_temp_dir() / "export_terminal.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 50'000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, BLOCK_SAMPLES, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close(true)));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    StreamingExporter exporter;
    ExportOptions options;
    const auto csv = StreamingExportTest_temp_dir() / "export_terminal.csv";
    const auto result = exporter.export_to_file(reader, csv, options);
    EXPECT_TRUE(static_cast<bool>(result && result->gaps_recorded == 1));
    std::ifstream exported(csv);
    const std::string contents((std::istreambuf_iterator<char>(exported)), {});
    EXPECT_TRUE(static_cast<bool>(contents.find("# TerminalGapAtSampleIndex: 12\n") != std::string::npos));

    for (auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        options.sample_count.reset();
        const auto output = StreamingExportTest_temp_dir() /
            (format == ExportFileFormat::Amr ? "export_terminal.amr" : "export_terminal.tsv");
        const auto rejected = exporter.export_to_file(reader, output, options);
        EXPECT_TRUE(static_cast<bool>(!rejected && rejected.error() == core::DeviceError::NotSupported));
        EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(output)));
        options.sample_count = BLOCK_SAMPLES - 1;
        EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(reader, output, options)));
    }
}

void test_export_starting_at_gap_boundary() {
    constexpr int BLOCK_SAMPLES = 12;
    const auto source = StreamingExportTest_temp_dir() / "export_gap_boundary.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 50'000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, BLOCK_SAMPLES, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(2, BLOCK_SAMPLES, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    StreamingExporter exporter;
    ExportOptions options;
    options.start_sample = BLOCK_SAMPLES;
    const auto csv = StreamingExportTest_temp_dir() / "export_gap_boundary.csv";
    const auto result = exporter.export_to_file(reader, csv, options);
    EXPECT_TRUE(static_cast<bool>(result && result->gaps_recorded == 1));
    std::ifstream exported(csv);
    std::string row;
    while (std::getline(exported, row) && row.starts_with('#')) {}
    EXPECT_TRUE(static_cast<bool>(row == "Time_s,CH1_V,Gap"));
    EXPECT_TRUE(static_cast<bool>(std::getline(exported, row) && row.ends_with(",1")));

    options.include_gap_column = false;
    const auto comment_csv = StreamingExportTest_temp_dir() / "export_gap_comments.csv";
    const auto commented = exporter.export_to_file(reader, comment_csv, options);
    EXPECT_TRUE(static_cast<bool>(commented && commented->gaps_recorded == 1));
    std::ifstream with_comment(comment_csv);
    bool saw_start = false;
    bool saw_size = false;
    while (std::getline(with_comment, row) && row.starts_with('#')) {
        saw_start |= row == "# StartSampleIndex: 12";
        saw_size |= row == "# SelectedSamplesPerChannel: 12";
    }
    EXPECT_TRUE(static_cast<bool>(saw_start && saw_size));
    EXPECT_TRUE(static_cast<bool>(row == "Time_s,CH1_V"));
    EXPECT_TRUE(static_cast<bool>(std::getline(with_comment, row) && row == "# GapBeforeSampleIndex: 12"));
    EXPECT_TRUE(static_cast<bool>(std::getline(with_comment, row) && row.starts_with("0.000000000,")));
    EXPECT_TRUE(static_cast<bool>(std::ranges::count(row, ',') == 1));

    for (auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto output = StreamingExportTest_temp_dir() /
            (format == ExportFileFormat::Amr ? "export_gap_boundary.amr" : "export_gap_boundary.tsv");
        const auto rejected = exporter.export_to_file(reader, output, options);
        EXPECT_TRUE(static_cast<bool>(!rejected && rejected.error() == core::DeviceError::NotSupported));
        EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(output)));
        options.start_sample = BLOCK_SAMPLES + 1;
        EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(reader, output, options)));
        options.start_sample = BLOCK_SAMPLES;
    }
}

void test_export_resumed_terminal_gap_after_empty_segment() {
    const auto &directory = StreamingExportTest_temp_dir();
    const auto manifest = directory / "resume_empty_segment.json";
    {
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_name":"resume_first.lsrec"},{"file_name":"resume_empty.lsrec"},{"file_name":"resume_empty_clean.lsrec"},{"file_name":"resume_last.lsrec"}]})";
    }
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(directory / "resume_first.lsrec", 50'000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 12, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close(true)));
    EXPECT_TRUE(static_cast<bool>(writer.open(directory / "resume_empty.lsrec", 50'000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.close(true)));
    EXPECT_TRUE(static_cast<bool>(writer.open(directory / "resume_empty_clean.lsrec", 50'000, 1)));
    writer.enable_completion_trailer();
    EXPECT_TRUE(static_cast<bool>(writer.close()));
    EXPECT_TRUE(static_cast<bool>(writer.open(directory / "resume_last.lsrec", 50'000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(1, 12, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_session(manifest)));
    EXPECT_TRUE(static_cast<bool>((reader.terminal_gap_offsets() == std::vector<uint64_t>{12})));
    EXPECT_TRUE(static_cast<bool>(!reader.has_terminal_gap_at_end()));
    StreamingExporter exporter;
    const auto csv = directory / "resume_empty_segment.csv";
    const auto exported = exporter.export_to_file(reader, csv, {});
    EXPECT_TRUE(static_cast<bool>(exported && exported->gaps_recorded == 1 && exported->samples_written_per_channel == 24));
    std::ifstream input(csv);
    size_t terminal_comments = 0;
    size_t resumed_rows = 0;
    for (std::string line; std::getline(input, line);) {
        terminal_comments += line == "# TerminalGapAtSampleIndex: 12";
        resumed_rows += line.starts_with("0.000240000,") && line.ends_with(",1");
    }
    EXPECT_TRUE(static_cast<bool>(terminal_comments == 1 && resumed_rows == 1));
}

// 1. Comparação independente de contagens e valores no formato CSV
void test_csv_host_time_and_internal_gaps() {
    constexpr int BLOCK_SAMPLES = 150;
    constexpr unsigned long long FIRST_HOST_TIMESTAMP_NS = 1'700'000'000'123'456'789ULL;
    constexpr int HOST_BATCH_STEP_NS = 100'000'000;
    constexpr int EXPORT_START_SAMPLE = 10;
    constexpr int CHUNK_SAMPLES_WITH_INTERNAL_GAP = 256;
    constexpr int CHUNK_SAMPLES_ENDING_AT_GAP = 290;
    const auto source = StreamingExportTest_temp_dir() / "time_and_gaps.lsrec";
    const auto csv = StreamingExportTest_temp_dir() / "time_and_gaps.csv";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 1000.0, 1)));
    for (const uint64_t sequence : {0, 2, 4}) {
        auto batch = make_batch(sequence, BLOCK_SAMPLES, 1);
        batch.host_timestamp_ns = FIRST_HOST_TIMESTAMP_NS + sequence * HOST_BATCH_STEP_NS;
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    StreamingExporter exporter;
    ExportOptions options;
    options.time_reference = TimeReference::AbsoluteTimestamp;
    options.start_sample = EXPORT_START_SAMPLE;
    options.chunk_samples = CHUNK_SAMPLES_WITH_INTERNAL_GAP;
    const auto result = exporter.export_to_file(reader, csv, options);
    EXPECT_TRUE(static_cast<bool>(result && result->gaps_recorded == 2));
    std::ifstream input(csv);
    std::vector<std::string> gaps;
    std::string first_time;
    bool clock_domain_disclosed = false;
    for (std::string line; std::getline(input, line);) {
        if (line.starts_with("# TimeReference: AbsoluteTimestamp")) {
            clock_domain_disclosed =
                line.find("clock domain unspecified") != std::string::npos;
        }
        if (line.empty() || line[0] < '0' || line[0] > '9') {
            continue;
        }
        const auto time = line.substr(0, line.find(','));
        if (first_time.empty()) {
            first_time = time;
        }
        if (line.ends_with(",1")) {
            gaps.push_back(time);
        }
    }
    EXPECT_TRUE(static_cast<bool>(first_time == "1700000000.133456789"));
    EXPECT_TRUE(static_cast<bool>(clock_domain_disclosed));
    EXPECT_TRUE(static_cast<bool>((gaps == std::vector<std::string>{"1700000000.323456789", "1700000000.523456789"})));

    // The second gap starts a new chunk at 290, but falls inside one at 256.
    options.time_reference = TimeReference::RelativeSeconds;
    const auto relative_csv = source.parent_path() / "time_and_gaps_relative.csv";
    const auto relative = exporter.export_to_file(reader, relative_csv, options);
    EXPECT_TRUE(static_cast<bool>(relative && relative->gaps_recorded == 2 && relative->samples_written_per_channel == 440));
    options.chunk_samples = CHUNK_SAMPLES_ENDING_AT_GAP;
    const auto boundary_csv = source.parent_path() / "time_and_gaps_chunk_boundary.csv";
    const auto boundary = exporter.export_to_file(reader, boundary_csv, options);
    EXPECT_TRUE(static_cast<bool>(boundary && boundary->gaps_recorded == 2 && boundary->samples_written_per_channel == 440));

    std::ifstream relative_input(relative_csv, std::ios::binary);
    std::ifstream boundary_input(boundary_csv, std::ios::binary);
    EXPECT_TRUE(static_cast<bool>(relative_input && boundary_input));
    const std::string relative_text((std::istreambuf_iterator<char>(relative_input)), {});
    const std::string boundary_text((std::istreambuf_iterator<char>(boundary_input)), {});
    EXPECT_TRUE(static_cast<bool>(relative_text == boundary_text));
    std::istringstream lines(relative_text);
    gaps.clear();
    first_time.clear();
    for (std::string line; std::getline(lines, line);) {
        if (line.empty() || line[0] < '0' || line[0] > '9') {
            continue;
        }
        const auto time = line.substr(0, line.find(','));
        if (first_time.empty()) {
            first_time = time;
        }
        if (line.ends_with(",1")) {
            gaps.push_back(time);
        }
    }
    EXPECT_TRUE(static_cast<bool>(first_time == "0.000000000"));
    EXPECT_TRUE(static_cast<bool>((gaps == std::vector<std::string>{"0.140000000", "0.290000000"})));
}

void test_csv_host_time_regression_without_sample_gap() {
    constexpr int BLOCK_SAMPLES = 256;
    const auto source = StreamingExportTest_temp_dir() / "host_time_overlap.lsrec";
    const auto csv = StreamingExportTest_temp_dir() / "host_time_overlap.csv";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 1000.0, 1)));
    writer.enable_completion_trailer(true);
    auto first = make_batch(0, BLOCK_SAMPLES, 1);
    constexpr int FIRST_HOST_TIMESTAMP_NS = 1'000'000'000;
    first.host_timestamp_ns = FIRST_HOST_TIMESTAMP_NS;
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(first)));
    auto second = make_batch(1, 2, 1);
    constexpr int SECOND_HOST_TIMESTAMP_NS = 1'254'500'000;
    second.host_timestamp_ns = SECOND_HOST_TIMESTAMP_NS;
    second.time_quality = core::TimeQuality::HostMonotonic;
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(second)));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    CaptureReader sequential;
    EXPECT_TRUE(static_cast<bool>(sequential.open(source)));
    const auto audit = sequential.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(audit.status == CaptureIntegrityStatus::Complete && audit.gaps_detected == 0));
    EXPECT_TRUE(static_cast<bool>(audit.estimated_host_time_regressions == 1));
    EXPECT_TRUE(static_cast<bool>(audit.block_timestamp_regressions == 0));
    EXPECT_TRUE(static_cast<bool>(audit.max_estimated_host_time_regression_ns == 500'000));
    EXPECT_TRUE(static_cast<bool>(audit.last_estimated_sample_host_time_ns == 1'255'500'000));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    ExportOptions options;
    options.time_reference = TimeReference::AbsoluteTimestamp;
    options.chunk_samples = BLOCK_SAMPLES;
    const auto result = StreamingExporter{}.export_to_file(reader, csv, options);
    EXPECT_TRUE(static_cast<bool>(result && result->gaps_recorded == 0));
    EXPECT_TRUE(static_cast<bool>(result->host_time_regressions == 1));

    std::ifstream input(csv);
    std::string previous;
    size_t markers = 0;
    std::vector<std::string> time_quality;
    for (std::string line; std::getline(input, line);) {
        if (line.starts_with("# SourceTimeQualityAtSampleIndex:")) {
            time_quality.push_back(line);
            continue;
        }
        if (line.starts_with("# HostTimeRegressionAtSampleIndex:")) {
            ++markers;
            EXPECT_TRUE(static_cast<bool>(line == "# HostTimeRegressionAtSampleIndex: 256"));
            EXPECT_TRUE(static_cast<bool>(previous.starts_with("1.255000000,") && previous.ends_with(",0")));
            EXPECT_TRUE(static_cast<bool>(std::getline(input, line)));
            EXPECT_TRUE(static_cast<bool>(line.starts_with("1.254500000,") && line.ends_with(",0")));
        }
        previous = line;
    }
    EXPECT_TRUE(static_cast<bool>(markers == 1));
    EXPECT_TRUE(static_cast<bool>((time_quality == std::vector<std::string>{
        "# SourceTimeQualityAtSampleIndex: 0 HardwareClock",
        "# SourceTimeQualityAtSampleIndex: 256 HostMonotonic"})));
}

void test_scope_csv_export_selection() {
    const auto &directory = StreamingExportTest_temp_dir();
    const auto input = directory / "scope-selection.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(input, 1000.0, 1)));
    auto first = make_batch(0, 4, 1);
    first.channels[0] = {-0.8F, -0.6F, 0.6F, 0.8F};
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(first)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(2, 2, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(input)));
    ExportOptions options;
    options.format = ExportFileFormat::ScopeCsv;
    constexpr double SUPPORTED_TIMEBASE_S_PER_DIV = 0.0005;
    constexpr int VOLTAGE_DIVISION_INDEX = 6;
    options.scope_csv_settings = {SUPPORTED_TIMEBASE_S_PER_DIV, 0, VOLTAGE_DIVISION_INDEX};
    options.sample_count = 4;
    const auto output = directory / "scope-selection.csv";
    StreamingExporter exporter;
    const auto result = exporter.export_to_file(reader, output, options);
    EXPECT_TRUE(static_cast<bool>(result && result->samples_written_per_channel == 4));
    const auto csv = storage::read_scope_csv(output);
    EXPECT_TRUE(static_cast<bool>(csv && csv->samples == first.channels[0] && csv->probe_index == 0 && csv->volt_div_index == 6));
    EXPECT_TRUE(static_cast<bool>(std::abs(csv->clock_setting_seconds - 0.0005) < 1e-12));
    options.start_sample = 1;
    for (const auto count : {2, 3}) {
        options.sample_count = count;
        const auto slice_path = directory / ("scope-slice-" + std::to_string(count) + ".csv");
        const auto slice = exporter.export_to_file(reader, slice_path, options);
        EXPECT_TRUE(static_cast<bool>(slice && slice->samples_written_per_channel == static_cast<uint64_t>(count)));
        const auto imported = storage::read_scope_csv(slice_path);
        const auto begin = first.channels[0].begin() + 1;
        EXPECT_TRUE(static_cast<bool>(imported && imported->samples == std::vector<float>(begin, begin + count)));
    }
    options.sample_count = 1;
    const auto single_path = directory / "scope-single.csv";
    const auto single = exporter.export_to_file(reader, single_path, options);
    EXPECT_TRUE(static_cast<bool>(!single && single.error() == core::DeviceError::InvalidParameter));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(single_path)));
    options.start_sample.reset();
    options.sample_count.reset();
    const auto rejected_path = directory / "scope-gap.csv";
    const auto rejected = exporter.export_to_file(reader, rejected_path, options);
    EXPECT_TRUE(static_cast<bool>(!rejected && rejected.error() == core::DeviceError::NotSupported));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(rejected_path)));
    options.sample_count = 4;
    options.scope_csv_settings->volt_div_index = 0;
    const auto overflow = exporter.export_to_file(reader, rejected_path, options);
    EXPECT_TRUE(static_cast<bool>(!overflow && overflow.error() == core::DeviceError::NotSupported));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(rejected_path)));
    options.scope_csv_settings->probe_index = 1;
    EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(reader, directory / "scope-attenuated.csv", options)));
    constexpr double UNSUPPORTED_TIMEBASE_S_PER_DIV = 0.00055;
    options.scope_csv_settings->seconds_per_division = UNSUPPORTED_TIMEBASE_S_PER_DIV;
    const auto unsupported_clock = exporter.export_to_file(reader, rejected_path, options);
    EXPECT_TRUE(static_cast<bool>(!unsupported_clock && unsupported_clock.error() == core::DeviceError::InvalidParameter));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(rejected_path)));
}

void test_export_mixed_segment_layout() {
    const auto &directory = StreamingExportTest_temp_dir();
    const auto manifest = directory / "mixed_layout.json";
    const auto first_name = u8"mixed_\u6ce2.lsrec";
    {
        std::ofstream output(manifest);
        const std::u8string_view first_utf8(first_name);
        output << R"({"segments":[{"file_name":"mixed_empty.lsrec"},{"file_name":")"
               << std::string(first_utf8.begin(), first_utf8.end())
               << R"("},{"file_name":"mixed_b.lsrec","missing_segments_before":1}]})";
    }
    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(directory / "mixed_empty.lsrec", 8000.0, 0x80)));
        EXPECT_TRUE(static_cast<bool>(writer.close()));
    }
    for (int segment = 0; segment < 2; ++segment) {
        const uint8_t mask = segment == 0 ? 1 : 2;
        const auto rate = segment == 0 ? 1000.0 : 2000.0;
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(directory / (segment == 0 ? first_name : u8"mixed_b.lsrec"),
                                rate, mask, SampleStorageFormat::Float32_Volts, 0, segment)));
        auto batch = make_batch(segment, 2, mask);
        constexpr unsigned long long FIRST_SEGMENT_HOST_TIMESTAMP_NS = 2'000'000'000ULL;
        constexpr unsigned long long SECOND_SEGMENT_HOST_TIMESTAMP_NS = 1'000'000'000ULL;
        batch.host_timestamp_ns = segment == 0 ? FIRST_SEGMENT_HOST_TIMESTAMP_NS : SECOND_SEGMENT_HOST_TIMESTAMP_NS;
        batch.channels[segment].assign(2, 1.0F + segment);
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
        EXPECT_TRUE(static_cast<bool>(writer.close()));
    }
    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_session(manifest)));
    EXPECT_TRUE(static_cast<bool>(reader.sample_rate_hz() == 1000.0));
    EXPECT_TRUE(static_cast<bool>(reader.channel_mask() == 0x03));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_timestamp(1'500'000'000) == 1));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_timestamp(2'000'000'000) == 0));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_sample_index(0) == 0));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_sample_index(2) == 1));
    EXPECT_TRUE(static_cast<bool>(std::abs(reader.total_duration_seconds() - 0.003) < 1e-12));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_elapsed_seconds(0.0) == 0));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_elapsed_seconds(0.0019) == 0));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_elapsed_seconds(0.002) == 1));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_elapsed_seconds(0.0029) == 1));
    EXPECT_TRUE(static_cast<bool>(!reader.seek_by_elapsed_seconds(0.003)));
    EXPECT_TRUE(static_cast<bool>(!reader.seek_by_elapsed_seconds(-1)));
    for (size_t ch = 0; ch < 2; ++ch) {
        std::vector<float> lows, highs;
        std::vector<bool> gaps;
        const auto volts = static_cast<float>(ch + 1);
        reader.get_session_envelope(ch, lows, highs, 2, &gaps);
        EXPECT_TRUE(static_cast<bool>(lows.size() == 2 && highs.size() == 2));
        EXPECT_TRUE(static_cast<bool>(lows[ch] == volts && highs[ch] == volts));
        EXPECT_TRUE(static_cast<bool>(std::isnan(lows[1 - ch]) && std::isnan(highs[1 - ch])));
        EXPECT_TRUE(static_cast<bool>((gaps == std::vector<bool>{false, true})));
        reader.get_session_envelope(ch, lows, highs, 1, &gaps);
        EXPECT_TRUE(static_cast<bool>((lows == std::vector<float>{volts})));
        EXPECT_TRUE(static_cast<bool>((highs == std::vector<float>{volts})));
        EXPECT_TRUE(static_cast<bool>((gaps == std::vector<bool>{true})));
    }
    StreamingExporter exporter;
    ExportOptions options;
    const auto csv = directory / "mixed_layout.csv";
    const auto result = exporter.export_to_file(reader, csv, options);
    EXPECT_TRUE(static_cast<bool>(result && result->active_channels_count == 2 && result->samples_written_per_channel == 4));
    EXPECT_TRUE(static_cast<bool>(result->gaps_recorded == 1));
    EXPECT_TRUE(static_cast<bool>(std::abs(result->duration_seconds - 0.003) < 1e-12));
    std::ifstream input(csv);
    std::vector<std::string> rows;
    bool saw_rate_change = false;
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line[0] == '0') {
            rows.push_back(line);
        }
        saw_rate_change |= line == "# SampleRateHzAtSampleIndex: 2 2000.000000000";
    }
    EXPECT_TRUE(static_cast<bool>(saw_rate_change));
    EXPECT_TRUE(static_cast<bool>((rows == std::vector<std::string>{
        "0.000000000,1.00000,,0", "0.001000000,1.00000,,0",
        "0.002000000,,2.00000,1", "0.002500000,,2.00000,0"})));
    const auto cropped_csv = directory / "mixed_layout_cropped.csv";
    options.start_sample = 3;
    EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(reader, cropped_csv, options)));
    std::ifstream cropped_input(cropped_csv);
    const std::string cropped_contents{std::istreambuf_iterator<char>(cropped_input), {}};
    EXPECT_TRUE(static_cast<bool>(cropped_contents.contains("# InitialSampleRateHz: 2000.000\n")));
    EXPECT_TRUE(static_cast<bool>(!cropped_contents.contains("# SampleRateHzAtSampleIndex:")));
    options.start_sample = 0;
    for (const auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto legacy = directory / (format == ExportFileFormat::Amr ? "mixed.amr" : "mixed.tsv");
        const auto unsupported = exporter.export_to_file(reader, legacy, options);
        EXPECT_TRUE(static_cast<bool>(!unsupported && unsupported.error() == core::DeviceError::NotSupported));
        EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(legacy)));
        options.start_sample = 3;
        const auto cropped = exporter.export_to_file(reader, legacy, options);
        EXPECT_TRUE(static_cast<bool>(cropped && cropped->samples_written_per_channel == 1 && cropped->active_channels_count == 1));
        if (format == ExportFileFormat::LegacyTsv) {
            std::ifstream exported(legacy);
            const std::string contents((std::istreambuf_iterator<char>(exported)), {});
            EXPECT_TRUE(static_cast<bool>(contents.find("#CLOCK=0.000500000\n") != std::string::npos));
        }
        options.start_sample = 0;
    }
}

void test_export_preserves_existing_paths() {
    const auto &directory = StreamingExportTest_temp_dir();
    const auto source = directory / "protected_export_source.lsrec";
    const auto destination = directory / "protected_export_destination";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 1000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 12, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));
    std::ofstream(destination, std::ios::binary) << "existing output";
    auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    const auto original = read_bytes(source);
    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    StreamingExporter exporter;
    ExportOptions options;
    for (const auto format : {ExportFileFormat::Csv, ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        EXPECT_TRUE(static_cast<bool>(!exporter.export_to_file(reader, destination, options)));
        EXPECT_TRUE(static_cast<bool>(read_bytes(destination) == "existing output"));
        EXPECT_TRUE(static_cast<bool>(!exporter.export_to_file(reader, directory / "." / source.filename(), options)));
        EXPECT_TRUE(static_cast<bool>(read_bytes(source) == original));
    }

    const auto race = directory / "export_racing_destination";
    options.format = ExportFileFormat::Csv;
    const auto failed = exporter.export_to_file(reader, race, options, [&](const ExportProgress&) {
        std::ofstream(race, std::ios::binary) << "created during export";
        return true;
    });
    EXPECT_TRUE(static_cast<bool>(!failed));
    EXPECT_TRUE(static_cast<bool>(read_bytes(race) == "created during export"));
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        EXPECT_TRUE(
            static_cast<bool>(!entry.path().filename().string().starts_with(
                ".librescope-output-")));
    }
}

void test_export_nonfinite_samples() {
    const auto &directory = StreamingExportTest_temp_dir();
    const auto source = directory / "nonfinite.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 1000, 1)));
    auto batch = make_batch(0, 4, 1);
    batch.channels[0] = {1.0F, std::numeric_limits<float>::infinity(),
                         std::numeric_limits<float>::quiet_NaN(), 4.0F};
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch) && writer.close()));
    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    StreamingExporter exporter;
    ExportOptions options;
    options.time_reference = TimeReference::SampleIndex;
    const auto csv = directory / "nonfinite.csv";
    EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(reader, csv, options)));
    std::ifstream input(csv);
    std::vector<std::string> rows;
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.front() >= '0' && line.front() <= '3') {
            rows.push_back(line);
        }
    }
    EXPECT_TRUE(static_cast<bool>((rows == std::vector<std::string>{"0,1.00000,0", "1,,0", "2,,0", "3,4.00000,0"})));
    for (const auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto dest = directory / (format == ExportFileFormat::LegacyTsv ? "nonfinite.txt" : "nonfinite.amr");
        const auto exported = exporter.export_to_file(reader, dest, options);
        EXPECT_TRUE(static_cast<bool>(!exported && exported.error() == core::DeviceError::NotSupported));
        EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(dest)));
    }
}

void test_csv_export_counts_and_values() {
    constexpr int FIXTURE_BLOCK_COUNT = 10;
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / "test_exp_src.lsrec";
    const std::filesystem::path csv_path = StreamingExportTest_temp_dir() / "test_exp_out.csv";
    safe_remove(src_path);
    safe_remove(csv_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0x03, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 200, 0x03)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));
    EXPECT_TRUE(static_cast<bool>(reader.total_samples_per_channel() == 2000));

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;
    opts.time_reference = TimeReference::RelativeSeconds;
    opts.include_gap_column = true;

    auto res = exporter.export_to_file(reader, csv_path, opts);
    EXPECT_TRUE(static_cast<bool>(res.has_value()));
    EXPECT_TRUE(static_cast<bool>(res->samples_written_per_channel == 2000));
    EXPECT_TRUE(static_cast<bool>(res->active_channels_count == 2));
    EXPECT_TRUE(static_cast<bool>(res->bytes_written > 0));
    EXPECT_TRUE(static_cast<bool>(std::filesystem::exists(csv_path)));

    // Valida o conteúdo linha por linha
    std::ifstream is(csv_path);
    EXPECT_TRUE(static_cast<bool>(is.good()));

    std::string line;
    size_t header_lines = 0;
    size_t data_rows = 0;

    while (std::getline(is, line)) {
        if (line.empty()) {
            continue;
        }
        if (line[0] == '#') {
            ++header_lines;
            continue;
        }
        if (line.find("Time_s") != std::string::npos) {
            EXPECT_TRUE(static_cast<bool>(line == "Time_s,CH1_V,CH2_V,Gap"));
            continue;
        }
        ++data_rows;
    }

    EXPECT_TRUE(static_cast<bool>(header_lines >= 5));
    EXPECT_TRUE(static_cast<bool>(data_rows == 2000));

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_path);
}

// 2. Exportação de canal único compatível com o formato Scope.exe (.txt)
void test_single_channel_legacy_tsv() {
    constexpr int FIXTURE_BLOCK_COUNT = 5;
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / "test_tsv_src.lsrec";
    const std::filesystem::path tsv_path = StreamingExportTest_temp_dir() / "test_tsv_ch1.txt";
    safe_remove(src_path);
    safe_remove(tsv_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 100, 0x01)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::LegacyTsv;

    auto res = exporter.export_to_file(reader, tsv_path, opts);
    EXPECT_TRUE(static_cast<bool>(res.has_value()));
    EXPECT_TRUE(static_cast<bool>(res->samples_written_per_channel == 500));
    EXPECT_TRUE(static_cast<bool>(res->active_channels_count == 1));

    std::ifstream is(tsv_path);
    EXPECT_TRUE(static_cast<bool>(is.good()));

    std::string line;
    std::getline(is, line);
    EXPECT_TRUE(static_cast<bool>(line == "#CHANNEL:CH1"));
    std::getline(is, line);
    EXPECT_TRUE(static_cast<bool>(line.rfind("#CLOCK=", 0) == 0));
    std::getline(is, line);
    EXPECT_TRUE(static_cast<bool>(line == "#SIZE=500"));
    std::getline(is, line);
    EXPECT_TRUE(static_cast<bool>(line == "#PROBE=1"));
    std::getline(is, line);
    EXPECT_TRUE(static_cast<bool>(line == "#VOLTDIV=1.0000"));
    std::getline(is, line);
    EXPECT_TRUE(static_cast<bool>(line == "#UNITS:V"));

    size_t sample_count = 0;
    while (std::getline(is, line)) {
        if (line.empty()) {
            continue;
        }
        ++sample_count;
    }
    EXPECT_TRUE(static_cast<bool>(sample_count == 500));

    reader.close();
    safe_remove(src_path);
    safe_remove(tsv_path);
}

// 3. Exportação multicanal tab-separated (.tsv)
void test_multichannel_legacy_tsv() {
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / "test_tsv_multi_src.lsrec";
    const std::filesystem::path tsv_path = StreamingExportTest_temp_dir() / "test_tsv_multi.tsv";
    safe_remove(src_path);
    safe_remove(tsv_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0x07, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < 4; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 100, 0x07)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::LegacyTsv;

    auto res = exporter.export_to_file(reader, tsv_path, opts);
    EXPECT_TRUE(static_cast<bool>(res.has_value()));
    EXPECT_TRUE(static_cast<bool>(res->samples_written_per_channel == 400));
    EXPECT_TRUE(static_cast<bool>(res->active_channels_count == 3));

    std::ifstream is(tsv_path);
    EXPECT_TRUE(static_cast<bool>(is.good()));

    std::string header;
    std::getline(is, header);
    EXPECT_TRUE(static_cast<bool>(header == "CH1\tCH2\tCH3"));

    size_t rows = 0;
    std::string line;
    while (std::getline(is, line)) {
        if (line.empty()) {
            continue;
        }
        ++rows;
    }
    EXPECT_TRUE(static_cast<bool>(rows == 400));

    reader.close();
    safe_remove(src_path);
    safe_remove(tsv_path);
}

// 4. Exportação AMR binária proprietária e round-trip com AmrParser
void test_amr_export_and_roundtrip() {
    constexpr int FIXTURE_BLOCK_COUNT = 8;
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / "test_amr_src.lsrec";
    const std::filesystem::path amr_path = StreamingExportTest_temp_dir() / "test_amr_roundtrip.amr";
    safe_remove(src_path);
    safe_remove(amr_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0x03, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 250, 0x03)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Amr;

    auto res = exporter.export_to_file(reader, amr_path, opts);
    EXPECT_TRUE(static_cast<bool>(res.has_value()));
    EXPECT_TRUE(static_cast<bool>(res->samples_written_per_channel == 2000));
    EXPECT_TRUE(static_cast<bool>(res->active_channels_count == 2));

    // Validação de round-trip utilizando o AmrParser do LibreScope
    auto parse_res = core::AmrParser::parse_file(amr_path);
    EXPECT_TRUE(static_cast<bool>(parse_res.has_value()));
    const auto& doc = *parse_res;

    EXPECT_TRUE(static_cast<bool>(doc.format_type == core::AmrFormatType::StandardFloat));
    EXPECT_TRUE(static_cast<bool>(doc.channel_count == 2));
    EXPECT_TRUE(static_cast<bool>(doc.points_per_channel == 2000));
    EXPECT_TRUE(static_cast<bool>(doc.channels.size() == 2));
    EXPECT_TRUE(static_cast<bool>(doc.channels[0].samples.size() == 2000));
    EXPECT_TRUE(static_cast<bool>(doc.channels[1].samples.size() == 2000));
    EXPECT_TRUE(static_cast<bool>(doc.channels[0].calibration.max_voltage >= doc.channels[0].calibration.min_voltage));

    reader.close();
    safe_remove(src_path);
    safe_remove(amr_path);
}

// 5. Seleção de região fatiada e filtragem de máscara de canais
void test_region_selection_and_channel_mask() {
    constexpr int FIXTURE_BLOCK_COUNT = 20;
    constexpr int EXPORT_START_SAMPLE = 500;
    constexpr int EXPORT_SAMPLES = 1200;
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / "test_region_src.lsrec";
    const std::filesystem::path csv_path = StreamingExportTest_temp_dir() / "test_region_out.csv";
    safe_remove(src_path);
    safe_remove(csv_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 200, 0xFF)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));
    EXPECT_TRUE(static_cast<bool>(reader.total_samples_per_channel() == 4000));

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;
    opts.start_sample = EXPORT_START_SAMPLE;
    opts.sample_count = EXPORT_SAMPLES;
    constexpr int CH1_AND_CH3_MASK = 0x05;
    opts.channel_mask = CH1_AND_CH3_MASK;
    opts.time_reference = TimeReference::SampleIndex;

    auto res = exporter.export_to_file(reader, csv_path, opts);
    EXPECT_TRUE(static_cast<bool>(res.has_value()));
    EXPECT_TRUE(static_cast<bool>(res->samples_written_per_channel == 1200));
    EXPECT_TRUE(static_cast<bool>(res->active_channels_count == 2));

    std::ifstream is(csv_path);
    EXPECT_TRUE(static_cast<bool>(is.good()));

    std::string line;
    size_t count = 0;
    while (std::getline(is, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        if (line.find("SampleIndex") != std::string::npos) {
            EXPECT_TRUE(static_cast<bool>(line == "SampleIndex,CH1_V,CH3_V,Gap"));
            continue;
        }
        // Primeira linha de dados deve ter índice 500
        if (count == 0) {
            EXPECT_TRUE(static_cast<bool>(line.rfind("500,", 0) == 0));
        }
        ++count;
    }
    EXPECT_TRUE(static_cast<bool>(count == 1200));

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_path);
}

// 6. Cancelamento cooperativo e limpeza de arquivos parciais
void test_cooperative_cancellation_and_partial_cleanup() {
    constexpr int FIXTURE_BLOCK_COUNT = 50;
    constexpr int EXPORT_CHUNK_SAMPLES = 500;
    constexpr int CANCEL_AFTER_SAMPLES = 3000;
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / "test_cancel_src.lsrec";
    const std::filesystem::path csv_deleted = StreamingExportTest_temp_dir() / "test_cancel_del.csv";
    const std::filesystem::path csv_kept = StreamingExportTest_temp_dir() / "test_cancel_kept.csv";
    safe_remove(src_path);
    safe_remove(csv_deleted);
    safe_remove(csv_kept);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 200, 0x01)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));

    StreamingExporter exporter;
    const auto cancel_cb = [](const ExportProgress& prog) {
        return prog.samples_written < CANCEL_AFTER_SAMPLES;
    };

    // Caso A: keep_partial_on_error = false -> o arquivo parcial deve ser removido
    {
        ExportOptions opts;
        opts.format = ExportFileFormat::Csv;
        opts.chunk_samples = EXPORT_CHUNK_SAMPLES;
        opts.keep_partial_on_error = false;

        auto res = exporter.export_to_file(reader, csv_deleted, opts, cancel_cb);
        EXPECT_TRUE(static_cast<bool>(!res.has_value()));
        EXPECT_TRUE(static_cast<bool>(res.error() == core::DeviceError::OperationCancelled));
        // Arquivo parcial deve ter sido limpo
        EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(csv_deleted)));
    }

    // Caso B: keep_partial_on_error = true -> o arquivo parcial deve ser preservado
    {
        ExportOptions opts;
        opts.format = ExportFileFormat::Csv;
        opts.chunk_samples = EXPORT_CHUNK_SAMPLES;
        opts.keep_partial_on_error = true;

        auto res = exporter.export_to_file(reader, csv_kept, opts, cancel_cb);
        EXPECT_TRUE(static_cast<bool>(!res.has_value()));
        EXPECT_TRUE(static_cast<bool>(res.error() == core::DeviceError::OperationCancelled));
        // Arquivo parcial foi mantido propositalmente conforme a opção
        EXPECT_TRUE(static_cast<bool>(std::filesystem::exists(csv_kept)));
    }

    // A cancellation arriving after the final write must still prevent publication.
    std::atomic<bool> cancel_at_end{false};
    const auto late_cancel = exporter.export_to_file(
        reader, csv_deleted, ExportOptions{},
        [&](const ExportProgress &progress) {
            if (progress.samples_written == progress.total_samples) {
                cancel_at_end.store(true);
            }
            return true;
        },
        &cancel_at_end);
    EXPECT_TRUE(static_cast<bool>(cancel_at_end.load()));
    EXPECT_TRUE(static_cast<bool>(!late_cancel && late_cancel.error() == core::DeviceError::OperationCancelled));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(csv_deleted)));

    ExportOptions preserve_partial;
    preserve_partial.keep_partial_on_error = true;
    const auto cancelled_before_start = exporter.export_to_file(
        reader, csv_deleted, preserve_partial, {}, &cancel_at_end);
    EXPECT_TRUE(static_cast<bool>(!cancelled_before_start &&
                cancelled_before_start.error() == core::DeviceError::OperationCancelled));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(csv_deleted)));

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_deleted);
    safe_remove(csv_kept);
}

void test_csv_read_failure_after_completed_chunk() {
    const auto directory = StreamingExportTest_temp_dir() / "csv_read_failure";
    EXPECT_TRUE(static_cast<bool>(std::filesystem::create_directory(directory)));
    const auto source = directory / "source.lsrec";
    constexpr size_t chunk = 256;
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 50'000, 1, SampleStorageFormat::Float32_Volts)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, chunk, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(1, chunk, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(source)));
    reader.set_cache_memory_limit(0);
    {
        const auto payload = reader.index_entry(1).file_offset + sizeof(BlockHeader);
        std::fstream file(source, std::ios::binary | std::ios::in | std::ios::out);
        char byte{};
        file.seekg(payload);
        file.get(byte);
        EXPECT_TRUE(static_cast<bool>(file));
        file.seekp(payload);
        file.put(static_cast<char>(static_cast<unsigned char>(byte) ^ 1));
        file.close();
        EXPECT_TRUE(static_cast<bool>(file));
    }

    StreamingExporter exporter;
    ExportOptions options;
    options.chunk_samples = chunk;
    options.time_reference = TimeReference::SampleIndex;
    const auto output = directory / "output.csv";
    for (bool keep_partial : {false, true}) {
        options.keep_partial_on_error = keep_partial;
        uint64_t written = 0;
        const auto result = exporter.export_to_file(reader, output, options, [&](const ExportProgress& progress) {
            written = progress.samples_written;
            return true;
        });
        EXPECT_TRUE(static_cast<bool>(!result && result.error() == core::DeviceError::IoError && written == chunk));
        EXPECT_TRUE(static_cast<bool>(std::filesystem::exists(output) == keep_partial));
        if (keep_partial) {
            std::ifstream csv(output);
            size_t rows = 0;
            for (std::string line; std::getline(csv, line);) {
                if (line.empty() || line[0] < '0' || line[0] > '9') {
                    continue;
                }
                EXPECT_TRUE(static_cast<bool>(line.starts_with(std::to_string(rows) + ',')));
                ++rows;
            }
            EXPECT_TRUE(static_cast<bool>(rows == chunk));
        }
        const auto files = std::distance(std::filesystem::directory_iterator(directory),
                                        std::filesystem::directory_iterator{});
        EXPECT_TRUE(static_cast<bool>(files == (keep_partial ? 2 : 1)));
    }
}

// 7. Caminhos com caracteres Unicode e espacos no nome
void test_unicode_and_spaces_in_path() {
    constexpr int FIXTURE_BLOCK_COUNT = 5;
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / u8"test_unicode_波形.lsrec";
    const std::filesystem::path out_dir = StreamingExportTest_temp_dir() / u8"pasta com espaços e acentuação 波形";
    const std::filesystem::path out_path = out_dir / u8"exportação_gravação_áéíóú.csv";
    safe_remove(src_path);
    std::error_code ec;
    std::filesystem::remove_all(out_dir, ec);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 200, 0x01)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;

    auto res = exporter.export_to_file(reader, out_path, opts);
    EXPECT_TRUE(static_cast<bool>(res.has_value()));
    EXPECT_TRUE(static_cast<bool>(std::filesystem::exists(out_path)));
    EXPECT_TRUE(static_cast<bool>(std::filesystem::file_size(out_path) > 100));

    reader.close();
    safe_remove(src_path);
    std::filesystem::remove_all(out_dir, ec);
}

// 8. Streaming de dataset com memoria bounded
void test_large_streaming_bounded_memory() {
    constexpr int FIXTURE_BLOCK_COUNT = 50;
    constexpr int EXPORT_CHUNK_SAMPLES = 512;
    const std::filesystem::path src_path = StreamingExportTest_temp_dir() / "test_large_stream_src.lsrec";
    const std::filesystem::path csv_path = StreamingExportTest_temp_dir() / "test_large_stream_out.csv";
    safe_remove(src_path);
    safe_remove(csv_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        // 50 blocos de 500 amostras = 25.000 amostras
        for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, DEFAULT_FIXTURE_BATCH_SAMPLES, 0x01)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(src_path).has_value()));

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;
    opts.chunk_samples = EXPORT_CHUNK_SAMPLES;

    uint64_t callback_invocations = 0;
    auto prog_cb = [&](const ExportProgress& prog) -> bool {
        ++callback_invocations;
        EXPECT_TRUE(static_cast<bool>(prog.samples_written <= prog.total_samples));
        return true;
    };

    auto res = exporter.export_to_file(reader, csv_path, opts, prog_cb);
    EXPECT_TRUE(static_cast<bool>(res.has_value()));
    EXPECT_TRUE(static_cast<bool>(res->samples_written_per_channel == 25000));
    EXPECT_TRUE(static_cast<bool>(callback_invocations >= 48));

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_path);
}

} // namespace


class StreamingExportTest : public ::testing::Test {
protected:
    void SetUp() override {
        temp_ = std::make_unique<test::TempDirectory>();
        g_StreamingExportTest_dir = &temp_->path();
    }
    void TearDown() override {
        g_StreamingExportTest_dir = nullptr;
        temp_.reset();
    }
    std::unique_ptr<test::TempDirectory> temp_;
};

TEST_F(StreamingExportTest, ExportPreservesExistingPaths) {
    test_export_preserves_existing_paths();
}

TEST_F(StreamingExportTest, ExportNonfiniteSamples) {
    test_export_nonfinite_samples();
}

TEST_F(StreamingExportTest, ExportMixedSegmentLayout) {
    test_export_mixed_segment_layout();
}

TEST_F(StreamingExportTest, CsvHostTimeAndInternalGaps) {
    test_csv_host_time_and_internal_gaps();
}

TEST_F(StreamingExportTest, CsvHostTimeRegressionWithoutSampleGap) {
    test_csv_host_time_regression_without_sample_gap();
}

TEST_F(StreamingExportTest, ScopeCsvExportSelection) {
    test_scope_csv_export_selection();
}

TEST_F(StreamingExportTest, CsvNumericLocale) {
    test_csv_numeric_locale();
}

TEST_F(StreamingExportTest, ExportUnknownClock) {
    test_export_unknown_clock();
}

TEST_F(StreamingExportTest, TerminalGapExport) {
    test_terminal_gap_export();
}

TEST_F(StreamingExportTest, ExportStartingAtGapBoundary) {
    test_export_starting_at_gap_boundary();
}

TEST_F(StreamingExportTest, ExportResumedTerminalGapAfterEmptySegment) {
    test_export_resumed_terminal_gap_after_empty_segment();
}

TEST_F(StreamingExportTest, CsvExportCountsAndValues) {
    test_csv_export_counts_and_values();
}

TEST_F(StreamingExportTest, SingleChannelLegacyTsv) {
    test_single_channel_legacy_tsv();
}

TEST_F(StreamingExportTest, MultichannelLegacyTsv) {
    test_multichannel_legacy_tsv();
}

TEST_F(StreamingExportTest, AmrExportAndRoundtrip) {
    test_amr_export_and_roundtrip();
}

TEST_F(StreamingExportTest, RegionSelectionAndChannelMask) {
    test_region_selection_and_channel_mask();
}

TEST_F(StreamingExportTest, CooperativeCancellationAndPartialCleanup) {
    test_cooperative_cancellation_and_partial_cleanup();
}

TEST_F(StreamingExportTest, CsvReadFailureAfterCompletedChunk) {
    test_csv_read_failure_after_completed_chunk();
}

TEST_F(StreamingExportTest, UnicodeAndSpacesInPath) {
    test_unicode_and_spaces_in_path();
}

TEST_F(StreamingExportTest, LargeStreamingBoundedMemory) {
    test_large_streaming_bounded_memory();
}
