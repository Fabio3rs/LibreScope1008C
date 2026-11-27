#include "temp_directory.hpp"
#include <iostream>
#include <fstream>
#include <vector>
#include <filesystem>
#include <chrono>
#include <thread>
#include <cassert>
#include <cmath>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"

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
                // Onda senoidal com amplitude diferente por canal
                b.channels[ch][i] = static_cast<float>((ch + 1) * std::sin((i + seq * points) * 0.05));
            }
        }
    }
    return b;
}

void test_overview_extrema_across_payload_chunks() {
    const auto path = test::temp_directory() / "chunked_overview.lsrec";
    constexpr uint8_t mask = 0x05;
    constexpr size_t points = 17'000;
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000, mask));
    auto batch = make_batch(0, points, mask);
    batch.channels[0].assign(points, 0.0f);
    batch.channels[2].assign(points, 4.0f);
    batch.channels[0][16'383] = -8.0f;
    batch.channels[0][16'384] = 19.0f;
    batch.channels[0].back() = std::numeric_limits<float>::quiet_NaN();
    batch.channels[2].front() = -3.0f;
    batch.channels[2].back() = 27.0f;
    TEST_ASSERT(writer.write_batch(batch));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(path));
    const auto entry = reader.index_entry(0);
    TEST_ASSERT(entry.min_volts[0] == -8.0f && entry.max_volts[0] == 19.0f);
    TEST_ASSERT(std::isnan(entry.min_volts[1]) && std::isnan(entry.max_volts[1]));
    TEST_ASSERT(entry.min_volts[2] == -3.0f && entry.max_volts[2] == 27.0f);
    reader.set_cache_memory_limit(4096);
    std::vector<CaptureWindowSpan> spans;
    const auto window = reader.read_window(16'383, 2, 0, &spans, 0x01);
    TEST_ASSERT(window && (window->channels[0] == std::vector<float>{-8.0f, 19.0f}));
    TEST_ASSERT(window->channels[2].empty());
    TEST_ASSERT(spans.size() == 1 && spans[0].block_offset == 16'383);
    TEST_ASSERT(reader.cache_memory_bytes() == 0);
    const auto full_block = reader.read_block(0);
    TEST_ASSERT(full_block && full_block->channels[2].size() == points);
}

void test_raw_ranges_in_index_and_window() {
    constexpr uint8_t mask = 0x25; // CH1, CH3, CH6
    ChannelRanges ranges{};
    ranges[0] = static_cast<uint8_t>(core::VoltageRange::Range_400mV);
    ranges[2] = static_cast<uint8_t>(core::VoltageRange::Range_2V5);
    ranges[5] = static_cast<uint8_t>(core::VoltageRange::Range_20V);
    const auto path = test::temp_directory() / "raw_ranges.lsrec";

    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000, mask, SampleStorageFormat::RawAdc12_Int16,
                            50'000, 0, CaptureCreation::Exclusive, ranges));
    auto batch = make_batch(0, 2, mask);
    for (const auto ch : {0, 2, 5}) {
        batch.channels[ch].clear();
        batch.raw_channels[ch] = {2048, 2548};
    }
    TEST_ASSERT(writer.write_batch(batch));
    TEST_ASSERT(writer.close());

    CaptureReader sequential;
    TEST_ASSERT(sequential.open(path));
    const auto decoded = sequential.read_next_block();
    TEST_ASSERT(decoded);

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(path));
    const auto window = reader.read_window(0, 2);
    TEST_ASSERT(window);
    const std::array expected{0.1f, 0.625f, 5.0f};
    const std::array channels{0, 2, 5};
    for (size_t i = 0; i < channels.size(); ++i) {
        const auto ch = channels[i];
        TEST_ASSERT(decoded->raw_channels[ch] == batch.raw_channels[ch]);
        TEST_ASSERT(std::abs(decoded->transforms[ch].raw_to_physical(decoded->raw_channels[ch][1]) - expected[i]) < 1e-6f);
        TEST_ASSERT(window->channels[ch].size() == 2);
        TEST_ASSERT(std::abs(window->channels[ch][1] - expected[i]) < 1e-6f);
        TEST_ASSERT(std::abs(reader.index_entry(0).max_volts[ch] - expected[i]) < 1e-6f);
    }
    TEST_ASSERT(window->channels[1].empty());

    const auto csv = test::temp_directory() / "raw_ranges.csv";
    StreamingExporter exporter;
    ExportOptions options;
    options.time_reference = TimeReference::SampleIndex;
    options.include_gap_column = false;
    const auto exported = exporter.export_to_file(reader, csv, options);
    TEST_ASSERT(exported && exported->samples_written_per_channel == 2);
    std::ifstream input(csv);
    TEST_ASSERT(input);
    bool found_sparse_values = false;
    for (std::string line; std::getline(input, line);) {
        if (line == "1,0.10000,0.62500,5.00000") {
            found_sparse_values = true;
        }
    }
    TEST_ASSERT(found_sparse_values);
}

void test_recorded_block_time_quality() {
    using core::TimeQuality;
    constexpr std::array qualities{TimeQuality::HardwareClock, TimeQuality::HostMonotonic,
                                  TimeQuality::InterpolatedOrInferred, TimeQuality::Unknown};
    const auto path = test::temp_directory() / "block-clock.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000, 1, SampleStorageFormat::Float32_Volts));
    for (size_t i = 0; i < qualities.size(); ++i) {
        auto batch = make_batch(i, 4, 1);
        batch.time_quality = qualities[i];
        TEST_ASSERT(writer.write_batch(batch));
    }
    TEST_ASSERT(writer.close());

    CaptureReader sequential;
    IndexedCaptureReader indexed;
    TEST_ASSERT(sequential.open(path) && indexed.open_file(path));
    TEST_ASSERT(indexed.total_duration_seconds() == 0);
    TEST_ASSERT(!indexed.seek_by_elapsed_seconds(0));
    for (size_t i = 0; i < qualities.size(); ++i) {
        const auto decoded = sequential.read_next_block();
        const auto window = indexed.read_window(i * 4 + 1, 2);
        TEST_ASSERT(decoded && decoded->time_quality == qualities[i]);
        TEST_ASSERT(window && window->time_quality == qualities[i]);
        TEST_ASSERT(window->is_sample_rate_valid() == (qualities[i] != TimeQuality::Unknown));
    }
    const auto across = indexed.read_window(2, 4);
    TEST_ASSERT(across && across->time_quality == TimeQuality::Unknown);
}

void test_raw_transform_extension() {
    const auto path = test::temp_directory() / "v4_transform.lsrec";
    CaptureTransformExtension extension{};
    auto& channel = extension.channels[2];
    channel.v_per_lsb = 0.00125f;
    channel.cal_gain = 2.0f;
    channel.cal_zero = 2048;
    channel.cal_offset = 0.25f;
    channel.probe_attenuation = 10;
    channel.inverted = 1;
    channel.unit = static_cast<uint8_t>(core::PhysicalUnit::Amperes);
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000, 5, SampleStorageFormat::RawAdc12_Int16,
                            50'000, 0, CaptureCreation::Exclusive, {}, false, extension));
    writer.enable_completion_trailer(true);
    auto batch = make_batch(0, 2, 4);
    batch.channels[2].clear();
    batch.raw_channels[0] = {2048, 2098};
    batch.raw_channels[2] = {2048, 2548};
    TEST_ASSERT(writer.write_batch(batch));
    TEST_ASSERT(writer.close());

    CaptureReader sequential;
    TEST_ASSERT(sequential.open(path));
    TEST_ASSERT(sequential.header().version == CAPTURE_FORMAT_VERSION_4);
    auto decoded = sequential.read_next_block();
    TEST_ASSERT(decoded && decoded->raw_channels[2] == batch.raw_channels[2]);
    TEST_ASSERT(decoded->source == core::SignalSource::RecordingReplay);
    TEST_ASSERT(decoded->time_quality == batch.time_quality);
    TEST_ASSERT(std::abs(decoded->transforms[2].raw_to_physical(2548) + 12.75f) < 1e-5f);
    TEST_ASSERT(sequential.audit_integrity().status == CaptureIntegrityStatus::Complete);
    IndexedCaptureReader indexed;
    TEST_ASSERT(indexed.open_file(path));
    const auto indexed_block = indexed.read_block(0);
    TEST_ASSERT(indexed_block && indexed_block->time_quality == decoded->time_quality);
    const auto window = indexed.read_window(0, 2);
    TEST_ASSERT(window && window->channels[2].size() == 2);
    TEST_ASSERT(window->is_sample_rate_valid() && window->time_quality == decoded->time_quality);
    TEST_ASSERT(window->transforms[2].unit == core::PhysicalUnit::Amperes);
    const auto envelope = indexed.read_window(0, 2, 1);
    TEST_ASSERT(envelope && envelope->transforms[2].unit == core::PhysicalUnit::Amperes);
    TEST_ASSERT(std::abs(window->channels[2][1] + 12.75f) < 1e-5f);
    TEST_ASSERT(std::abs(indexed.index_entry(0).min_volts[2] + 12.75f) < 1e-5f);
    TEST_ASSERT(std::abs(indexed.index_entry(0).max_volts[2] + 0.25f) < 1e-5f);

    const auto csv = test::temp_directory() / "v4_transform.csv";
    ExportOptions options;
    options.channel_mask = 4;
    options.time_reference = TimeReference::SampleIndex;
    StreamingExporter exporter;
    TEST_ASSERT(exporter.export_to_file(indexed, csv, options));
    std::ifstream exported(csv);
    bool found = false;
    bool found_header = false;
    for (std::string line; std::getline(exported, line);) {
        found |= line == "1,-12.75000,0";
        found_header |= line == "SampleIndex,CH3_A,Gap";
    }
    TEST_ASSERT(found);
    TEST_ASSERT(found_header);
    for (const auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto result = exporter.export_to_file(indexed, csv, options);
        TEST_ASSERT(!result && result.error() == core::DeviceError::NotSupported);
    }
    const auto volts = test::temp_directory() / "v4_transform_volts.lsrec";
    TEST_ASSERT(writer.open(volts, 50'000, 5));
    TEST_ASSERT(writer.write_batch(make_batch(1, 2, 5)));
    TEST_ASSERT(writer.close());
    const auto manifest = test::temp_directory() / "v4_transform_session.json";
    {
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_path":"v4_transform.lsrec"},{"file_path":"v4_transform_volts.lsrec"}]})";
        TEST_ASSERT(output.good());
    }
    TEST_ASSERT(indexed.open_session(manifest));
    std::vector<CaptureWindowSpan> spans;
    const auto mixed_window = indexed.read_window(0, 4, 0, &spans);
    TEST_ASSERT(!mixed_window && mixed_window.error() == core::DeviceError::NotSupported && spans.empty());
    options.format = ExportFileFormat::Csv;
    const auto mixed = test::temp_directory() / "v4_transform_mixed.csv";
    const auto result = exporter.export_to_file(indexed, mixed, options);
    TEST_ASSERT(!result && result.error() == core::DeviceError::NotSupported);
    TEST_ASSERT(!std::filesystem::exists(mixed));
    options.channel_mask = 1;
    const auto stable_csv = test::temp_directory() / "v4_transform_stable.csv";
    const auto stable_channel = exporter.export_to_file(indexed, stable_csv, options);
    TEST_ASSERT(stable_channel && stable_channel->samples_written_per_channel == 4);
    options.channel_mask = 4;
    options.sample_count = 2;
    TEST_ASSERT(exporter.export_to_file(indexed, mixed, options));

    const auto recovered = test::temp_directory() / "v4_transform_recovered.lsrec";
    TEST_ASSERT(recover_capture(path, recovered));
    TEST_ASSERT(sequential.open(recovered) && sequential.transform_extension());
    TEST_ASSERT(std::abs(sequential.raw_transform(2).raw_to_physical(2548) + 12.75f) < 1e-5f);

    sequential.close();
    std::fstream corrupted(recovered, std::ios::binary | std::ios::in | std::ios::out);
    corrupted.seekp(sizeof(CaptureFileHeader));
    corrupted.put('x');
    corrupted.close();
    TEST_ASSERT(!sequential.open(recovered));
}

void test_window_crosses_multiple_recorded_gaps() {
    constexpr uint64_t start_ns = 9'007'199'254'740'993ULL;
    const auto path = test::temp_directory() / "window_multiple_gaps.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000, 1));
    for (uint64_t seq = 0; seq < 4; ++seq) {
        auto batch = make_batch(seq, 128, 1);
        batch.host_timestamp_ns = start_ns + seq * 10'000'000ULL;
        batch.has_discontinuity = seq == 1 || seq == 3;
        TEST_ASSERT(writer.write_batch(batch));
    }
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(path));
    std::vector<CaptureWindowSpan> spans;
    const auto data = reader.read_window(126, 260, 0, &spans, 1);
    TEST_ASSERT(data && data->has_discontinuity);
    TEST_ASSERT(data->sample_rate_hz == 0.0);
    TEST_ASSERT(data->time_quality == core::TimeQuality::Unknown);
    TEST_ASSERT(data->channels[0].size() == 260);
    TEST_ASSERT(spans.size() == 4);
    TEST_ASSERT(spans[0].block_offset == 126 && spans[0].sample_count == 2);
    TEST_ASSERT(!spans[0].gap_before && !spans[2].gap_before);
    TEST_ASSERT(spans[1].gap_before && spans[1].window_offset == 2);
    TEST_ASSERT(spans[3].gap_before && spans[3].window_offset == 258);
    TEST_ASSERT(spans[0].sample_rate_hz == 50'000 && spans[3].sample_rate_hz == 50'000);
    TEST_ASSERT(data->host_timestamp_ns == start_ns + 2'520'000ULL);
    TEST_ASSERT(spans[3].estimated_host_time_ns(1) == start_ns + 30'020'000ULL);
    const auto after_gap = reader.read_window(128, 128);
    TEST_ASSERT(after_gap && after_gap->has_discontinuity && after_gap->sample_rate_hz == 50'000);

    const auto display = reader.read_window(126, 260, 260, nullptr, 1);
    TEST_ASSERT(display && display->channels[0].size() == 260);
    for (size_t sample = 0; sample < 260; ++sample) {
        if (sample == 2 || sample == 258) {
            TEST_ASSERT(std::isfinite(data->channels[0][sample]));
            TEST_ASSERT(std::isnan(display->channels[0][sample]));
        } else {
            TEST_ASSERT(display->channels[0][sample] == data->channels[0][sample]);
        }
    }

    ExportOptions options;
    options.start_sample = 126;
    options.sample_count = 260;
    options.chunk_samples = 258;
    for (const auto reference : {TimeReference::AbsoluteTimestamp, TimeReference::RelativeSeconds}) {
        const bool absolute = reference == TimeReference::AbsoluteTimestamp;
        const auto csv = test::temp_directory() /
            (absolute ? "window_gaps_absolute.csv" : "window_gaps_relative.csv");
        options.time_reference = reference;
        const auto exported = StreamingExporter{}.export_to_file(reader, csv, options);
        TEST_ASSERT(exported && exported->gaps_recorded == 2);
        std::ifstream input(csv);
        TEST_ASSERT(input);
        size_t row = 0;
        for (std::string line; std::getline(input, line);) {
            if (line.empty() || line.front() < '0' || line.front() > '9') continue;
            TEST_ASSERT(row < 260);
            const size_t sample = 126 + row;
            const auto expected_ns = absolute
                ? start_ns + (sample / 128) * 10'000'000ULL + (sample % 128) * 20'000ULL
                : row * 20'000ULL;
            auto timestamp = line.substr(0, line.find(','));
            const auto point = timestamp.find('.');
            TEST_ASSERT(point != std::string::npos && timestamp.size() - point - 1 == 9);
            timestamp.erase(point, 1);
            TEST_ASSERT(std::stoull(timestamp) == expected_ns);
            TEST_ASSERT(line.ends_with(row == 2 || row == 258 ? ",1" : ",0"));
            ++row;
        }
        TEST_ASSERT(row == 260);
    }
}

void test_recovery_preserves_explicit_gaps() {
    const auto source = test::temp_directory() / "explicit_gaps.lsrec";
    const auto output = test::temp_directory() / "recovered_explicit_gaps.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 50'000, 1));
    writer.enable_completion_trailer(true);
    TEST_ASSERT(writer.write_batch(make_batch(0, 2, 1), Flag_GapDetected));
    auto middle = make_batch(1, 2, 1);
    middle.has_discontinuity = true;
    TEST_ASSERT(writer.write_batch(middle));
    TEST_ASSERT(writer.write_batch(make_batch(2, 2, 1)));
    TEST_ASSERT(writer.close(true));

    const auto recovered = recover_capture(source, output);
    TEST_ASSERT(recovered && recovered->success && recovered->gaps_detected == 3);
    TEST_ASSERT(recovered->valid_blocks_recovered == 3 && recovered->corrupted_blocks_discarded == 0);

    IndexedCaptureReader indexed;
    TEST_ASSERT(indexed.open_file(output));
    TEST_ASSERT(indexed.index_entry(0).gap_before && indexed.index_entry(1).gap_before);
    TEST_ASSERT(!indexed.index_entry(2).gap_before);
    TEST_ASSERT((indexed.terminal_gap_offsets() == std::vector<uint64_t>{6}));

    CaptureReader reader;
    TEST_ASSERT(reader.open(output));
    const auto first = reader.read_next_block();
    const auto second = reader.read_next_block();
    const auto third = reader.read_next_block();
    TEST_ASSERT(first && first->sequence_id == 0 && first->has_discontinuity);
    TEST_ASSERT(second && second->sequence_id == 1 && second->has_discontinuity);
    TEST_ASSERT(third && third->sequence_id == 2 && !third->has_discontinuity);
}

void test_indexed_payload_crc() {
    const auto path = test::temp_directory() / "indexed_crc.lsrec";
    constexpr size_t points_per_channel = 12;
    const auto batch = make_batch(0, points_per_channel, 0x05);
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000, 0x05, SampleStorageFormat::Float32_Volts));
    TEST_ASSERT(writer.write_batch(batch));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader cached_index;
    TEST_ASSERT(cached_index.open_file(path));
    cached_index.set_cache_memory_limit(0);
    const auto selected = cached_index.read_window(0, points_per_channel, 0, nullptr, 0x01);
    TEST_ASSERT(selected && selected->channels[0] == batch.channels[0] && selected->channels[2].empty());
    TEST_ASSERT(cached_index.cache_memory_bytes() == 0);
    {
        constexpr auto unselected_channel = sizeof(CaptureFileHeader) + sizeof(BlockHeader) +
                                            points_per_channel * sizeof(float);
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(unselected_channel);
        char byte{};
        file.get(byte);
        TEST_ASSERT(file);
        file.seekp(unselected_channel);
        file.put(static_cast<char>(static_cast<unsigned char>(byte) ^ 1));
        TEST_ASSERT(file);
    }

    CaptureReader sequential;
    TEST_ASSERT(sequential.open(path));
    const auto corrupt = sequential.read_next_block();
    TEST_ASSERT(!corrupt && corrupt.error() == ReadError::ChecksumMismatch);
    TEST_ASSERT(!cached_index.read_window(0, points_per_channel, 0, nullptr, 0x01));
    IndexedCaptureReader rebuilt_index;
    TEST_ASSERT(!rebuilt_index.open_file(path));
}

void test_indexed_terminal_gap_and_trailer() {
    const auto path = test::temp_directory() / "indexed_terminal.lsrec";
    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(path, 50'000, 1));
        TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
        TEST_ASSERT(writer.close(true));
    }
    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(path));
    TEST_ASSERT((reader.terminal_gap_offsets() == std::vector<uint64_t>{12}));
    TEST_ASSERT(reader.read_window(0, 12));
    reader.close();
    const auto empty = path.parent_path() / "indexed_terminal_empty.lsrec";
    const auto manifest = path.parent_path() / "indexed_terminal_empty.json";
    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(empty, 50'000, 1));
        writer.enable_completion_trailer();
        TEST_ASSERT(writer.close());
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_name":"indexed_terminal.lsrec"},{"file_name":"indexed_terminal_empty.lsrec"}]})";
    }
    TEST_ASSERT(reader.open_session(manifest));
    TEST_ASSERT((reader.terminal_gap_offsets() == std::vector<uint64_t>{12}));
    TEST_ASSERT(reader.has_terminal_gap_at_end());
    std::vector<float> lows, highs;
    std::vector<bool> gaps;
    std::vector<size_t> targets;
    reader.get_session_envelope(0, lows, highs, 1, &gaps, &targets);
    TEST_ASSERT((gaps == std::vector<bool>{true}));
    TEST_ASSERT((targets == std::vector<size_t>{0}));
    reader.close();
    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(path, 50'000, 1));
        writer.enable_completion_trailer();
        TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
        TEST_ASSERT(writer.close());
    }
    TEST_ASSERT(reader.open_file(path));
    TEST_ASSERT(reader.terminal_gap_offsets().empty());
    TEST_ASSERT(!reader.has_terminal_gap_at_end());
    reader.close();
    CaptureReader sequential;
    {
        auto file = std::fstream(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(-static_cast<std::streamoff>(sizeof(CaptureCompletionTrailer)), std::ios::end);
        CaptureCompletionTrailer trailer{};
        TEST_ASSERT(file.read(reinterpret_cast<char*>(&trailer), sizeof(trailer)));
        trailer.total_samples_per_channel++;
        trailer.trailer_crc32 = calculate_trailer_crc32(trailer);
        file.seekp(-static_cast<std::streamoff>(sizeof(trailer)), std::ios::end);
        TEST_ASSERT(file.write(reinterpret_cast<const char*>(&trailer), sizeof(trailer)));
    }
    TEST_ASSERT(sequential.open(path));
    const auto invalid = sequential.verify_remaining();
    TEST_ASSERT(!invalid && invalid.error() == ReadError::InvalidBlock);
    TEST_ASSERT(!reader.open_file(path));
    sequential.close();

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(path, 50'000, 1));
        writer.enable_completion_trailer();
        TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
        TEST_ASSERT(writer.close());
    }
    std::ofstream(path, std::ios::binary | std::ios::app).put('x');
    TEST_ASSERT(sequential.open(path));
    const auto extra = sequential.verify_remaining();
    TEST_ASSERT(!extra && extra.error() == ReadError::ExtraData);
    TEST_ASSERT(!sequential.has_completion_trailer());
    TEST_ASSERT(sequential.audit_integrity().status == CaptureIntegrityStatus::Corrupted);
    TEST_ASSERT(!reader.open_file(path));
    TEST_ASSERT(reader.total_blocks() == 0);
}

// 1. Indexacao de arquivo unico
void test_indexing_single_file() {
    const std::filesystem::path file_path = test::temp_directory() / "test_idx_single.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(file_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        writer.enable_completion_trailer(true);
        for (uint64_t i = 0; i < 50; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 400)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    auto open_res = reader.open_file(file_path);
    TEST_ASSERT(open_res.has_value());
    TEST_ASSERT(reader.is_open());
    TEST_ASSERT(reader.total_blocks() == 50);
    TEST_ASSERT(reader.total_samples_per_channel() == 50 * 400);
    TEST_ASSERT(reader.sample_rate_hz() == 50'000.0);
    TEST_ASSERT(reader.channel_mask() == 0xFF);
    TEST_ASSERT(reader.start_timestamp_ns() == 1'000'000'000ULL);
    TEST_ASSERT(reader.end_timestamp_ns() == 1'000'000'000ULL + 49 * 10'000'000ULL);
    const auto end = reader.total_samples_per_channel();
    TEST_ASSERT(reader.seek_by_sample_index(end - 1) == 49);
    TEST_ASSERT(!reader.seek_by_sample_index(end));
    TEST_ASSERT(!reader.seek_by_sample_index(std::numeric_limits<uint64_t>::max()));
    TEST_ASSERT(reader.sample_rate_hz_at(end - 1) == 50'000.0 && reader.sample_rate_hz_at(end) == 0.0);
    const auto before_misses = reader.cache_misses();
    std::vector<CaptureWindowSpan> spans(1);
    const auto overruns_end = reader.read_window(end - 1, 2, 0, &spans);
    TEST_ASSERT(!overruns_end && overruns_end.error() == core::DeviceError::InvalidParameter && spans.empty());
    const auto starts_at_end = reader.read_window(end, 1);
    TEST_ASSERT(!starts_at_end && starts_at_end.error() == core::DeviceError::InvalidParameter);
    TEST_ASSERT(reader.cache_misses() == before_misses);
    TEST_ASSERT(reader.read_window(end - 1, 1));

    std::atomic<bool> cancelled{true};
    const auto stopped = reader.open_file(file_path, &cancelled);
    TEST_ASSERT(!stopped && stopped.error() == core::DeviceError::OperationCancelled);
    TEST_ASSERT(!reader.is_open() && reader.total_blocks() == 0);
    cancelled = false;
    TEST_ASSERT(reader.open_file(file_path, &cancelled) && reader.total_blocks() == 50);
    reader.close();
    safe_remove(file_path);
}

// 2. Latencia de busca aleatoria (seek < 5 ms)
void test_random_seek_latency() {
    const std::filesystem::path file_path = test::temp_directory() / "test_seek_latency.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(file_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 100; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 200)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(file_path).has_value());

    // Executa 1000 seeks aleatórios medindo latência
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t iter = 0; iter < 1000; ++iter) {
        uint64_t target_sample = (iter * 17) % (100 * 200);
        auto block_idx = reader.seek_by_sample_index(target_sample);
        TEST_ASSERT(block_idx.has_value());
        const auto& entry = reader.index_entry(*block_idx);
        TEST_ASSERT(target_sample >= entry.global_sample_offset);
        TEST_ASSERT(target_sample < entry.global_sample_offset + entry.points_per_channel);
    }
    const auto total_elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - t0).count();

    const double avg_us_per_seek = static_cast<double>(total_elapsed_us) / 1000.0;
    std::cout << "[LATENCIA MEDIA SEEK: " << avg_us_per_seek << " us] ";
    // Critério: latência de seek < 5 ms (5000 us)
    TEST_ASSERT(avg_us_per_seek < 5000.0);

    reader.close();
    safe_remove(file_path);
}

// 3. Cache LRU: Acertos (hits), erros (misses) e teto de memoria
void test_lru_cache_hit_and_eviction() {
    const std::filesystem::path file_path = test::temp_directory() / "test_lru_cache.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(file_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 20; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 1000, 0x01)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(file_path).has_value());

    // Limita o cache para ~16 KB (cabem aproximadamente 3-4 blocos de 1000 amostras)
    reader.set_cache_memory_limit(16 * 1024);

    // 1º acesso ao bloco 0: Cache Miss
    TEST_ASSERT(reader.cache_misses() == 0);
    auto b0 = reader.read_block(0);
    TEST_ASSERT(b0.has_value());
    TEST_ASSERT(reader.cache_misses() == 1);
    TEST_ASSERT(reader.cache_hits() == 0);

    // 2º acesso ao bloco 0: Cache Hit
    auto b0_again = reader.read_block(0);
    TEST_ASSERT(b0_again.has_value());
    TEST_ASSERT(reader.cache_hits() == 1);
    TEST_ASSERT(reader.cache_misses() == 1);

    // Lê blocos 1, 2, 3, 4, 5, 6 forçando evicção LRU
    for (size_t i = 1; i <= 6; ++i) {
        TEST_ASSERT(reader.read_block(i).has_value());
    }
    // O teto de memória configurado deve ser estritamente respeitado
    TEST_ASSERT(reader.cache_memory_bytes() <= 16 * 1024);

    // O bloco 0 foi descartado pelo algoritmo LRU; novo acesso deve gerar Miss
    TEST_ASSERT(reader.read_block(0).has_value());
    TEST_ASSERT(reader.cache_misses() == 8);

    reader.set_cache_memory_limit(0);
    TEST_ASSERT(reader.read_block(0).has_value());
    const auto uncached = reader.read_window(0, 1000, 0);
    TEST_ASSERT(uncached.has_value());
    TEST_ASSERT(uncached->channels[0] == b0->channels[0]);
    TEST_ASSERT(reader.cache_memory_bytes() == 0);
    TEST_ASSERT(reader.cache_misses() == 10);

    reader.close();
    safe_remove(file_path);
}

void test_cache_budget_includes_partial_scan() {
    const auto path = test::temp_directory() / "cache_partial_scan.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000.0, 0x03, SampleStorageFormat::Float32_Volts));
    auto first = make_batch(0, 64, 0x03);
    auto second = make_batch(1, 64, 0x03);
    second.physical_scan_width = 2;
    second.trailing_adc_words = {42};
    TEST_ASSERT(writer.write_batch(first));
    TEST_ASSERT(writer.write_batch(second));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(path));
    TEST_ASSERT(reader.read_block(0));
    const auto one_block_budget = reader.cache_memory_bytes();
    TEST_ASSERT(one_block_budget > 0);
    reader.set_cache_memory_limit(one_block_budget);

    const auto block = reader.read_block(1);
    TEST_ASSERT(block && block->trailing_adc_words == second.trailing_adc_words);
    const auto previous_hits = reader.cache_hits();
    const auto window = reader.read_window(64, 64, 0);
    TEST_ASSERT(window && window->channels[0] == second.channels[0]);
    TEST_ASSERT(reader.cache_hits() == previous_hits);
    TEST_ASSERT(reader.cache_memory_bytes() == one_block_budget);
    TEST_ASSERT(reader.read_block(0));
    TEST_ASSERT(reader.cache_hits() == previous_hits + 1);
}

// 4. Visao geral do envelope da sessao (overview/mipmap) com zero carregamento de blocos na RAM
void test_session_envelope_overview_zero_load() {
    const std::filesystem::path file_path = test::temp_directory() / "test_envelope_zero_load.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(file_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 30; ++i) {
            auto batch = make_batch(i, 500, 0x01);
            if (i == 0) {
                batch.channels[0].assign(500, 2.0f);
                batch.channels[0][0] = std::numeric_limits<float>::infinity();
                batch.channels[0][1] = -std::numeric_limits<float>::infinity();
            } else if (i == 1) {
                batch.channels[0].assign(500, std::numeric_limits<float>::quiet_NaN());
            }
            TEST_ASSERT(writer.write_batch(batch).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(file_path).has_value());

    std::vector<float> min_v, max_v;
    reader.get_session_envelope(0, min_v, max_v);

    TEST_ASSERT(min_v.size() == 30);
    TEST_ASSERT(max_v.size() == 30);
    // Critério: nenhum bloco foi carregado no cache LRU/RAM para renderizar o overview
    TEST_ASSERT(reader.cache_misses() == 0);
    TEST_ASSERT(reader.cache_hits() == 0);

    TEST_ASSERT(min_v[0] == 2.0f && max_v[0] == 2.0f);
    TEST_ASSERT(std::isnan(min_v[1]) && std::isnan(max_v[1]));
    for (size_t i = 2; i < 30; ++i) {
        TEST_ASSERT(min_v[i] <= max_v[i]);
    }
    reader.get_session_envelope(1, min_v, max_v);
    TEST_ASSERT(min_v.size() == 30 && max_v.size() == 30);
    TEST_ASSERT(std::ranges::all_of(min_v, [](float value) { return std::isnan(value); }));
    TEST_ASSERT(std::ranges::all_of(max_v, [](float value) { return std::isnan(value); }));

    reader.close();
    safe_remove(file_path);
}

// 5. Leitura de janela arbitraria com decimacao por envelope min/max
void test_overview_preserves_peaks_and_gaps_after_compaction() {
    const auto path = test::temp_directory() / "compacted_overview.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50000, 0x01));
    for (uint64_t i = 0; i < 1025; ++i) {
        auto batch = make_batch(i, 1, 0x01);
        batch.channels[0][0] = i == 511 ? -12.0f : i == 1024 ? 23.0f : 0.0f;
        TEST_ASSERT(writer.write_batch(batch, i == 513 ? Flag_GapDetected : 0));
    }
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader(IndexedCaptureReader::EnvelopeMode::Overview);
    TEST_ASSERT(reader.open_file(path));
    std::vector<float> minimum, maximum;
    std::vector<bool> gaps;
    std::vector<size_t> targets;
    reader.get_session_envelope(0, minimum, maximum, 0, &gaps, &targets);
    TEST_ASSERT(minimum.size() == 257 && maximum.size() == 257 && gaps.size() == 257);
    TEST_ASSERT(minimum[127] == -12.0f && maximum.back() == 23.0f);
    TEST_ASSERT(gaps[128] && std::count(gaps.begin(), gaps.end(), true) == 1);
    TEST_ASSERT(targets.size() == 257 && targets[127] == 508 && targets[128] == 513 && targets.back() == 1024);
    const auto pulse = reader.read_window(1024, 1);
    TEST_ASSERT(pulse && pulse->channels[0] == std::vector<float>{23.0f});
}

void test_dense_block_attributes_preserve_gap_locations() {
    const auto path = test::temp_directory() / "alternating-gaps.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000, 1));
    for (uint64_t i = 0; i < 4200; ++i)
        TEST_ASSERT(writer.write_batch(make_batch(i, 1, 1), i % 2 ? Flag_GapDetected : 0));
    TEST_ASSERT(writer.close());

    IndexedCaptureReader reader(IndexedCaptureReader::EnvelopeMode::Overview);
    TEST_ASSERT(reader.open_file(path));
    for (size_t block : {size_t{0}, size_t{1}, size_t{4095}, size_t{4096}, size_t{4199}}) {
        TEST_ASSERT(reader.index_entry(block).gap_before == (block % 2 != 0));
        const auto batch = reader.read_block(block);
        TEST_ASSERT(batch && batch->has_discontinuity == (block % 2 != 0));
    }
    std::vector<float> minimum, maximum;
    std::vector<bool> gaps;
    std::vector<size_t> targets;
    reader.get_session_envelope(0, minimum, maximum, 1, &gaps, &targets);
    TEST_ASSERT(gaps == std::vector<bool>{true} && targets == std::vector<size_t>{1});
}

void test_windowed_read_and_decimation() {
    const std::filesystem::path file_path = test::temp_directory() / "test_window_decimate.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(file_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 20; ++i) {
            const auto sequence = i >= 4 ? i + 1 : i;
            TEST_ASSERT(writer.write_batch(make_batch(sequence, 500, 0x01)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(file_path).has_value());

    // Solicita uma fatia de 2500 amostras a partir do índice 1200 com decimação para 512 pontos de tela
    std::vector<float> minimum, maximum;
    std::vector<bool> gaps;
    reader.get_session_envelope(0, minimum, maximum, 5, &gaps);
    TEST_ASSERT((gaps == std::vector<bool>{false, true, false, false, false}));
    TEST_ASSERT(std::isfinite(maximum[1]));
    TEST_ASSERT(reader.cache_misses() == 0);

    IndexedCaptureReader overview(IndexedCaptureReader::EnvelopeMode::Overview);
    TEST_ASSERT(overview.open_file(file_path));
    TEST_ASSERT(overview.index_entry(3).seq_id == 3 && overview.index_entry(4).seq_id == 5);
    const auto after_gap = overview.read_block(4);
    TEST_ASSERT(after_gap && after_gap->sequence_id == 5 && after_gap->has_discontinuity);
    std::vector<float> grouped_minimum, grouped_maximum;
    overview.get_session_envelope(0, grouped_minimum, grouped_maximum, 5, &gaps);
    TEST_ASSERT((gaps == std::vector<bool>{false, true, false, false, false}));
    TEST_ASSERT(grouped_minimum == minimum);
    TEST_ASSERT(grouped_maximum == maximum);
    TEST_ASSERT(overview.cache_misses() == 1);

    auto win_res = reader.read_window(1200, 2500, 512);
    TEST_ASSERT(win_res.has_value());
    const auto& win = *win_res;

    // A contagem de amostras da janela decimada respeita o orçamento de tela
    TEST_ASSERT(win.channels[0].size() <= 512);
    TEST_ASSERT(win.channels[0].size() > 0);
    TEST_ASSERT(std::ranges::any_of(win.channels[0], [](float value) { return std::isnan(value); }));

    const auto display = reader.read_window(1998, 4, 512);
    TEST_ASSERT(display && display->has_discontinuity && !display->is_sample_rate_valid());
    TEST_ASSERT(std::isnan(display->channels[0][2]));
    TEST_ASSERT(std::isfinite(display->channels[0][1]) && std::isfinite(display->channels[0][3]));
    const auto full = reader.read_window(1998, 4);
    TEST_ASSERT(full && std::isfinite(full->channels[0][2]));

    reader.close();
    safe_remove(file_path);
}

void test_manifest_relative_segment_path() {
    const auto directory = test::temp_directory() / "relative session";
    const auto segments = directory / "nested";
    std::filesystem::create_directories(segments);
    CaptureWriter writer;
    TEST_ASSERT(writer.open(segments / "segment.lsrec", 50'000, 1));
    TEST_ASSERT(writer.write_batch(make_batch(0, 12, 1)));
    TEST_ASSERT(writer.close());
    const auto manifest = directory / "session.json";
    {
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_path":"nested/segment.lsrec"}]})";
        TEST_ASSERT(output.good());
    }
    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_session(manifest));
    TEST_ASSERT(reader.total_samples_per_channel() == 12);
    TEST_ASSERT(reader.read_block(0));
    for (const auto count : {"-1", "0.5", R"("2")", "null", "4294967296", "2"}) {
        {
            std::ofstream output(manifest);
            output << R"({"trailing_omitted_segments":)" << count
                   << R"(,"segments":[{"file_path":"nested/segment.lsrec"}]})";
            TEST_ASSERT(output.good());
        }
        const auto opened = reader.open_session(manifest);
        if (std::string_view(count) == "2") {
            TEST_ASSERT(opened && reader.has_terminal_gap_at_end());
        } else {
            TEST_ASSERT(!opened && opened.error() == core::DeviceError::InvalidParameter);
            TEST_ASSERT(!reader.is_open() && reader.total_blocks() == 0);
        }
    }
    for (const auto fields : {
             R"("missing_segments_before":-1)",
             R"("missing_segments_before":0.5)",
             R"("missing_segments_before":"2")",
             R"("missing_segments_before":4294967296)",
             R"("sequence_discontinuity_before":1)",
             R"("sequence_discontinuity_before":null)"}) {
        {
            std::ofstream output(manifest);
            output << R"({"segments":[{"file_path":"nested/segment.lsrec"},)"
                   << R"({"file_path":"nested/segment.lsrec",)" << fields << "}]}";
            TEST_ASSERT(output.good());
        }
        const auto opened = reader.open_session(manifest);
        TEST_ASSERT(!opened && opened.error() == core::DeviceError::InvalidParameter);
        TEST_ASSERT(!reader.is_open() && reader.total_blocks() == 0);
    }
    for (const auto version : {"2", "1.5", R"("1")"}) {
        {
            std::ofstream output(manifest);
            output << R"({"manifest_version":)" << version
                   << R"(,"segments":[{"file_path":"nested/segment.lsrec"}]})";
            TEST_ASSERT(output.good());
        }
        const auto invalid = reader.open_session(manifest);
        TEST_ASSERT(!invalid && invalid.error() == core::DeviceError::InvalidParameter);
        TEST_ASSERT(!reader.is_open() && reader.total_blocks() == 0);
    }
    {
        std::ofstream output(manifest, std::ios::binary);
        output << "{\"segments\":[{\"file_path\":\"nested/segment.lsrec\"},"
                  "{\"file_name\":\"" << static_cast<char>(0xFF) << ".lsrec\"}]}";
        TEST_ASSERT(output.good());
    }
    TEST_ASSERT(!reader.open_session(manifest));
    TEST_ASSERT(!reader.is_open() && reader.total_blocks() == 0);
    for (const auto key : {"file_path", "file_name"}) {
        {
            std::ofstream output(manifest, std::ios::binary);
            output << "{\"segments\":[{\"" << key <<
                R"(": "nested/segment.lsrec\u0000suffix"}]})";
            TEST_ASSERT(output.good());
        }
        const auto invalid = reader.open_session(manifest);
        TEST_ASSERT(!invalid && invalid.error() == core::DeviceError::InvalidParameter);
        TEST_ASSERT(!reader.is_open() && reader.total_blocks() == 0);
    }
}

// 6. Navegacao multi-segmento transparente via session_manifest.json (G16)
void test_multi_segment_session_navigation() {
    const std::filesystem::path base = test::temp_directory() / "test_multi_seg_nav.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = 4 * 1024; // 4 KB para forçar 3+ segmentos
    policy.min_disk_free_bytes = 1024;

    RotatingCaptureWriter writer;
    TEST_ASSERT(writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy).has_value());

    constexpr uint64_t total_blocks = 24;
    for (uint64_t i = 0; i < total_blocks; ++i) {
        auto batch = make_batch(i, 200, 0x01);
        batch.channels[0].assign(200, 0.0f);
        if (i == 0) batch.channels[0][0] = 8.0f;
        if (i == 11) batch.channels[0][199] = -9.0f;
        if (i == 23) batch.channels[0][199] = 10.0f;
        TEST_ASSERT(writer.write_batch(batch).has_value());
    }
    TEST_ASSERT(writer.close().has_value());

    const auto manifest = writer.manifest_path();
    TEST_ASSERT(std::filesystem::exists(manifest));
    auto segs = writer.segments();
    TEST_ASSERT(segs.size() >= 3);

    // Abre a sessão particionada inteira usando o leitor indexado
    IndexedCaptureReader reader;
    auto open_res = reader.open_session(manifest);
    TEST_ASSERT(open_res.has_value());

    TEST_ASSERT(reader.total_blocks() == total_blocks);
    TEST_ASSERT(reader.total_samples_per_channel() == total_blocks * 200);
    std::vector<float> lows, highs;
    reader.get_session_envelope(0, lows, highs, 3);
    TEST_ASSERT((lows == std::vector<float>{0.0f, -9.0f, 0.0f}));
    TEST_ASSERT((highs == std::vector<float>{8.0f, 0.0f, 10.0f}));
    TEST_ASSERT(reader.cache_misses() == 0);
    const auto zoom = reader.read_window(2398, 2);
    TEST_ASSERT(zoom && (zoom->channels[0] == std::vector<float>{0.0f, -9.0f}));

    // Busca e lê amostras no segmento 1, 2 e 3 de forma unificada
    auto b_first = reader.read_block(0);
    TEST_ASSERT(b_first.has_value());
    TEST_ASSERT(b_first->sequence_id == 0);

    auto b_last = reader.read_block(total_blocks - 1);
    TEST_ASSERT(b_last.has_value());
    TEST_ASSERT(b_last->sequence_id == total_blocks - 1);

    reader.close();

    for (const auto& s : segs) {
        safe_remove(s.file_path);
    }
    safe_remove(manifest);
}

void test_timestamp_seek_with_regression_across_word_boundary() {
    const auto path = test::temp_directory() / "test_timestamp_regression.lsrec";
    safe_remove(path);
    constexpr uint64_t boundary = uint64_t{1} << 32;
    // The first pair appears continuous at 50 kSa/s using only host timestamps.
    constexpr uint64_t apparent_next = boundary - 1 + 320'000;
    constexpr std::array timestamps{boundary - 1, apparent_next, boundary, apparent_next};
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
    for (size_t block = 0; block < timestamps.size(); ++block) {
        auto batch = make_batch(block, 16 + block, 0x01);
        batch.host_timestamp_ns = timestamps[block];
        TEST_ASSERT(writer.write_batch(batch).has_value());
    }
    TEST_ASSERT(writer.close().has_value());

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(path).has_value());
    TEST_ASSERT(reader.seek_by_timestamp(boundary - 2) == 0);
    TEST_ASSERT(reader.seek_by_timestamp(boundary) == 2);
    TEST_ASSERT(reader.seek_by_timestamp(apparent_next - 1) == 2);
    TEST_ASSERT(reader.seek_by_timestamp(apparent_next) == 3);
    TEST_ASSERT(reader.total_samples_per_channel() == 70);
    for (size_t block = 0; block < timestamps.size(); ++block) {
        const auto entry = reader.index_entry(block);
        TEST_ASSERT(entry.timestamp_ns == timestamps[block]);
        TEST_ASSERT(entry.points_per_channel == 16 + block);
        TEST_ASSERT(reader.seek_by_sample_index(entry.global_sample_offset + entry.points_per_channel - 1) == block);
    }
    TEST_ASSERT(!reader.seek_by_sample_index(70));
    const auto window = reader.read_window(0, 33, 0, nullptr, 0x01);
    TEST_ASSERT(window && window->sample_count(0) == 33 && !window->has_discontinuity);
    TEST_ASSERT(!window->is_sample_rate_valid());
    reader.close();
    safe_remove(path);
}

// 7. Teto estrito de consumo de RAM (< 64 MB) sob leitura intensa de dataset
void test_ram_ceiling_under_large_replay() {
    const std::filesystem::path file_path = test::temp_directory() / "test_ram_ceiling.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(file_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());
        for (uint64_t i = 0; i < 40; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 500, 0xFF)).has_value());
        }
        TEST_ASSERT(writer.close().has_value());
    }

    IndexedCaptureReader reader;
    TEST_ASSERT(reader.open_file(file_path).has_value());
    // Teto de 32 MB para o cache de blocos
    reader.set_cache_memory_limit(32 * 1024 * 1024);

    // Faz 200 leituras aleatórias pelo dataset
    for (size_t iter = 0; iter < 200; ++iter) {
        size_t blk = (iter * 13) % 40;
        auto b = reader.read_block(blk);
        TEST_ASSERT(b.has_value());
    }

    // Garante que o consumo de memória do cache respeita estritamente o teto < 64 MB (<= 32 MB)
    TEST_ASSERT(reader.cache_memory_bytes() <= 32 * 1024 * 1024);

    reader.close();
    safe_remove(file_path);
}

} // namespace

int main() {
    run_test("test_overview_extrema_across_payload_chunks", test_overview_extrema_across_payload_chunks);
    std::cout << "=== TestIndexedCaptureReplay (G18) ===\n";
    run_test("test_overview_preserves_peaks_and_gaps_after_compaction", test_overview_preserves_peaks_and_gaps_after_compaction);
    run_test("test_dense_block_attributes_preserve_gap_locations", test_dense_block_attributes_preserve_gap_locations);
    run_test("test_indexed_terminal_gap_and_trailer", test_indexed_terminal_gap_and_trailer);
    run_test("test_indexed_payload_crc", test_indexed_payload_crc);
    run_test("test_recovery_preserves_explicit_gaps", test_recovery_preserves_explicit_gaps);
    run_test("test_window_crosses_multiple_recorded_gaps", test_window_crosses_multiple_recorded_gaps);
    run_test("test_raw_ranges_in_index_and_window", test_raw_ranges_in_index_and_window);
    run_test("test_recorded_block_time_quality", test_recorded_block_time_quality);
    run_test("test_raw_transform_extension", test_raw_transform_extension);
    run_test("test_indexing_single_file", test_indexing_single_file);
    run_test("test_timestamp_seek_with_regression_across_word_boundary", test_timestamp_seek_with_regression_across_word_boundary);
    run_test("test_random_seek_latency", test_random_seek_latency);
    run_test("test_lru_cache_hit_and_eviction", test_lru_cache_hit_and_eviction);
    run_test("test_cache_budget_includes_partial_scan", test_cache_budget_includes_partial_scan);
    run_test("test_session_envelope_overview_zero_load", test_session_envelope_overview_zero_load);
    run_test("test_windowed_read_and_decimation", test_windowed_read_and_decimation);
    run_test("test_multi_segment_session_navigation", test_multi_segment_session_navigation);
    run_test("test_manifest_relative_segment_path", test_manifest_relative_segment_path);
    run_test("test_ram_ceiling_under_large_replay", test_ram_ceiling_under_large_replay);

    std::cout << "\nResultado: " << passed_tests << "/" << total_tests << " testes passaram com sucesso.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
