#include "temp_directory.hpp"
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

using namespace hantek;
using namespace hantek::recording;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... ";
    try {
        test_func();
        std::cout << "OK\n";
        ++passed_tests;
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    } catch (...) {
        std::cout << "FAILED: unknown exception\n";
    }
}

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            throw std::runtime_error(std::string("Assertion failed: ") + #cond + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

void safe_remove(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

core::SampleBatch make_batch(uint64_t seq, size_t points = 500, uint8_t channel_mask = 0xFF) {
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * 0.01;
    b.host_timestamp_ns = 1'000'000'000ULL + seq * 10'000'000ULL;
    b.sample_rate_hz = 50'000.0;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HardwareClock;
    for (size_t ch = 0; ch < 8; ++ch) {
        if (channel_mask & (1u << ch)) {
            b.channels[ch].resize(points);
            for (size_t i = 0; i < points; ++i) {
                b.channels[ch][i] = static_cast<float>((ch + 1) * 0.5f + std::sin((i + seq * points) * 0.01f));
            }
        }
    }
    return b;
}

void test_csv_numeric_locale() {
    const auto source = test::temp_directory() / "csv_numeric_locale.lsrec";
    const auto output = test::temp_directory() / "csv_numeric_locale.csv";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 50'000.0, 1, SampleStorageFormat::Float32_Volts));
    TEST_ASSERT(writer.write_batch(make_batch(0, 2, 1)));
    TEST_ASSERT(writer.close());
    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));

    struct CommaDecimal : std::numpunct<char> {
        char do_decimal_point() const override { return ','; }
    };
    struct RestoreLocale {
        std::locale previous;
        ~RestoreLocale() { std::locale::global(previous); }
    } restore{std::locale::global(std::locale(std::locale::classic(), new CommaDecimal))};

    ExportOptions options;
    options.float_precision = 150;
    StreamingExporter exporter;
    TEST_ASSERT(exporter.export_to_file(reader, output, options));
    std::ifstream csv(output);
    const std::string contents{std::istreambuf_iterator<char>(csv), {}};
    TEST_ASSERT(contents.find("# InitialSampleRateHz: 50000.000\n") != std::string::npos);
    TEST_ASSERT(contents.find("\n0.000000000,0.5") != std::string::npos);
}

void test_export_unknown_clock() {
    using core::TimeQuality;
    const auto source = test::temp_directory() / "unknown-clock.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 50'000.0, 1, SampleStorageFormat::Float32_Volts));
    auto batch = make_batch(0, 2, 1);
    batch.time_quality = TimeQuality::Unknown;
    TEST_ASSERT(writer.write_batch(batch) && writer.close());
    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    StreamingExporter exporter;
    const auto output = source.parent_path() / "unknown-clock.csv";
    auto result = exporter.export_to_file(reader, output);
    TEST_ASSERT(!result && result.error() == core::DeviceError::NotSupported);
    TEST_ASSERT(!std::filesystem::exists(output));

    ExportOptions options;
    options.time_reference = TimeReference::AbsoluteTimestamp;
    result = exporter.export_to_file(reader, output, options);
    TEST_ASSERT(result && result->duration_seconds == 0);
    std::ifstream csv(output);
    const std::string contents{std::istreambuf_iterator<char>(csv), {}};
    TEST_ASSERT(contents.find("\n1.000000000,0.50000,0\n,0.51000,0\n") != std::string::npos);
    TEST_ASSERT(contents.find("# SourceTimeQualityAtSampleIndex: 0 Unknown\n") != std::string::npos);
    options.time_reference = TimeReference::SampleIndex;
    const auto indexed = exporter.export_to_file(reader, source.parent_path() / "unknown-index.csv", options);
    TEST_ASSERT(indexed && indexed->samples_written_per_channel == 2 && indexed->duration_seconds == 0);
}

void test_terminal_gap_export() {
    const auto source = test::temp_directory() / "export_terminal.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 50'000, 1));
    TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
    TEST_ASSERT(writer.close(true));

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    StreamingExporter exporter;
    ExportOptions options;
    const auto csv = test::temp_directory() / "export_terminal.csv";
    const auto result = exporter.export_to_file(reader, csv, options);
    TEST_ASSERT(result && result->gaps_recorded == 1);
    std::ifstream exported(csv);
    const std::string contents((std::istreambuf_iterator<char>(exported)), {});
    TEST_ASSERT(contents.find("# TerminalGapAtSampleIndex: 12\n") != std::string::npos);

    for (auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        options.sample_count.reset();
        const auto output = test::temp_directory() /
            (format == ExportFileFormat::Amr ? "export_terminal.amr" : "export_terminal.tsv");
        const auto rejected = exporter.export_to_file(reader, output, options);
        TEST_ASSERT(!rejected && rejected.error() == core::DeviceError::NotSupported);
        TEST_ASSERT(!std::filesystem::exists(output));
        options.sample_count = 11;
        TEST_ASSERT(exporter.export_to_file(reader, output, options));
    }
}

void test_export_starting_at_gap_boundary() {
    const auto source = test::temp_directory() / "export_gap_boundary.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 50'000, 1));
    TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
    TEST_ASSERT(writer.write_batch(make_batch(2, 12, 1)));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    StreamingExporter exporter;
    ExportOptions options;
    options.start_sample = 12;
    const auto csv = test::temp_directory() / "export_gap_boundary.csv";
    const auto result = exporter.export_to_file(reader, csv, options);
    TEST_ASSERT(result && result->gaps_recorded == 1);
    std::ifstream exported(csv);
    std::string row;
    while (std::getline(exported, row) && row.starts_with('#')) {}
    TEST_ASSERT(row == "Time_s,CH1_V,Gap");
    TEST_ASSERT(std::getline(exported, row) && row.ends_with(",1"));

    options.include_gap_column = false;
    const auto comment_csv = test::temp_directory() / "export_gap_comments.csv";
    const auto commented = exporter.export_to_file(reader, comment_csv, options);
    TEST_ASSERT(commented && commented->gaps_recorded == 1);
    std::ifstream with_comment(comment_csv);
    bool saw_start = false;
    bool saw_size = false;
    while (std::getline(with_comment, row) && row.starts_with('#')) {
        saw_start |= row == "# StartSampleIndex: 12";
        saw_size |= row == "# SelectedSamplesPerChannel: 12";
    }
    TEST_ASSERT(saw_start && saw_size);
    TEST_ASSERT(row == "Time_s,CH1_V");
    TEST_ASSERT(std::getline(with_comment, row) && row == "# GapBeforeSampleIndex: 12");
    TEST_ASSERT(std::getline(with_comment, row) && row.starts_with("0.000000000,"));
    TEST_ASSERT(std::ranges::count(row, ',') == 1);

    for (auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto output = test::temp_directory() /
            (format == ExportFileFormat::Amr ? "export_gap_boundary.amr" : "export_gap_boundary.tsv");
        const auto rejected = exporter.export_to_file(reader, output, options);
        TEST_ASSERT(!rejected && rejected.error() == core::DeviceError::NotSupported);
        TEST_ASSERT(!std::filesystem::exists(output));
        options.start_sample = 13;
        TEST_ASSERT(exporter.export_to_file(reader, output, options));
        options.start_sample = 12;
    }
}

void test_export_resumed_terminal_gap_after_empty_segment() {
    const auto directory = test::temp_directory();
    const auto manifest = directory / "resume_empty_segment.json";
    {
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_name":"resume_first.lsrec"},{"file_name":"resume_empty.lsrec"},{"file_name":"resume_empty_clean.lsrec"},{"file_name":"resume_last.lsrec"}]})";
    }
    CaptureWriter writer;
    TEST_ASSERT(writer.open(directory / "resume_first.lsrec", 50'000, 1));
    TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
    TEST_ASSERT(writer.close(true));
    TEST_ASSERT(writer.open(directory / "resume_empty.lsrec", 50'000, 1));
    TEST_ASSERT(writer.close(true));
    TEST_ASSERT(writer.open(directory / "resume_empty_clean.lsrec", 50'000, 1));
    writer.enable_completion_trailer();
    TEST_ASSERT(writer.close());
    TEST_ASSERT(writer.open(directory / "resume_last.lsrec", 50'000, 1));
    TEST_ASSERT(writer.write_batch(make_batch(1, 12, 1)));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_session(manifest));
    TEST_ASSERT((reader.terminal_gap_offsets() == std::vector<uint64_t>{12}));
    TEST_ASSERT(!reader.has_terminal_gap_at_end());
    StreamingExporter exporter;
    const auto csv = directory / "resume_empty_segment.csv";
    const auto exported = exporter.export_to_file(reader, csv, {});
    TEST_ASSERT(exported && exported->gaps_recorded == 1 && exported->samples_written_per_channel == 24);
    std::ifstream input(csv);
    size_t terminal_comments = 0;
    size_t resumed_rows = 0;
    for (std::string line; std::getline(input, line);) {
        terminal_comments += line == "# TerminalGapAtSampleIndex: 12";
        resumed_rows += line.starts_with("0.000240000,") && line.ends_with(",1");
    }
    TEST_ASSERT(terminal_comments == 1 && resumed_rows == 1);
}

// 1. Comparação independente de contagens e valores no formato CSV
void test_csv_host_time_and_internal_gaps() {
    const auto source = test::temp_directory() / "time_and_gaps.lsrec";
    const auto csv = test::temp_directory() / "time_and_gaps.csv";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 1000.0, 1));
    for (const uint64_t sequence : {0, 2, 4}) {
        auto batch = make_batch(sequence, 150, 1);
        batch.host_timestamp_ns = 1'700'000'000'123'456'789ULL + sequence * 100'000'000;
        TEST_ASSERT(writer.write_batch(batch));
    }
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    StreamingExporter exporter;
    ExportOptions options;
    options.time_reference = TimeReference::AbsoluteTimestamp;
    options.start_sample = 10;
    options.chunk_samples = 256;
    const auto result = exporter.export_to_file(reader, csv, options);
    TEST_ASSERT(result && result->gaps_recorded == 2);
    std::ifstream input(csv);
    std::vector<std::string> gaps;
    std::string first_time;
    bool clock_domain_disclosed = false;
    for (std::string line; std::getline(input, line);) {
        if (line.starts_with("# TimeReference: AbsoluteTimestamp"))
            clock_domain_disclosed = line.find("clock domain unspecified") != std::string::npos;
        if (line.empty() || line[0] < '0' || line[0] > '9') continue;
        const auto time = line.substr(0, line.find(','));
        if (first_time.empty()) first_time = time;
        if (line.ends_with(",1")) gaps.push_back(time);
    }
    TEST_ASSERT(first_time == "1700000000.133456789");
    TEST_ASSERT(clock_domain_disclosed);
    TEST_ASSERT((gaps == std::vector<std::string>{"1700000000.323456789", "1700000000.523456789"}));

    // The second gap starts a new chunk at 290, but falls inside one at 256.
    options.time_reference = TimeReference::RelativeSeconds;
    const auto relative_csv = source.parent_path() / "time_and_gaps_relative.csv";
    const auto relative = exporter.export_to_file(reader, relative_csv, options);
    TEST_ASSERT(relative && relative->gaps_recorded == 2 && relative->samples_written_per_channel == 440);
    options.chunk_samples = 290;
    const auto boundary_csv = source.parent_path() / "time_and_gaps_chunk_boundary.csv";
    const auto boundary = exporter.export_to_file(reader, boundary_csv, options);
    TEST_ASSERT(boundary && boundary->gaps_recorded == 2 && boundary->samples_written_per_channel == 440);

    std::ifstream relative_input(relative_csv, std::ios::binary);
    std::ifstream boundary_input(boundary_csv, std::ios::binary);
    TEST_ASSERT(relative_input && boundary_input);
    const std::string relative_text((std::istreambuf_iterator<char>(relative_input)), {});
    const std::string boundary_text((std::istreambuf_iterator<char>(boundary_input)), {});
    TEST_ASSERT(relative_text == boundary_text);
    std::istringstream lines(relative_text);
    gaps.clear();
    first_time.clear();
    for (std::string line; std::getline(lines, line);) {
        if (line.empty() || line[0] < '0' || line[0] > '9') continue;
        const auto time = line.substr(0, line.find(','));
        if (first_time.empty()) first_time = time;
        if (line.ends_with(",1")) gaps.push_back(time);
    }
    TEST_ASSERT(first_time == "0.000000000");
    TEST_ASSERT((gaps == std::vector<std::string>{"0.140000000", "0.290000000"}));
}

void test_csv_host_time_regression_without_sample_gap() {
    const auto source = test::temp_directory() / "host_time_overlap.lsrec";
    const auto csv = test::temp_directory() / "host_time_overlap.csv";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 1000.0, 1));
    writer.enable_completion_trailer(true);
    auto first = make_batch(0, 256, 1);
    first.host_timestamp_ns = 1'000'000'000;
    TEST_ASSERT(writer.write_batch(first));
    auto second = make_batch(1, 2, 1);
    second.host_timestamp_ns = 1'254'500'000;
    second.time_quality = core::TimeQuality::HostMonotonic;
    TEST_ASSERT(writer.write_batch(second));
    TEST_ASSERT(writer.close());

    CaptureReader sequential;
    TEST_ASSERT(sequential.open(source));
    const auto audit = sequential.audit_integrity();
    TEST_ASSERT(audit.status == CaptureIntegrityStatus::Complete && audit.gaps_detected == 0);
    TEST_ASSERT(audit.estimated_host_time_regressions == 1);
    TEST_ASSERT(audit.block_timestamp_regressions == 0);
    TEST_ASSERT(audit.max_estimated_host_time_regression_ns == 500'000);
    TEST_ASSERT(audit.last_estimated_sample_host_time_ns == 1'255'500'000);

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    ExportOptions options;
    options.time_reference = TimeReference::AbsoluteTimestamp;
    options.chunk_samples = 256;
    const auto result = StreamingExporter{}.export_to_file(reader, csv, options);
    TEST_ASSERT(result && result->gaps_recorded == 0);
    TEST_ASSERT(result->host_time_regressions == 1);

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
            TEST_ASSERT(line == "# HostTimeRegressionAtSampleIndex: 256");
            TEST_ASSERT(previous.starts_with("1.255000000,") && previous.ends_with(",0"));
            TEST_ASSERT(std::getline(input, line));
            TEST_ASSERT(line.starts_with("1.254500000,") && line.ends_with(",0"));
        }
        previous = line;
    }
    TEST_ASSERT(markers == 1);
    TEST_ASSERT((time_quality == std::vector<std::string>{
        "# SourceTimeQualityAtSampleIndex: 0 HardwareClock",
        "# SourceTimeQualityAtSampleIndex: 256 HostMonotonic"}));
}

void test_scope_csv_export_selection() {
    const auto directory = test::temp_directory();
    const auto input = directory / "scope-selection.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(input, 1000.0, 1));
    auto first = make_batch(0, 4, 1);
    first.channels[0] = {-0.8f, -0.6f, 0.6f, 0.8f};
    TEST_ASSERT(writer.write_batch(first));
    TEST_ASSERT(writer.write_batch(make_batch(2, 2, 1)));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(input));
    ExportOptions options;
    options.format = ExportFileFormat::ScopeCsv;
    options.scope_csv_settings = {0.0005, 0, 6};
    options.sample_count = 4;
    const auto output = directory / "scope-selection.csv";
    StreamingExporter exporter;
    const auto result = exporter.export_to_file(reader, output, options);
    TEST_ASSERT(result && result->samples_written_per_channel == 4);
    const auto csv = storage::read_scope_csv(output);
    TEST_ASSERT(csv && csv->samples == first.channels[0] && csv->probe_index == 0 && csv->volt_div_index == 6);
    TEST_ASSERT(std::abs(csv->clock_setting_seconds - 0.0005) < 1e-12);
    options.start_sample = 1;
    for (const auto count : {2, 3}) {
        options.sample_count = count;
        const auto slice_path = directory / ("scope-slice-" + std::to_string(count) + ".csv");
        const auto slice = exporter.export_to_file(reader, slice_path, options);
        TEST_ASSERT(slice && slice->samples_written_per_channel == static_cast<uint64_t>(count));
        const auto imported = storage::read_scope_csv(slice_path);
        const auto begin = first.channels[0].begin() + 1;
        TEST_ASSERT(imported && imported->samples == std::vector<float>(begin, begin + count));
    }
    options.sample_count = 1;
    const auto single_path = directory / "scope-single.csv";
    const auto single = exporter.export_to_file(reader, single_path, options);
    TEST_ASSERT(!single && single.error() == core::DeviceError::InvalidParameter);
    TEST_ASSERT(!std::filesystem::exists(single_path));
    options.start_sample.reset();
    options.sample_count.reset();
    const auto rejected_path = directory / "scope-gap.csv";
    const auto rejected = exporter.export_to_file(reader, rejected_path, options);
    TEST_ASSERT(!rejected && rejected.error() == core::DeviceError::NotSupported);
    TEST_ASSERT(!std::filesystem::exists(rejected_path));
    options.sample_count = 4;
    options.scope_csv_settings->volt_div_index = 0;
    const auto overflow = exporter.export_to_file(reader, rejected_path, options);
    TEST_ASSERT(!overflow && overflow.error() == core::DeviceError::NotSupported);
    TEST_ASSERT(!std::filesystem::exists(rejected_path));
    options.scope_csv_settings->probe_index = 1;
    TEST_ASSERT(exporter.export_to_file(reader, directory / "scope-attenuated.csv", options));
    options.scope_csv_settings->seconds_per_division = 0.00055;
    const auto unsupported_clock = exporter.export_to_file(reader, rejected_path, options);
    TEST_ASSERT(!unsupported_clock && unsupported_clock.error() == core::DeviceError::InvalidParameter);
    TEST_ASSERT(!std::filesystem::exists(rejected_path));
}

void test_export_mixed_segment_layout() {
    const auto directory = test::temp_directory();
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
        TEST_ASSERT(writer.open(directory / "mixed_empty.lsrec", 8000.0, 0x80));
        TEST_ASSERT(writer.close());
    }
    for (int segment = 0; segment < 2; ++segment) {
        const uint8_t mask = segment == 0 ? 1 : 2;
        const auto rate = segment == 0 ? 1000.0 : 2000.0;
        CaptureWriter writer;
        TEST_ASSERT(writer.open(directory / (segment == 0 ? first_name : u8"mixed_b.lsrec"),
                                rate, mask, SampleStorageFormat::Float32_Volts, 0, segment));
        auto batch = make_batch(segment, 2, mask);
        batch.host_timestamp_ns = segment == 0 ? 2'000'000'000ULL : 1'000'000'000ULL;
        batch.channels[segment].assign(2, 1.0f + segment);
        TEST_ASSERT(writer.write_batch(batch));
        TEST_ASSERT(writer.close());
    }
    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_session(manifest));
    TEST_ASSERT(reader.sample_rate_hz() == 1000.0);
    TEST_ASSERT(reader.channel_mask() == 0x03);
    TEST_ASSERT(reader.seek_by_timestamp(1'500'000'000) == 1);
    TEST_ASSERT(reader.seek_by_timestamp(2'000'000'000) == 0);
    TEST_ASSERT(reader.seek_by_sample_index(0) == 0);
    TEST_ASSERT(reader.seek_by_sample_index(2) == 1);
    TEST_ASSERT(std::abs(reader.total_duration_seconds() - 0.003) < 1e-12);
    TEST_ASSERT(reader.seek_by_elapsed_seconds(0.0) == 0);
    TEST_ASSERT(reader.seek_by_elapsed_seconds(0.0019) == 0);
    TEST_ASSERT(reader.seek_by_elapsed_seconds(0.002) == 1);
    TEST_ASSERT(reader.seek_by_elapsed_seconds(0.0029) == 1);
    TEST_ASSERT(!reader.seek_by_elapsed_seconds(0.003));
    TEST_ASSERT(!reader.seek_by_elapsed_seconds(-1));
    for (size_t ch = 0; ch < 2; ++ch) {
        std::vector<float> lows, highs;
        std::vector<bool> gaps;
        const auto volts = static_cast<float>(ch + 1);
        reader.get_session_envelope(ch, lows, highs, 2, &gaps);
        TEST_ASSERT(lows.size() == 2 && highs.size() == 2);
        TEST_ASSERT(lows[ch] == volts && highs[ch] == volts);
        TEST_ASSERT(std::isnan(lows[1 - ch]) && std::isnan(highs[1 - ch]));
        TEST_ASSERT((gaps == std::vector<bool>{false, true}));
        reader.get_session_envelope(ch, lows, highs, 1, &gaps);
        TEST_ASSERT((lows == std::vector<float>{volts}));
        TEST_ASSERT((highs == std::vector<float>{volts}));
        TEST_ASSERT((gaps == std::vector<bool>{true}));
    }
    StreamingExporter exporter;
    ExportOptions options;
    const auto csv = directory / "mixed_layout.csv";
    const auto result = exporter.export_to_file(reader, csv, options);
    TEST_ASSERT(result && result->active_channels_count == 2 && result->samples_written_per_channel == 4);
    TEST_ASSERT(result->gaps_recorded == 1);
    TEST_ASSERT(std::abs(result->duration_seconds - 0.003) < 1e-12);
    std::ifstream input(csv);
    std::vector<std::string> rows;
    bool saw_rate_change = false;
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line[0] == '0') rows.push_back(line);
        saw_rate_change |= line == "# SampleRateHzAtSampleIndex: 2 2000.000000000";
    }
    TEST_ASSERT(saw_rate_change);
    TEST_ASSERT((rows == std::vector<std::string>{
        "0.000000000,1.00000,,0", "0.001000000,1.00000,,0",
        "0.002000000,,2.00000,1", "0.002500000,,2.00000,0"}));
    const auto cropped_csv = directory / "mixed_layout_cropped.csv";
    options.start_sample = 3;
    TEST_ASSERT(exporter.export_to_file(reader, cropped_csv, options));
    std::ifstream cropped_input(cropped_csv);
    const std::string cropped_contents{std::istreambuf_iterator<char>(cropped_input), {}};
    TEST_ASSERT(cropped_contents.contains("# InitialSampleRateHz: 2000.000\n"));
    TEST_ASSERT(!cropped_contents.contains("# SampleRateHzAtSampleIndex:"));
    options.start_sample = 0;
    for (const auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto legacy = directory / (format == ExportFileFormat::Amr ? "mixed.amr" : "mixed.tsv");
        const auto unsupported = exporter.export_to_file(reader, legacy, options);
        TEST_ASSERT(!unsupported && unsupported.error() == core::DeviceError::NotSupported);
        TEST_ASSERT(!std::filesystem::exists(legacy));
        options.start_sample = 3;
        const auto cropped = exporter.export_to_file(reader, legacy, options);
        TEST_ASSERT(cropped && cropped->samples_written_per_channel == 1 && cropped->active_channels_count == 1);
        if (format == ExportFileFormat::LegacyTsv) {
            std::ifstream exported(legacy);
            const std::string contents((std::istreambuf_iterator<char>(exported)), {});
            TEST_ASSERT(contents.find("#CLOCK=0.000500000\n") != std::string::npos);
        }
        options.start_sample = 0;
    }
}

void test_export_preserves_existing_paths() {
    const auto directory = test::temp_directory();
    const auto source = directory / "protected_export_source.lsrec";
    const auto destination = directory / "protected_export_destination";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 1000, 1));
    TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
    TEST_ASSERT(writer.close());
    std::ofstream(destination, std::ios::binary) << "existing output";
    auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    const auto original = read_bytes(source);
    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    StreamingExporter exporter;
    ExportOptions options;
    for (const auto format : {ExportFileFormat::Csv, ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        TEST_ASSERT(!exporter.export_to_file(reader, destination, options));
        TEST_ASSERT(read_bytes(destination) == "existing output");
        TEST_ASSERT(!exporter.export_to_file(reader, directory / "." / source.filename(), options));
        TEST_ASSERT(read_bytes(source) == original);
    }

    const auto race = directory / "export_racing_destination";
    options.format = ExportFileFormat::Csv;
    const auto failed = exporter.export_to_file(reader, race, options, [&](const ExportProgress&) {
        std::ofstream(race, std::ios::binary) << "created during export";
        return true;
    });
    TEST_ASSERT(!failed);
    TEST_ASSERT(read_bytes(race) == "created during export");
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        TEST_ASSERT(!entry.path().filename().string().starts_with(".librescope-output-"));

}

void test_export_nonfinite_samples() {
    const auto directory = test::temp_directory();
    const auto source = directory / "nonfinite.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 1000, 1));
    auto batch = make_batch(0, 4, 1);
    batch.channels[0] = {1.0f, std::numeric_limits<float>::infinity(),
                         std::numeric_limits<float>::quiet_NaN(), 4.0f};
    TEST_ASSERT(writer.write_batch(batch) && writer.close());
    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    StreamingExporter exporter;
    ExportOptions options;
    options.time_reference = TimeReference::SampleIndex;
    const auto csv = directory / "nonfinite.csv";
    TEST_ASSERT(exporter.export_to_file(reader, csv, options));
    std::ifstream input(csv);
    std::vector<std::string> rows;
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.front() >= '0' && line.front() <= '3') rows.push_back(line);
    }
    TEST_ASSERT((rows == std::vector<std::string>{"0,1.00000,0", "1,,0", "2,,0", "3,4.00000,0"}));
    for (const auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto dest = directory / (format == ExportFileFormat::LegacyTsv ? "nonfinite.txt" : "nonfinite.amr");
        const auto exported = exporter.export_to_file(reader, dest, options);
        TEST_ASSERT(!exported && exported.error() == core::DeviceError::NotSupported);
        TEST_ASSERT(!std::filesystem::exists(dest));
    }
}

void test_csv_export_counts_and_values() {
    const std::filesystem::path src_path = test::temp_directory() / "test_exp_src.lsrec";
    const std::filesystem::path csv_path = test::temp_directory() / "test_exp_out.csv";
    safe_remove(src_path);
    safe_remove(csv_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0x03, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 10; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 200, 0x03)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());
    TEST_ASSERT(reader.total_samples_per_channel() == 2000);

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;
    opts.time_reference = TimeReference::RelativeSeconds;
    opts.include_gap_column = true;

    auto res = exporter.export_to_file(reader, csv_path, opts);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(res->samples_written_per_channel == 2000);
    TEST_ASSERT(res->active_channels_count == 2);
    TEST_ASSERT(res->bytes_written > 0);
    TEST_ASSERT(std::filesystem::exists(csv_path));

    // Valida o conteúdo linha por linha
    std::ifstream is(csv_path);
    TEST_ASSERT(is.good());

    std::string line;
    size_t header_lines = 0;
    size_t data_rows = 0;

    while (std::getline(is, line)) {
        if (line.empty()) continue;
        if (line[0] == '#') {
            ++header_lines;
            continue;
        }
        if (line.find("Time_s") != std::string::npos) {
            TEST_ASSERT(line == "Time_s,CH1_V,CH2_V,Gap");
            continue;
        }
        ++data_rows;
    }

    TEST_ASSERT(header_lines >= 5);
    TEST_ASSERT(data_rows == 2000);

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_path);
}

// 2. Exportação de canal único compatível com o formato Scope.exe (.txt)
void test_single_channel_legacy_tsv() {
    const std::filesystem::path src_path = test::temp_directory() / "test_tsv_src.lsrec";
    const std::filesystem::path tsv_path = test::temp_directory() / "test_tsv_ch1.txt";
    safe_remove(src_path);
    safe_remove(tsv_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 5; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 100, 0x01)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::LegacyTsv;

    auto res = exporter.export_to_file(reader, tsv_path, opts);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(res->samples_written_per_channel == 500);
    TEST_ASSERT(res->active_channels_count == 1);

    std::ifstream is(tsv_path);
    TEST_ASSERT(is.good());

    std::string line;
    std::getline(is, line);
    TEST_ASSERT(line == "#CHANNEL:CH1");
    std::getline(is, line);
    TEST_ASSERT(line.rfind("#CLOCK=", 0) == 0);
    std::getline(is, line);
    TEST_ASSERT(line == "#SIZE=500");
    std::getline(is, line);
    TEST_ASSERT(line == "#PROBE=1");
    std::getline(is, line);
    TEST_ASSERT(line == "#VOLTDIV=1.0000");
    std::getline(is, line);
    TEST_ASSERT(line == "#UNITS:V");

    size_t sample_count = 0;
    while (std::getline(is, line)) {
        if (line.empty()) continue;
        ++sample_count;
    }
    TEST_ASSERT(sample_count == 500);

    reader.close();
    safe_remove(src_path);
    safe_remove(tsv_path);
}

// 3. Exportação multicanal tab-separated (.tsv)
void test_multichannel_legacy_tsv() {
    const std::filesystem::path src_path = test::temp_directory() / "test_tsv_multi_src.lsrec";
    const std::filesystem::path tsv_path = test::temp_directory() / "test_tsv_multi.tsv";
    safe_remove(src_path);
    safe_remove(tsv_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0x07, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 4; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 100, 0x07)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::LegacyTsv;

    auto res = exporter.export_to_file(reader, tsv_path, opts);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(res->samples_written_per_channel == 400);
    TEST_ASSERT(res->active_channels_count == 3);

    std::ifstream is(tsv_path);
    TEST_ASSERT(is.good());

    std::string header;
    std::getline(is, header);
    TEST_ASSERT(header == "CH1\tCH2\tCH3");

    size_t rows = 0;
    std::string line;
    while (std::getline(is, line)) {
        if (line.empty()) continue;
        ++rows;
    }
    TEST_ASSERT(rows == 400);

    reader.close();
    safe_remove(src_path);
    safe_remove(tsv_path);
}

// 4. Exportação AMR binária proprietária e round-trip com AmrParser
void test_amr_export_and_roundtrip() {
    const std::filesystem::path src_path = test::temp_directory() / "test_amr_src.lsrec";
    const std::filesystem::path amr_path = test::temp_directory() / "test_amr_roundtrip.amr";
    safe_remove(src_path);
    safe_remove(amr_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0x03, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 8; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 250, 0x03)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Amr;

    auto res = exporter.export_to_file(reader, amr_path, opts);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(res->samples_written_per_channel == 2000);
    TEST_ASSERT(res->active_channels_count == 2);

    // Validação de round-trip utilizando o AmrParser do LibreScope
    auto parse_res = core::AmrParser::parse_file(amr_path);
    TEST_ASSERT(parse_res.has_value());
    const auto& doc = *parse_res;

    TEST_ASSERT(doc.format_type == core::AmrFormatType::StandardFloat);
    TEST_ASSERT(doc.channel_count == 2);
    TEST_ASSERT(doc.points_per_channel == 2000);
    TEST_ASSERT(doc.channels.size() == 2);
    TEST_ASSERT(doc.channels[0].samples.size() == 2000);
    TEST_ASSERT(doc.channels[1].samples.size() == 2000);
    TEST_ASSERT(doc.channels[0].calibration.max_voltage >= doc.channels[0].calibration.min_voltage);

    reader.close();
    safe_remove(src_path);
    safe_remove(amr_path);
}

// 5. Seleção de região fatiada e filtragem de máscara de canais
void test_region_selection_and_channel_mask() {
    const std::filesystem::path src_path = test::temp_directory() / "test_region_src.lsrec";
    const std::filesystem::path csv_path = test::temp_directory() / "test_region_out.csv";
    safe_remove(src_path);
    safe_remove(csv_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 20; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 200, 0xFF)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());
    TEST_ASSERT(reader.total_samples_per_channel() == 4000);

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;
    opts.start_sample = 500;
    opts.sample_count = 1200;
    opts.channel_mask = 0x05; // CH1 (bit 0) e CH3 (bit 2)
    opts.time_reference = TimeReference::SampleIndex;

    auto res = exporter.export_to_file(reader, csv_path, opts);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(res->samples_written_per_channel == 1200);
    TEST_ASSERT(res->active_channels_count == 2);

    std::ifstream is(csv_path);
    TEST_ASSERT(is.good());

    std::string line;
    size_t count = 0;
    while (std::getline(is, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (line.find("SampleIndex") != std::string::npos) {
            TEST_ASSERT(line == "SampleIndex,CH1_V,CH3_V,Gap");
            continue;
        }
        // Primeira linha de dados deve ter índice 500
        if (count == 0) {
            TEST_ASSERT(line.rfind("500,", 0) == 0);
        }
        ++count;
    }
    TEST_ASSERT(count == 1200);

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_path);
}

// 6. Cancelamento cooperativo e limpeza de arquivos parciais
void test_cooperative_cancellation_and_partial_cleanup() {
    const std::filesystem::path src_path = test::temp_directory() / "test_cancel_src.lsrec";
    const std::filesystem::path csv_deleted = test::temp_directory() / "test_cancel_del.csv";
    const std::filesystem::path csv_kept = test::temp_directory() / "test_cancel_kept.csv";
    safe_remove(src_path);
    safe_remove(csv_deleted);
    safe_remove(csv_kept);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 50; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 200, 0x01)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());

    StreamingExporter exporter;

    // Caso A: keep_partial_on_error = false -> o arquivo parcial deve ser removido
    {
        ExportOptions opts;
        opts.format = ExportFileFormat::Csv;
        opts.chunk_samples = 500;
        opts.keep_partial_on_error = false;

        auto cancel_cb = [](const ExportProgress& prog) -> bool {
            return (prog.samples_written < 3000); // Cancela na 6ª iteração
        };

        auto res = exporter.export_to_file(reader, csv_deleted, opts, cancel_cb);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == core::DeviceError::OperationCancelled);
        // Arquivo parcial deve ter sido limpo
        TEST_ASSERT(!std::filesystem::exists(csv_deleted));
    }

    // Caso B: keep_partial_on_error = true -> o arquivo parcial deve ser preservado
    {
        ExportOptions opts;
        opts.format = ExportFileFormat::Csv;
        opts.chunk_samples = 500;
        opts.keep_partial_on_error = true;

        auto cancel_cb = [](const ExportProgress& prog) -> bool {
            return (prog.samples_written < 3000);
        };

        auto res = exporter.export_to_file(reader, csv_kept, opts, cancel_cb);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == core::DeviceError::OperationCancelled);
        // Arquivo parcial foi mantido propositalmente conforme a opção
        TEST_ASSERT(std::filesystem::exists(csv_kept));
    }

    // A cancellation arriving after the final write must still prevent publication.
    std::atomic<bool> cancel_at_end{false};
    const auto late_cancel = exporter.export_to_file(reader, csv_deleted, ExportOptions{},
        [&](const ExportProgress& progress) {
            if (progress.samples_written == progress.total_samples) cancel_at_end.store(true);
            return true;
        }, &cancel_at_end);
    TEST_ASSERT(cancel_at_end.load());
    TEST_ASSERT(!late_cancel && late_cancel.error() == core::DeviceError::OperationCancelled);
    TEST_ASSERT(!std::filesystem::exists(csv_deleted));

    ExportOptions preserve_partial;
    preserve_partial.keep_partial_on_error = true;
    const auto cancelled_before_start = exporter.export_to_file(
        reader, csv_deleted, preserve_partial, {}, &cancel_at_end);
    TEST_ASSERT(!cancelled_before_start &&
                cancelled_before_start.error() == core::DeviceError::OperationCancelled);
    TEST_ASSERT(!std::filesystem::exists(csv_deleted));

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_deleted);
    safe_remove(csv_kept);
}

void test_csv_read_failure_after_completed_chunk() {
    const auto directory = test::temp_directory() / "csv_read_failure";
    TEST_ASSERT(std::filesystem::create_directory(directory));
    const auto source = directory / "source.lsrec";
    constexpr size_t chunk = 256;
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 50'000, 1, SampleStorageFormat::Float32_Volts));
    TEST_ASSERT(writer.write_batch(make_batch(0, chunk, 1)));
    TEST_ASSERT(writer.write_batch(make_batch(1, chunk, 1)));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(source));
    reader.set_cache_memory_limit(0);
    {
        const auto payload = reader.index_entry(1).file_offset + sizeof(BlockHeader);
        std::fstream file(source, std::ios::binary | std::ios::in | std::ios::out);
        char byte{};
        file.seekg(payload);
        file.get(byte);
        TEST_ASSERT(file);
        file.seekp(payload);
        file.put(static_cast<char>(static_cast<unsigned char>(byte) ^ 1));
        file.close();
        TEST_ASSERT(file);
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
        TEST_ASSERT(!result && result.error() == core::DeviceError::IoError && written == chunk);
        TEST_ASSERT(std::filesystem::exists(output) == keep_partial);
        if (keep_partial) {
            std::ifstream csv(output);
            size_t rows = 0;
            for (std::string line; std::getline(csv, line);) {
                if (line.empty() || line[0] < '0' || line[0] > '9') continue;
                TEST_ASSERT(line.starts_with(std::to_string(rows) + ','));
                ++rows;
            }
            TEST_ASSERT(rows == chunk);
        }
        const auto files = std::distance(std::filesystem::directory_iterator(directory),
                                        std::filesystem::directory_iterator{});
        TEST_ASSERT(files == (keep_partial ? 2 : 1));
    }
}

// 7. Caminhos com caracteres Unicode e espacos no nome
void test_unicode_and_spaces_in_path() {
    const std::filesystem::path src_path = test::temp_directory() / u8"test_unicode_波形.lsrec";
    const std::filesystem::path out_dir = test::temp_directory() / u8"pasta com espaços e acentuação 波形";
    const std::filesystem::path out_path = out_dir / u8"exportação_gravação_áéíóú.csv";
    safe_remove(src_path);
    std::error_code ec;
    std::filesystem::remove_all(out_dir, ec);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 5; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 200, 0x01)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;

    auto res = exporter.export_to_file(reader, out_path, opts);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(std::filesystem::exists(out_path));
    TEST_ASSERT(std::filesystem::file_size(out_path) > 100);

    reader.close();
    safe_remove(src_path);
    std::filesystem::remove_all(out_dir, ec);
}

// 8. Streaming de dataset com memoria bounded
void test_large_streaming_bounded_memory() {
    const std::filesystem::path src_path = test::temp_directory() / "test_large_stream_src.lsrec";
    const std::filesystem::path csv_path = test::temp_directory() / "test_large_stream_out.csv";
    safe_remove(src_path);
    safe_remove(csv_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(src_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        // 50 blocos de 500 amostras = 25.000 amostras
        for (uint64_t i = 0; i < 50; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 500, 0x01)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(src_path).has_value());

    StreamingExporter exporter;
    ExportOptions opts;
    opts.format = ExportFileFormat::Csv;
    opts.chunk_samples = 512; // Pequenos chunks demonstrando streaming O(1)

    uint64_t callback_invocations = 0;
    auto prog_cb = [&](const ExportProgress& prog) -> bool {
        ++callback_invocations;
        TEST_ASSERT(prog.samples_written <= prog.total_samples);
        return true;
    };

    auto res = exporter.export_to_file(reader, csv_path, opts, prog_cb);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(res->samples_written_per_channel == 25000);
    TEST_ASSERT(callback_invocations >= 48);

    reader.close();
    safe_remove(src_path);
    safe_remove(csv_path);
}

} // namespace

int main() {
    std::cout << "=== TestStreamingExport (G19) ===\n";
    run_test("test_export_preserves_existing_paths", test_export_preserves_existing_paths);
    run_test("test_export_nonfinite_samples", test_export_nonfinite_samples);
    run_test("test_export_mixed_segment_layout", test_export_mixed_segment_layout);
    run_test("test_csv_host_time_and_internal_gaps", test_csv_host_time_and_internal_gaps);
    run_test("test_csv_host_time_regression_without_sample_gap", test_csv_host_time_regression_without_sample_gap);
    run_test("test_scope_csv_export_selection", test_scope_csv_export_selection);
    run_test("test_csv_numeric_locale", test_csv_numeric_locale);
    run_test("test_export_unknown_clock", test_export_unknown_clock);
    run_test("test_terminal_gap_export", test_terminal_gap_export);
    run_test("test_export_starting_at_gap_boundary", test_export_starting_at_gap_boundary);
    run_test("test_export_resumed_terminal_gap_after_empty_segment", test_export_resumed_terminal_gap_after_empty_segment);
    run_test("test_csv_export_counts_and_values", test_csv_export_counts_and_values);
    run_test("test_single_channel_legacy_tsv", test_single_channel_legacy_tsv);
    run_test("test_multichannel_legacy_tsv", test_multichannel_legacy_tsv);
    run_test("test_amr_export_and_roundtrip", test_amr_export_and_roundtrip);
    run_test("test_region_selection_and_channel_mask", test_region_selection_and_channel_mask);
    run_test("test_cooperative_cancellation_and_partial_cleanup", test_cooperative_cancellation_and_partial_cleanup);
    run_test("test_csv_read_failure_after_completed_chunk", test_csv_read_failure_after_completed_chunk);
    run_test("test_unicode_and_spaces_in_path", test_unicode_and_spaces_in_path);
    run_test("test_large_streaming_bounded_memory", test_large_streaming_bounded_memory);

    std::cout << "\nResultado: " << passed_tests << "/" << total_tests << " testes passaram com sucesso.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
