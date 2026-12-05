#include <gtest/gtest.h>
#include <memory>
#include "support/temp_directory.hpp"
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

namespace {
thread_local const std::filesystem::path* g_IndexedCaptureReplayTest_dir = nullptr;
const std::filesystem::path& IndexedCaptureReplayTest_temp_dir() {
    return g_IndexedCaptureReplayTest_dir ? *g_IndexedCaptureReplayTest_dir : test::temp_directory();
}
}

using namespace hantek;
using namespace hantek::recording;

namespace {




void safe_remove(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

constexpr int DEFAULT_FIXTURE_BATCH_POINTS = 500;
constexpr unsigned long long FIXTURE_HOST_BATCH_STEP_NS = 10'000'000ULL;

core::SampleBatch make_batch(uint64_t seq, size_t points = DEFAULT_FIXTURE_BATCH_POINTS, uint8_t channel_mask = 0xFF) {
    constexpr double BATCH_TIMESTAMP_STEP_S = 0.01;
    constexpr unsigned long long FIRST_HOST_TIMESTAMP_NS = 1'000'000'000ULL;
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 50'000.0;
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * BATCH_TIMESTAMP_STEP_S;
    b.host_timestamp_ns = FIRST_HOST_TIMESTAMP_NS + seq * FIXTURE_HOST_BATCH_STEP_NS;
    b.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HardwareClock;
    for (size_t ch = 0; ch < b.channels.size(); ++ch) {
        if (channel_mask & (1U << ch)) {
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
    constexpr int LAST_SAMPLE_IN_FIRST_PAYLOAD_CHUNK = 16'383;
    constexpr int FIRST_SAMPLE_IN_SECOND_PAYLOAD_CHUNK = 16'384;
    constexpr int WINDOW_CACHE_BUDGET_BYTES = 4096;
    const auto path = IndexedCaptureReplayTest_temp_dir() / "chunked_overview.lsrec";
    constexpr uint8_t mask = 0x05;
    constexpr size_t points = 17'000;
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, mask)));
    auto batch = make_batch(0, points, mask);
    batch.channels[0].assign(points, 0.0F);
    batch.channels[2].assign(points, 4.0F);
    batch.channels[0][LAST_SAMPLE_IN_FIRST_PAYLOAD_CHUNK] = -8.0F;
    batch.channels[0][FIRST_SAMPLE_IN_SECOND_PAYLOAD_CHUNK] = 19.0F;
    batch.channels[0].back() = std::numeric_limits<float>::quiet_NaN();
    batch.channels[2].front() = -3.0F;
    batch.channels[2].back() = 27.0F;
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    const auto entry = reader.index_entry(0);
    EXPECT_TRUE(static_cast<bool>(entry.min_volts[0] == -8.0F &&
                                  entry.max_volts[0] == 19.0F));
    EXPECT_TRUE(static_cast<bool>(std::isnan(entry.min_volts[1]) && std::isnan(entry.max_volts[1])));
    EXPECT_TRUE(static_cast<bool>(entry.min_volts[2] == -3.0F &&
                                  entry.max_volts[2] == 27.0F));
    reader.set_cache_memory_limit(WINDOW_CACHE_BUDGET_BYTES);
    std::vector<CaptureWindowSpan> spans;
    const auto window = reader.read_window(LAST_SAMPLE_IN_FIRST_PAYLOAD_CHUNK, 2, 0, &spans, 0x01);
    EXPECT_TRUE(static_cast<bool>(
        window && (window->channels[0] == std::vector<float>{-8.0F, 19.0F})));
    EXPECT_TRUE(static_cast<bool>(window->channels[2].empty()));
    EXPECT_TRUE(static_cast<bool>(spans.size() == 1 && spans[0].block_offset == 16'383));
    EXPECT_TRUE(static_cast<bool>(reader.cache_memory_bytes() == 0));
    const auto full_block = reader.read_block(0);
    EXPECT_TRUE(static_cast<bool>(full_block && full_block->channels[2].size() == points));
}

void test_raw_ranges_in_index_and_window() {
    constexpr uint8_t mask = 0x25; // CH1, CH3, CH6
    ChannelRanges ranges{};
    ranges[0] = static_cast<uint8_t>(core::VoltageRange::Range_400mV);
    ranges[2] = static_cast<uint8_t>(core::VoltageRange::Range_2V5);
    ranges[5] = static_cast<uint8_t>(core::VoltageRange::Range_20V);
    const auto path = IndexedCaptureReplayTest_temp_dir() / "raw_ranges.lsrec";

    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, mask, SampleStorageFormat::RawAdc12_Int16,
                            50'000, 0, CaptureCreation::Exclusive, ranges)));
    auto batch = make_batch(0, 2, mask);
    for (const auto ch : {0, 2, 5}) {
        batch.channels[ch].clear();
        batch.raw_channels[ch] = {2048, 2548};
    }
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    CaptureReader sequential;
    EXPECT_TRUE(static_cast<bool>(sequential.open(path)));
    const auto decoded = sequential.read_next_block();
    EXPECT_TRUE(static_cast<bool>(decoded));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    const auto window = reader.read_window(0, 2);
    EXPECT_TRUE(static_cast<bool>(window));
    const std::array expected{0.1F, 0.625F, 5.0F};
    const std::array channels{0, 2, 5};
    for (size_t i = 0; i < channels.size(); ++i) {
        const auto ch = channels[i];
        EXPECT_TRUE(static_cast<bool>(decoded->raw_channels[ch] == batch.raw_channels[ch]));
        EXPECT_TRUE(
            static_cast<bool>(std::abs(decoded->transforms[ch].raw_to_physical(
                                           decoded->raw_channels[ch][1]) -
                                       expected[i]) < 1e-6F));
        EXPECT_TRUE(static_cast<bool>(window->channels[ch].size() == 2));
        EXPECT_TRUE(static_cast<bool>(
            std::abs(window->channels[ch][1] - expected[i]) < 1e-6F));
        EXPECT_TRUE(static_cast<bool>(
            std::abs(reader.index_entry(0).max_volts[ch] - expected[i]) <
            1e-6F));
    }
    EXPECT_TRUE(static_cast<bool>(window->channels[1].empty()));

    const auto csv = IndexedCaptureReplayTest_temp_dir() / "raw_ranges.csv";
    StreamingExporter exporter;
    ExportOptions options;
    options.time_reference = TimeReference::SampleIndex;
    options.include_gap_column = false;
    const auto exported = exporter.export_to_file(reader, csv, options);
    EXPECT_TRUE(static_cast<bool>(exported && exported->samples_written_per_channel == 2));
    std::ifstream input(csv);
    EXPECT_TRUE(static_cast<bool>(input));
    bool found_sparse_values = false;
    for (std::string line; std::getline(input, line);) {
        if (line == "1,0.10000,0.62500,5.00000") {
            found_sparse_values = true;
        }
    }
    EXPECT_TRUE(static_cast<bool>(found_sparse_values));
}

void test_recorded_block_time_quality() {
    using core::TimeQuality;
    constexpr std::array qualities{TimeQuality::HardwareClock, TimeQuality::HostMonotonic,
                                  TimeQuality::InterpolatedOrInferred, TimeQuality::Unknown};
    const auto path = IndexedCaptureReplayTest_temp_dir() / "block-clock.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 1, SampleStorageFormat::Float32_Volts)));
    for (size_t i = 0; i < qualities.size(); ++i) {
        auto batch = make_batch(i, 4, 1);
        batch.time_quality = qualities[i];
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    CaptureReader sequential;
    IndexedCaptureReader indexed;
    EXPECT_TRUE(static_cast<bool>(sequential.open(path) && indexed.open_file(path)));
    EXPECT_TRUE(static_cast<bool>(indexed.total_duration_seconds() == 0));
    EXPECT_TRUE(static_cast<bool>(!indexed.seek_by_elapsed_seconds(0)));
    for (size_t i = 0; i < qualities.size(); ++i) {
        const auto decoded = sequential.read_next_block();
        const auto window = indexed.read_window(i * 4 + 1, 2);
        EXPECT_TRUE(static_cast<bool>(decoded && decoded->time_quality == qualities[i]));
        EXPECT_TRUE(static_cast<bool>(window && window->time_quality == qualities[i]));
        EXPECT_TRUE(static_cast<bool>(window->is_sample_rate_valid() == (qualities[i] != TimeQuality::Unknown)));
    }
    const auto across = indexed.read_window(2, 4);
    EXPECT_TRUE(static_cast<bool>(across && across->time_quality == TimeQuality::Unknown));
}

void test_raw_transform_extension() {
    const auto path = IndexedCaptureReplayTest_temp_dir() / "v4_transform.lsrec";
    CaptureTransformExtension extension{};
    auto& channel = extension.channels[2];
    channel.v_per_lsb = 0.00125F;
    channel.cal_gain = 2.0F;
    channel.cal_zero = 2048;
    channel.cal_offset = 0.25F;
    channel.probe_attenuation = 10;
    channel.inverted = 1;
    channel.unit = static_cast<uint8_t>(core::PhysicalUnit::Amperes);
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 5, SampleStorageFormat::RawAdc12_Int16,
                            50'000, 0, CaptureCreation::Exclusive, {}, false, extension)));
    writer.enable_completion_trailer(true);
    auto batch = make_batch(0, 2, 4);
    batch.channels[2].clear();
    batch.raw_channels[0] = {2048, 2098};
    batch.raw_channels[2] = {2048, 2548};
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    CaptureReader sequential;
    EXPECT_TRUE(static_cast<bool>(sequential.open(path)));
    EXPECT_TRUE(static_cast<bool>(sequential.header().version == CAPTURE_FORMAT_VERSION_4));
    auto decoded = sequential.read_next_block();
    EXPECT_TRUE(static_cast<bool>(decoded && decoded->raw_channels[2] == batch.raw_channels[2]));
    EXPECT_TRUE(static_cast<bool>(decoded->source == core::SignalSource::RecordingReplay));
    EXPECT_TRUE(static_cast<bool>(decoded->time_quality == batch.time_quality));
    EXPECT_TRUE(static_cast<bool>(
        std::abs(decoded->transforms[2].raw_to_physical(2548) + 12.75F) <
        1e-5F));
    EXPECT_TRUE(static_cast<bool>(sequential.audit_integrity().status == CaptureIntegrityStatus::Complete));
    IndexedCaptureReader indexed;
    EXPECT_TRUE(static_cast<bool>(indexed.open_file(path)));
    const auto indexed_block = indexed.read_block(0);
    EXPECT_TRUE(static_cast<bool>(indexed_block && indexed_block->time_quality == decoded->time_quality));
    const auto window = indexed.read_window(0, 2);
    EXPECT_TRUE(static_cast<bool>(window && window->channels[2].size() == 2));
    EXPECT_TRUE(static_cast<bool>(window->is_sample_rate_valid() && window->time_quality == decoded->time_quality));
    EXPECT_TRUE(static_cast<bool>(window->transforms[2].unit == core::PhysicalUnit::Amperes));
    const auto envelope = indexed.read_window(0, 2, 1);
    EXPECT_TRUE(static_cast<bool>(envelope && envelope->transforms[2].unit == core::PhysicalUnit::Amperes));
    EXPECT_TRUE(
        static_cast<bool>(std::abs(window->channels[2][1] + 12.75F) < 1e-5F));
    EXPECT_TRUE(static_cast<bool>(
        std::abs(indexed.index_entry(0).min_volts[2] + 12.75F) < 1e-5F));
    EXPECT_TRUE(static_cast<bool>(
        std::abs(indexed.index_entry(0).max_volts[2] + 0.25F) < 1e-5F));

    const auto csv = IndexedCaptureReplayTest_temp_dir() / "v4_transform.csv";
    ExportOptions options;
    options.channel_mask = 4;
    options.time_reference = TimeReference::SampleIndex;
    StreamingExporter exporter;
    EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(indexed, csv, options)));
    std::ifstream exported(csv);
    bool found = false;
    bool found_header = false;
    for (std::string line; std::getline(exported, line);) {
        found |= line == "1,-12.75000,0";
        found_header |= line == "SampleIndex,CH3_A,Gap";
    }
    EXPECT_TRUE(static_cast<bool>(found));
    EXPECT_TRUE(static_cast<bool>(found_header));
    for (const auto format : {ExportFileFormat::LegacyTsv, ExportFileFormat::Amr}) {
        options.format = format;
        const auto result = exporter.export_to_file(indexed, csv, options);
        EXPECT_TRUE(static_cast<bool>(!result && result.error() == core::DeviceError::NotSupported));
    }
    const auto volts = IndexedCaptureReplayTest_temp_dir() / "v4_transform_volts.lsrec";
    EXPECT_TRUE(static_cast<bool>(writer.open(volts, 50'000, 5)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(1, 2, 5))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));
    const auto manifest = IndexedCaptureReplayTest_temp_dir() / "v4_transform_session.json";
    {
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_path":"v4_transform.lsrec"},{"file_path":"v4_transform_volts.lsrec"}]})";
        EXPECT_TRUE(static_cast<bool>(output.good()));
    }
    EXPECT_TRUE(static_cast<bool>(indexed.open_session(manifest)));
    std::vector<CaptureWindowSpan> spans;
    const auto mixed_window = indexed.read_window(0, 4, 0, &spans);
    EXPECT_TRUE(static_cast<bool>(!mixed_window && mixed_window.error() == core::DeviceError::NotSupported && spans.empty()));
    options.format = ExportFileFormat::Csv;
    const auto mixed = IndexedCaptureReplayTest_temp_dir() / "v4_transform_mixed.csv";
    const auto result = exporter.export_to_file(indexed, mixed, options);
    EXPECT_TRUE(static_cast<bool>(!result && result.error() == core::DeviceError::NotSupported));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(mixed)));
    options.channel_mask = 1;
    const auto stable_csv = IndexedCaptureReplayTest_temp_dir() / "v4_transform_stable.csv";
    const auto stable_channel = exporter.export_to_file(indexed, stable_csv, options);
    EXPECT_TRUE(static_cast<bool>(stable_channel && stable_channel->samples_written_per_channel == 4));
    options.channel_mask = 4;
    options.sample_count = 2;
    EXPECT_TRUE(static_cast<bool>(exporter.export_to_file(indexed, mixed, options)));

    const auto recovered = IndexedCaptureReplayTest_temp_dir() / "v4_transform_recovered.lsrec";
    EXPECT_TRUE(static_cast<bool>(recover_capture(path, recovered)));
    EXPECT_TRUE(static_cast<bool>(sequential.open(recovered) && sequential.transform_extension()));
    EXPECT_TRUE(static_cast<bool>(
        std::abs(sequential.raw_transform(2).raw_to_physical(2548) + 12.75F) <
        1e-5F));

    sequential.close();
    std::fstream corrupted(recovered, std::ios::binary | std::ios::in | std::ios::out);
    corrupted.seekp(sizeof(CaptureFileHeader));
    corrupted.put('x');
    corrupted.close();
    EXPECT_TRUE(static_cast<bool>(!sequential.open(recovered)));
}

void test_window_crosses_multiple_recorded_gaps() {
    constexpr uint64_t start_ns = 9'007'199'254'740'993ULL;
    constexpr int BLOCK_SAMPLES = 128;
    constexpr int WINDOW_START_SAMPLE = 126;
    constexpr int WINDOW_SAMPLES = 260;
    constexpr int EXPORT_CHUNK_SAMPLES = 258; // The second gap is exactly at the chunk boundary.
    const auto path = IndexedCaptureReplayTest_temp_dir() / "window_multiple_gaps.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 1)));
    for (uint64_t seq = 0; seq < 4; ++seq) {
        auto batch = make_batch(seq, BLOCK_SAMPLES, 1);
        batch.host_timestamp_ns = start_ns + seq * FIXTURE_HOST_BATCH_STEP_NS;
        batch.has_discontinuity = seq == 1 || seq == 3;
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    std::vector<CaptureWindowSpan> spans;
    const auto data = reader.read_window(WINDOW_START_SAMPLE, WINDOW_SAMPLES, 0, &spans, 1);
    EXPECT_TRUE(static_cast<bool>(data && data->has_discontinuity));
    EXPECT_TRUE(static_cast<bool>(data->sample_rate_hz == 0.0));
    EXPECT_TRUE(static_cast<bool>(data->time_quality == core::TimeQuality::Unknown));
    EXPECT_TRUE(static_cast<bool>(data->channels[0].size() == 260));
    EXPECT_TRUE(static_cast<bool>(spans.size() == 4));
    EXPECT_TRUE(static_cast<bool>(spans[0].block_offset == 126 && spans[0].sample_count == 2));
    EXPECT_TRUE(static_cast<bool>(!spans[0].gap_before && !spans[2].gap_before));
    EXPECT_TRUE(static_cast<bool>(spans[1].gap_before && spans[1].window_offset == 2));
    EXPECT_TRUE(static_cast<bool>(spans[3].gap_before && spans[3].window_offset == 258));
    EXPECT_TRUE(static_cast<bool>(spans[0].sample_rate_hz == 50'000 && spans[3].sample_rate_hz == 50'000));
    EXPECT_TRUE(static_cast<bool>(data->host_timestamp_ns == start_ns + 2'520'000ULL));
    EXPECT_TRUE(static_cast<bool>(spans[3].estimated_host_time_ns(1) == start_ns + 30'020'000ULL));
    const auto after_gap = reader.read_window(BLOCK_SAMPLES, BLOCK_SAMPLES);
    EXPECT_TRUE(static_cast<bool>(after_gap && after_gap->has_discontinuity && after_gap->sample_rate_hz == 50'000));

    const auto display = reader.read_window(WINDOW_START_SAMPLE, WINDOW_SAMPLES, WINDOW_SAMPLES, nullptr, 1);
    EXPECT_TRUE(static_cast<bool>(display && display->channels[0].size() == 260));
    for (size_t sample = 0; sample < WINDOW_SAMPLES; ++sample) {
        if (sample == 2 || sample == 258) {
            EXPECT_TRUE(static_cast<bool>(std::isfinite(data->channels[0][sample])));
            EXPECT_TRUE(static_cast<bool>(std::isnan(display->channels[0][sample])));
        } else {
            EXPECT_TRUE(static_cast<bool>(display->channels[0][sample] == data->channels[0][sample]));
        }
    }

    ExportOptions options;
    options.start_sample = WINDOW_START_SAMPLE;
    options.sample_count = WINDOW_SAMPLES;
    options.chunk_samples = EXPORT_CHUNK_SAMPLES;
    for (const auto reference : {TimeReference::AbsoluteTimestamp, TimeReference::RelativeSeconds}) {
        const bool absolute = reference == TimeReference::AbsoluteTimestamp;
        const auto csv = IndexedCaptureReplayTest_temp_dir() /
            (absolute ? "window_gaps_absolute.csv" : "window_gaps_relative.csv");
        options.time_reference = reference;
        const auto exported = StreamingExporter{}.export_to_file(reader, csv, options);
        EXPECT_TRUE(static_cast<bool>(exported && exported->gaps_recorded == 2));
        std::ifstream input(csv);
        EXPECT_TRUE(static_cast<bool>(input));
        size_t row = 0;
        for (std::string line; std::getline(input, line);) {
            if (line.empty() || line.front() < '0' || line.front() > '9') {
                continue;
            }
            EXPECT_TRUE(static_cast<bool>(row < 260));
            const size_t sample = WINDOW_START_SAMPLE + row;
            const auto expected_ns = absolute
                ? start_ns + (sample / 128) * 10'000'000ULL + (sample % 128) * 20'000ULL
                : row * 20'000ULL;
            auto timestamp = line.substr(0, line.find(','));
            const auto point = timestamp.find('.');
            EXPECT_TRUE(static_cast<bool>(point != std::string::npos && timestamp.size() - point - 1 == 9));
            timestamp.erase(point, 1);
            EXPECT_TRUE(static_cast<bool>(std::stoull(timestamp) == expected_ns));
            EXPECT_TRUE(static_cast<bool>(line.ends_with(row == 2 || row == 258 ? ",1" : ",0")));
            ++row;
        }
        EXPECT_TRUE(static_cast<bool>(row == 260));
    }
}

void test_recovery_preserves_explicit_gaps() {
    const auto source = IndexedCaptureReplayTest_temp_dir() / "explicit_gaps.lsrec";
    const auto output = IndexedCaptureReplayTest_temp_dir() / "recovered_explicit_gaps.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 50'000, 1)));
    writer.enable_completion_trailer(true);
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 2, 1), Flag_GapDetected)));
    auto middle = make_batch(1, 2, 1);
    middle.has_discontinuity = true;
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(middle)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(2, 2, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close(true)));

    const auto recovered = recover_capture(source, output);
    EXPECT_TRUE(static_cast<bool>(recovered && recovered->success && recovered->gaps_detected == 3));
    EXPECT_TRUE(static_cast<bool>(recovered->valid_blocks_recovered == 3 && recovered->corrupted_blocks_discarded == 0));

    IndexedCaptureReader indexed;
    EXPECT_TRUE(static_cast<bool>(indexed.open_file(output)));
    EXPECT_TRUE(static_cast<bool>(indexed.index_entry(0).gap_before && indexed.index_entry(1).gap_before));
    EXPECT_TRUE(static_cast<bool>(!indexed.index_entry(2).gap_before));
    EXPECT_TRUE(static_cast<bool>((indexed.terminal_gap_offsets() == std::vector<uint64_t>{6})));

    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(output)));
    const auto first = reader.read_next_block();
    const auto second = reader.read_next_block();
    const auto third = reader.read_next_block();
    EXPECT_TRUE(static_cast<bool>(first && first->sequence_id == 0 && first->has_discontinuity));
    EXPECT_TRUE(static_cast<bool>(second && second->sequence_id == 1 && second->has_discontinuity));
    EXPECT_TRUE(static_cast<bool>(third && third->sequence_id == 2 && !third->has_discontinuity));
}

void test_indexed_payload_crc() {
    const auto path = IndexedCaptureReplayTest_temp_dir() / "indexed_crc.lsrec";
    constexpr size_t points_per_channel = 12;
    const auto batch = make_batch(0, points_per_channel, 0x05);
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 0x05, SampleStorageFormat::Float32_Volts)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader cached_index;
    EXPECT_TRUE(static_cast<bool>(cached_index.open_file(path)));
    cached_index.set_cache_memory_limit(0);
    const auto selected = cached_index.read_window(0, points_per_channel, 0, nullptr, 0x01);
    EXPECT_TRUE(static_cast<bool>(selected && selected->channels[0] == batch.channels[0] && selected->channels[2].empty()));
    EXPECT_TRUE(static_cast<bool>(cached_index.cache_memory_bytes() == 0));
    {
        constexpr auto unselected_channel = sizeof(CaptureFileHeader) + sizeof(BlockHeader) +
                                            points_per_channel * sizeof(float);
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(unselected_channel);
        char byte{};
        file.get(byte);
        EXPECT_TRUE(static_cast<bool>(file));
        file.seekp(unselected_channel);
        file.put(static_cast<char>(static_cast<unsigned char>(byte) ^ 1));
        EXPECT_TRUE(static_cast<bool>(file));
    }

    CaptureReader sequential;
    EXPECT_TRUE(static_cast<bool>(sequential.open(path)));
    const auto corrupt = sequential.read_next_block();
    EXPECT_TRUE(static_cast<bool>(!corrupt && corrupt.error() == ReadError::ChecksumMismatch));
    EXPECT_TRUE(static_cast<bool>(!cached_index.read_window(0, points_per_channel, 0, nullptr, 0x01)));
    IndexedCaptureReader rebuilt_index;
    EXPECT_TRUE(static_cast<bool>(!rebuilt_index.open_file(path)));
}

void test_indexed_terminal_gap_and_trailer() {
    const auto path = IndexedCaptureReplayTest_temp_dir() / "indexed_terminal.lsrec";
    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 1)));
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 12, 1))));
        EXPECT_TRUE(static_cast<bool>(writer.close(true)));
    }
    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    EXPECT_TRUE(static_cast<bool>((reader.terminal_gap_offsets() == std::vector<uint64_t>{12})));
    EXPECT_TRUE(static_cast<bool>(reader.read_window(0, 12)));
    reader.close();
    const auto empty = path.parent_path() / "indexed_terminal_empty.lsrec";
    const auto manifest = path.parent_path() / "indexed_terminal_empty.json";
    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(empty, 50'000, 1)));
        writer.enable_completion_trailer();
        EXPECT_TRUE(static_cast<bool>(writer.close()));
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_name":"indexed_terminal.lsrec"},{"file_name":"indexed_terminal_empty.lsrec"}]})";
    }
    EXPECT_TRUE(static_cast<bool>(reader.open_session(manifest)));
    EXPECT_TRUE(static_cast<bool>((reader.terminal_gap_offsets() == std::vector<uint64_t>{12})));
    EXPECT_TRUE(static_cast<bool>(reader.has_terminal_gap_at_end()));
    std::vector<float> lows, highs;
    std::vector<bool> gaps;
    std::vector<size_t> targets;
    reader.get_session_envelope(0, lows, highs, 1, &gaps, &targets);
    EXPECT_TRUE(static_cast<bool>((gaps == std::vector<bool>{true})));
    EXPECT_TRUE(static_cast<bool>((targets == std::vector<size_t>{0})));
    reader.close();
    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 1)));
        writer.enable_completion_trailer();
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 12, 1))));
        EXPECT_TRUE(static_cast<bool>(writer.close()));
    }
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    EXPECT_TRUE(static_cast<bool>(reader.terminal_gap_offsets().empty()));
    EXPECT_TRUE(static_cast<bool>(!reader.has_terminal_gap_at_end()));
    reader.close();
    CaptureReader sequential;
    {
        auto file = std::fstream(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(-static_cast<std::streamoff>(sizeof(CaptureCompletionTrailer)), std::ios::end);
        CaptureCompletionTrailer trailer{};
        EXPECT_TRUE(static_cast<bool>(file.read(reinterpret_cast<char*>(&trailer), sizeof(trailer))));
        trailer.total_samples_per_channel++;
        trailer.trailer_crc32 = calculate_trailer_crc32(trailer);
        file.seekp(-static_cast<std::streamoff>(sizeof(trailer)), std::ios::end);
        EXPECT_TRUE(static_cast<bool>(file.write(reinterpret_cast<const char*>(&trailer), sizeof(trailer))));
    }
    EXPECT_TRUE(static_cast<bool>(sequential.open(path)));
    const auto invalid = sequential.verify_remaining();
    EXPECT_TRUE(static_cast<bool>(!invalid && invalid.error() == ReadError::InvalidBlock));
    EXPECT_TRUE(static_cast<bool>(!reader.open_file(path)));
    sequential.close();

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 1)));
        writer.enable_completion_trailer();
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 12, 1))));
        EXPECT_TRUE(static_cast<bool>(writer.close()));
    }
    std::ofstream(path, std::ios::binary | std::ios::app).put('x');
    EXPECT_TRUE(static_cast<bool>(sequential.open(path)));
    const auto extra = sequential.verify_remaining();
    EXPECT_TRUE(static_cast<bool>(!extra && extra.error() == ReadError::ExtraData));
    EXPECT_TRUE(static_cast<bool>(!sequential.has_completion_trailer()));
    EXPECT_TRUE(static_cast<bool>(sequential.audit_integrity().status == CaptureIntegrityStatus::Corrupted));
    EXPECT_TRUE(static_cast<bool>(!reader.open_file(path)));
    EXPECT_TRUE(static_cast<bool>(reader.total_blocks() == 0));
}

// 1. Indexacao de arquivo unico
void test_indexing_single_file() {
    constexpr int BLOCK_COUNT = 50;
    const std::filesystem::path file_path = IndexedCaptureReplayTest_temp_dir() / "test_idx_single.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(file_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        writer.enable_completion_trailer(true);
        for (uint64_t i = 0; i < BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, 400)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    auto open_res = reader.open_file(file_path);
    EXPECT_TRUE(static_cast<bool>(open_res.has_value()));
    EXPECT_TRUE(static_cast<bool>(reader.is_open()));
    EXPECT_TRUE(static_cast<bool>(reader.total_blocks() == 50));
    EXPECT_TRUE(static_cast<bool>(reader.total_samples_per_channel() == 50 * 400));
    EXPECT_TRUE(static_cast<bool>(reader.sample_rate_hz() == 50'000.0));
    EXPECT_TRUE(static_cast<bool>(reader.channel_mask() == 0xFF));
    EXPECT_TRUE(static_cast<bool>(reader.start_timestamp_ns() == 1'000'000'000ULL));
    EXPECT_TRUE(static_cast<bool>(reader.end_timestamp_ns() == 1'000'000'000ULL + 49 * 10'000'000ULL));
    const auto end = reader.total_samples_per_channel();
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_sample_index(end - 1) == 49));
    EXPECT_TRUE(static_cast<bool>(!reader.seek_by_sample_index(end)));
    EXPECT_TRUE(static_cast<bool>(!reader.seek_by_sample_index(std::numeric_limits<uint64_t>::max())));
    EXPECT_TRUE(static_cast<bool>(reader.sample_rate_hz_at(end - 1) == 50'000.0 && reader.sample_rate_hz_at(end) == 0.0));
    const auto before_misses = reader.cache_misses();
    std::vector<CaptureWindowSpan> spans(1);
    const auto overruns_end = reader.read_window(end - 1, 2, 0, &spans);
    EXPECT_TRUE(static_cast<bool>(!overruns_end && overruns_end.error() == core::DeviceError::InvalidParameter && spans.empty()));
    const auto starts_at_end = reader.read_window(end, 1);
    EXPECT_TRUE(static_cast<bool>(!starts_at_end && starts_at_end.error() == core::DeviceError::InvalidParameter));
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == before_misses));
    EXPECT_TRUE(static_cast<bool>(reader.read_window(end - 1, 1)));

    std::atomic<bool> cancelled{true};
    const auto stopped = reader.open_file(file_path, &cancelled);
    EXPECT_TRUE(static_cast<bool>(!stopped && stopped.error() == core::DeviceError::OperationCancelled));
    EXPECT_TRUE(static_cast<bool>(!reader.is_open() && reader.total_blocks() == 0));
    cancelled = false;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(file_path, &cancelled) && reader.total_blocks() == 50));
    reader.close();
    safe_remove(file_path);
}

// 2. Latencia de busca aleatoria (seek < 5 ms)
void test_random_seek_latency() {
    constexpr int BLOCK_COUNT = 100;
    constexpr int BLOCK_SAMPLES = 200;
    constexpr int SEEK_COUNT = 1000;
    constexpr int SEEK_STRIDE_SAMPLES = 17;
    const std::filesystem::path file_path = IndexedCaptureReplayTest_temp_dir() / "test_seek_latency.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(file_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, BLOCK_SAMPLES)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(file_path).has_value()));

    // Percorre o dataset em uma sequência determinística que não segue a ordem do arquivo.
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t iter = 0; iter < SEEK_COUNT; ++iter) {
        uint64_t target_sample = (iter * SEEK_STRIDE_SAMPLES) % (BLOCK_COUNT * BLOCK_SAMPLES);
        auto block_idx = reader.seek_by_sample_index(target_sample);
        EXPECT_TRUE(static_cast<bool>(block_idx.has_value()));
        const auto& entry = reader.index_entry(*block_idx);
        EXPECT_TRUE(static_cast<bool>(target_sample >= entry.global_sample_offset));
        EXPECT_TRUE(static_cast<bool>(target_sample < entry.global_sample_offset + entry.points_per_channel));
    }
    const auto total_elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - t0).count();

    const double avg_us_per_seek = static_cast<double>(total_elapsed_us) / static_cast<double>(SEEK_COUNT);
    std::cout << "[LATENCIA MEDIA SEEK: " << avg_us_per_seek << " us] ";
    // Critério: latência de seek < 5 ms (5000 us)
    EXPECT_TRUE(static_cast<bool>(avg_us_per_seek < 5000.0));

    reader.close();
    safe_remove(file_path);
}

// 3. Cache LRU: Acertos (hits), erros (misses) e teto de memoria
void test_lru_cache_hit_and_eviction() {
    constexpr int CACHE_BUDGET_BYTES = 16 * 1024;
    constexpr int BLOCK_COUNT = 20;
    constexpr int BLOCK_SAMPLES = 1000;
    constexpr int LAST_BLOCK_TO_FORCE_EVICTION = 6;
    const std::filesystem::path file_path = IndexedCaptureReplayTest_temp_dir() / "test_lru_cache.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(file_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i, BLOCK_SAMPLES, 0x01)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(file_path).has_value()));

    reader.set_cache_memory_limit(CACHE_BUDGET_BYTES);

    // 1º acesso ao bloco 0: Cache Miss
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 0));
    auto b0 = reader.read_block(0);
    EXPECT_TRUE(static_cast<bool>(b0.has_value()));
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 1));
    EXPECT_TRUE(static_cast<bool>(reader.cache_hits() == 0));

    // 2º acesso ao bloco 0: Cache Hit
    auto b0_again = reader.read_block(0);
    EXPECT_TRUE(static_cast<bool>(b0_again.has_value()));
    EXPECT_TRUE(static_cast<bool>(reader.cache_hits() == 1));
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 1));

    // Lê blocos 1, 2, 3, 4, 5, 6 forçando evicção LRU
    for (size_t i = 1; i <= LAST_BLOCK_TO_FORCE_EVICTION; ++i) {
        EXPECT_TRUE(static_cast<bool>(reader.read_block(i).has_value()));
    }
    // O teto de memória configurado deve ser estritamente respeitado
    EXPECT_TRUE(static_cast<bool>(reader.cache_memory_bytes() <= CACHE_BUDGET_BYTES));

    // O bloco 0 foi descartado pelo algoritmo LRU; novo acesso deve gerar Miss
    EXPECT_TRUE(static_cast<bool>(reader.read_block(0).has_value()));
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 8));

    reader.set_cache_memory_limit(0);
    EXPECT_TRUE(static_cast<bool>(reader.read_block(0).has_value()));
    const auto uncached = reader.read_window(0, BLOCK_SAMPLES, 0);
    EXPECT_TRUE(static_cast<bool>(uncached.has_value()));
    EXPECT_TRUE(static_cast<bool>(uncached->channels[0] == b0->channels[0]));
    EXPECT_TRUE(static_cast<bool>(reader.cache_memory_bytes() == 0));
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 10));

    reader.close();
    safe_remove(file_path);
}

void test_cache_budget_includes_partial_scan() {
    constexpr int SAMPLES_PER_BLOCK = 64;
    const auto path = IndexedCaptureReplayTest_temp_dir() / "cache_partial_scan.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000.0, 0x03, SampleStorageFormat::Float32_Volts)));
    auto first = make_batch(0, SAMPLES_PER_BLOCK, 0x03);
    auto second = make_batch(1, SAMPLES_PER_BLOCK, 0x03);
    second.physical_scan_width = 2;
    second.trailing_adc_words = {42};
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(first)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(second)));
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    EXPECT_TRUE(static_cast<bool>(reader.read_block(0)));
    const auto one_block_budget = reader.cache_memory_bytes();
    EXPECT_TRUE(static_cast<bool>(one_block_budget > 0));
    reader.set_cache_memory_limit(one_block_budget);

    const auto block = reader.read_block(1);
    EXPECT_TRUE(static_cast<bool>(block && block->trailing_adc_words == second.trailing_adc_words));
    const auto previous_hits = reader.cache_hits();
    const auto window = reader.read_window(SAMPLES_PER_BLOCK, SAMPLES_PER_BLOCK, 0);
    EXPECT_TRUE(static_cast<bool>(window && window->channels[0] == second.channels[0]));
    EXPECT_TRUE(static_cast<bool>(reader.cache_hits() == previous_hits));
    EXPECT_TRUE(static_cast<bool>(reader.cache_memory_bytes() == one_block_budget));
    EXPECT_TRUE(static_cast<bool>(reader.read_block(0)));
    EXPECT_TRUE(static_cast<bool>(reader.cache_hits() == previous_hits + 1));
}

// 4. Visao geral do envelope da sessao (overview/mipmap) com zero carregamento de blocos na RAM
void test_session_envelope_overview_zero_load() {
    constexpr int BLOCK_COUNT = 30;
    const std::filesystem::path file_path = IndexedCaptureReplayTest_temp_dir() / "test_envelope_zero_load.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(file_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < BLOCK_COUNT; ++i) {
            auto batch = make_batch(i, DEFAULT_FIXTURE_BATCH_POINTS, 0x01);
            if (i == 0) {
                batch.channels[0].assign(batch.channels[0].size(), 2.0F);
                batch.channels[0][0] = std::numeric_limits<float>::infinity();
                batch.channels[0][1] = -std::numeric_limits<float>::infinity();
            } else if (i == 1) {
                batch.channels[0].assign(batch.channels[0].size(), std::numeric_limits<float>::quiet_NaN());
            }
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(file_path).has_value()));

    std::vector<float> min_v, max_v;
    reader.get_session_envelope(0, min_v, max_v);

    EXPECT_TRUE(static_cast<bool>(min_v.size() == 30));
    EXPECT_TRUE(static_cast<bool>(max_v.size() == 30));
    // Critério: nenhum bloco foi carregado no cache LRU/RAM para renderizar o overview
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 0));
    EXPECT_TRUE(static_cast<bool>(reader.cache_hits() == 0));

    EXPECT_TRUE(static_cast<bool>(min_v[0] == 2.0F && max_v[0] == 2.0F));
    EXPECT_TRUE(static_cast<bool>(std::isnan(min_v[1]) && std::isnan(max_v[1])));
    for (size_t i = 2; i < BLOCK_COUNT; ++i) {
        EXPECT_TRUE(static_cast<bool>(min_v[i] <= max_v[i]));
    }
    reader.get_session_envelope(1, min_v, max_v);
    EXPECT_TRUE(static_cast<bool>(min_v.size() == 30 && max_v.size() == 30));
    EXPECT_TRUE(static_cast<bool>(std::ranges::all_of(min_v, [](float value) { return std::isnan(value); })));
    EXPECT_TRUE(static_cast<bool>(std::ranges::all_of(max_v, [](float value) { return std::isnan(value); })));

    reader.close();
    safe_remove(file_path);
}

// 5. Leitura de janela arbitraria com decimacao por envelope min/max
void test_overview_preserves_peaks_and_gaps_after_compaction() {
    constexpr int BLOCK_COUNT_TO_FORCE_COMPACTION = 1025;
    constexpr int NEGATIVE_PEAK_BLOCK = 511;
    constexpr int POSITIVE_PEAK_BLOCK = 1024;
    constexpr int GAP_BLOCK = 513;
    const auto path = IndexedCaptureReplayTest_temp_dir() / "compacted_overview.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50000, 0x01)));
    for (uint64_t i = 0; i < BLOCK_COUNT_TO_FORCE_COMPACTION; ++i) {
        auto batch = make_batch(i, 1, 0x01);
        batch.channels[0][0] = i == NEGATIVE_PEAK_BLOCK ? -12.0F : i == POSITIVE_PEAK_BLOCK ? 23.0F : 0.0F;
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch, i == GAP_BLOCK ? Flag_GapDetected : 0)));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader(IndexedCaptureReader::EnvelopeMode::Overview);
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    std::vector<float> minimum, maximum;
    std::vector<bool> gaps;
    std::vector<size_t> targets;
    reader.get_session_envelope(0, minimum, maximum, 0, &gaps, &targets);
    EXPECT_TRUE(static_cast<bool>(minimum.size() == 257 && maximum.size() == 257 && gaps.size() == 257));
    EXPECT_TRUE(
        static_cast<bool>(minimum[127] == -12.0F && maximum.back() == 23.0F));
    EXPECT_TRUE(static_cast<bool>(gaps[128] && std::count(gaps.begin(), gaps.end(), true) == 1));
    EXPECT_TRUE(static_cast<bool>(targets.size() == 257 && targets[127] == 508 && targets[128] == 513 && targets.back() == 1024));
    const auto pulse = reader.read_window(1024, 1);
    EXPECT_TRUE(static_cast<bool>(pulse && pulse->channels[0] ==
                                               std::vector<float>{23.0F}));
}

void test_dense_block_attributes_preserve_gap_locations() {
    constexpr int BLOCK_COUNT_ACROSS_ATTRIBUTE_CHUNKS = 4200;
    const auto path = IndexedCaptureReplayTest_temp_dir() / "alternating-gaps.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000, 1)));
    for (uint64_t i = 0; i < BLOCK_COUNT_ACROSS_ATTRIBUTE_CHUNKS; ++i) {
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(
            make_batch(i, 1, 1), i % 2 ? Flag_GapDetected : 0)));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    IndexedCaptureReader reader(IndexedCaptureReader::EnvelopeMode::Overview);
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path)));
    for (size_t block : {size_t{0}, size_t{1}, size_t{4095}, size_t{4096}, size_t{4199}}) {
        EXPECT_TRUE(static_cast<bool>(reader.index_entry(block).gap_before == (block % 2 != 0)));
        const auto batch = reader.read_block(block);
        EXPECT_TRUE(static_cast<bool>(batch && batch->has_discontinuity == (block % 2 != 0)));
    }
    std::vector<float> minimum, maximum;
    std::vector<bool> gaps;
    std::vector<size_t> targets;
    reader.get_session_envelope(0, minimum, maximum, 1, &gaps, &targets);
    EXPECT_TRUE(static_cast<bool>(gaps == std::vector<bool>{true} && targets == std::vector<size_t>{1}));
}

void test_windowed_read_and_decimation() {
    constexpr int BLOCK_COUNT = 20;
    constexpr int ENVELOPE_BUCKETS = 5;
    constexpr int DISPLAY_POINT_BUDGET = 512;
    constexpr int WINDOW_START_SAMPLE = 1200;
    constexpr int WINDOW_SAMPLES = 2500;
    const std::filesystem::path file_path = IndexedCaptureReplayTest_temp_dir() / "test_window_decimate.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(file_path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < BLOCK_COUNT; ++i) {
            const auto sequence = i >= 4 ? i + 1 : i;
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(sequence, DEFAULT_FIXTURE_BATCH_POINTS, 0x01)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(file_path).has_value()));

    // Solicita uma fatia de 2500 amostras a partir do índice 1200 com decimação para 512 pontos de tela
    std::vector<float> minimum, maximum;
    std::vector<bool> gaps;
    reader.get_session_envelope(0, minimum, maximum, ENVELOPE_BUCKETS, &gaps);
    EXPECT_TRUE(static_cast<bool>((gaps == std::vector<bool>{false, true, false, false, false})));
    EXPECT_TRUE(static_cast<bool>(std::isfinite(maximum[1])));
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 0));

    IndexedCaptureReader overview(IndexedCaptureReader::EnvelopeMode::Overview);
    EXPECT_TRUE(static_cast<bool>(overview.open_file(file_path)));
    EXPECT_TRUE(static_cast<bool>(overview.index_entry(3).seq_id == 3 && overview.index_entry(4).seq_id == 5));
    const auto after_gap = overview.read_block(4);
    EXPECT_TRUE(static_cast<bool>(after_gap && after_gap->sequence_id == 5 && after_gap->has_discontinuity));
    std::vector<float> grouped_minimum, grouped_maximum;
    overview.get_session_envelope(0, grouped_minimum, grouped_maximum, ENVELOPE_BUCKETS, &gaps);
    EXPECT_TRUE(static_cast<bool>((gaps == std::vector<bool>{false, true, false, false, false})));
    EXPECT_TRUE(static_cast<bool>(grouped_minimum == minimum));
    EXPECT_TRUE(static_cast<bool>(grouped_maximum == maximum));
    EXPECT_TRUE(static_cast<bool>(overview.cache_misses() == 1));

    auto win_res = reader.read_window(WINDOW_START_SAMPLE, WINDOW_SAMPLES, DISPLAY_POINT_BUDGET);
    EXPECT_TRUE(static_cast<bool>(win_res.has_value()));
    const auto& win = *win_res;

    // A contagem de amostras da janela decimada respeita o orçamento de tela
    EXPECT_TRUE(static_cast<bool>(win.channels[0].size() <= DISPLAY_POINT_BUDGET));
    EXPECT_FALSE(win.channels[0].empty());
    EXPECT_TRUE(static_cast<bool>(std::ranges::any_of(win.channels[0], [](float value) { return std::isnan(value); })));

    const auto display = reader.read_window(1998, 4, DISPLAY_POINT_BUDGET);
    EXPECT_TRUE(static_cast<bool>(display && display->has_discontinuity && !display->is_sample_rate_valid()));
    EXPECT_TRUE(static_cast<bool>(std::isnan(display->channels[0][2])));
    EXPECT_TRUE(static_cast<bool>(std::isfinite(display->channels[0][1]) && std::isfinite(display->channels[0][3])));
    const auto full = reader.read_window(1998, 4);
    EXPECT_TRUE(static_cast<bool>(full && std::isfinite(full->channels[0][2])));

    reader.close();
    safe_remove(file_path);
}

void test_manifest_relative_segment_path() {
    const auto directory = IndexedCaptureReplayTest_temp_dir() / "relative session";
    const auto segments = directory / "nested";
    std::filesystem::create_directories(segments);
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(segments / "segment.lsrec", 50'000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(0, 12, 1))));
    EXPECT_TRUE(static_cast<bool>(writer.close()));
    const auto manifest = directory / "session.json";
    {
        std::ofstream output(manifest);
        output << R"({"segments":[{"file_path":"nested/segment.lsrec"}]})";
        EXPECT_TRUE(static_cast<bool>(output.good()));
    }
    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_session(manifest)));
    EXPECT_TRUE(static_cast<bool>(reader.total_samples_per_channel() == 12));
    EXPECT_TRUE(static_cast<bool>(reader.read_block(0)));
    for (const auto count : {"-1", "0.5", R"("2")", "null", "4294967296", "2"}) {
        {
            std::ofstream output(manifest);
            output << R"({"trailing_omitted_segments":)" << count
                   << R"(,"segments":[{"file_path":"nested/segment.lsrec"}]})";
            EXPECT_TRUE(static_cast<bool>(output.good()));
        }
        const auto opened = reader.open_session(manifest);
        if (std::string_view(count) == "2") {
            EXPECT_TRUE(static_cast<bool>(opened && reader.has_terminal_gap_at_end()));
        } else {
            EXPECT_TRUE(static_cast<bool>(!opened && opened.error() == core::DeviceError::InvalidParameter));
            EXPECT_TRUE(static_cast<bool>(!reader.is_open() && reader.total_blocks() == 0));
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
            EXPECT_TRUE(static_cast<bool>(output.good()));
        }
        const auto opened = reader.open_session(manifest);
        EXPECT_TRUE(static_cast<bool>(!opened && opened.error() == core::DeviceError::InvalidParameter));
        EXPECT_TRUE(static_cast<bool>(!reader.is_open() && reader.total_blocks() == 0));
    }
    for (const auto version : {"2", "1.5", R"("1")"}) {
        {
            std::ofstream output(manifest);
            output << R"({"manifest_version":)" << version
                   << R"(,"segments":[{"file_path":"nested/segment.lsrec"}]})";
            EXPECT_TRUE(static_cast<bool>(output.good()));
        }
        const auto invalid = reader.open_session(manifest);
        EXPECT_TRUE(static_cast<bool>(!invalid && invalid.error() == core::DeviceError::InvalidParameter));
        EXPECT_TRUE(static_cast<bool>(!reader.is_open() && reader.total_blocks() == 0));
    }
    {
        std::ofstream output(manifest, std::ios::binary);
        output << "{\"segments\":[{\"file_path\":\"nested/segment.lsrec\"},"
                  "{\"file_name\":\"" << static_cast<char>(0xFF) << ".lsrec\"}]}";
        EXPECT_TRUE(static_cast<bool>(output.good()));
    }
    EXPECT_TRUE(static_cast<bool>(!reader.open_session(manifest)));
    EXPECT_TRUE(static_cast<bool>(!reader.is_open() && reader.total_blocks() == 0));
    for (const auto key : {"file_path", "file_name"}) {
        {
            std::ofstream output(manifest, std::ios::binary);
            output << "{\"segments\":[{\"" << key <<
                R"(": "nested/segment.lsrec\u0000suffix"}]})";
            EXPECT_TRUE(static_cast<bool>(output.good()));
        }
        const auto invalid = reader.open_session(manifest);
        EXPECT_TRUE(static_cast<bool>(!invalid && invalid.error() == core::DeviceError::InvalidParameter));
        EXPECT_TRUE(static_cast<bool>(!reader.is_open() && reader.total_blocks() == 0));
    }
}

// 6. Navegacao multi-segmento transparente via session_manifest.json (G16)
void test_multi_segment_session_navigation() {
    constexpr int SEGMENT_LIMIT_BYTES = 4 * 1024;
    constexpr int MIN_DISK_FREE_BYTES = 1024;
    constexpr int BLOCK_SAMPLES = 200;
    constexpr int NEGATIVE_PEAK_BLOCK_INDEX = 11;
    constexpr int LAST_PEAK_BLOCK_INDEX = 23;
    const std::filesystem::path base = IndexedCaptureReplayTest_temp_dir() / "test_multi_seg_nav.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = SEGMENT_LIMIT_BYTES; // Force at least three segments.
    policy.min_disk_free_bytes = MIN_DISK_FREE_BYTES;

    RotatingCaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy).has_value()));

    constexpr uint64_t total_blocks = 24;
    for (uint64_t i = 0; i < total_blocks; ++i) {
        auto batch = make_batch(i, BLOCK_SAMPLES, 0x01);
        batch.channels[0].assign(BLOCK_SAMPLES, 0.0F);
        if (i == 0) {
            batch.channels[0][0] = 8.0F;
        }
        if (i == NEGATIVE_PEAK_BLOCK_INDEX) {
            batch.channels[0].back() = -9.0F;
        }
        if (i == LAST_PEAK_BLOCK_INDEX) {
            batch.channels[0].back() = 10.0F;
        }
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch).has_value()));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));

    const auto manifest = writer.manifest_path();
    EXPECT_TRUE(static_cast<bool>(std::filesystem::exists(manifest)));
    auto segs = writer.segments();
    EXPECT_TRUE(static_cast<bool>(segs.size() >= 3));

    // Abre a sessão particionada inteira usando o leitor indexado
    IndexedCaptureReader reader;
    auto open_res = reader.open_session(manifest);
    EXPECT_TRUE(static_cast<bool>(open_res.has_value()));

    EXPECT_TRUE(static_cast<bool>(reader.total_blocks() == total_blocks));
    EXPECT_TRUE(static_cast<bool>(reader.total_samples_per_channel() == total_blocks * 200));
    std::vector<float> lows, highs;
    reader.get_session_envelope(0, lows, highs, 3);
    EXPECT_TRUE(
        static_cast<bool>((lows == std::vector<float>{0.0F, -9.0F, 0.0F})));
    EXPECT_TRUE(
        static_cast<bool>((highs == std::vector<float>{8.0F, 0.0F, 10.0F})));
    EXPECT_TRUE(static_cast<bool>(reader.cache_misses() == 0));
    const auto zoom = reader.read_window(2398, 2);
    EXPECT_TRUE(static_cast<bool>(
        zoom && (zoom->channels[0] == std::vector<float>{0.0F, -9.0F})));

    // Busca e lê amostras no segmento 1, 2 e 3 de forma unificada
    auto b_first = reader.read_block(0);
    EXPECT_TRUE(static_cast<bool>(b_first.has_value()));
    EXPECT_TRUE(static_cast<bool>(b_first->sequence_id == 0));

    auto b_last = reader.read_block(total_blocks - 1);
    EXPECT_TRUE(static_cast<bool>(b_last.has_value()));
    EXPECT_TRUE(static_cast<bool>(b_last->sequence_id == total_blocks - 1));

    reader.close();

    for (const auto& s : segs) {
        safe_remove(s.file_path);
    }
    safe_remove(manifest);
}

void test_timestamp_seek_with_regression_across_word_boundary() {
    constexpr int FIRST_BLOCK_SAMPLES = 16;
    const auto path = IndexedCaptureReplayTest_temp_dir() / "test_timestamp_regression.lsrec";
    safe_remove(path);
    constexpr uint64_t boundary = uint64_t{1} << 32;
    // The first pair appears continuous at 50 kSa/s using only host timestamps.
    constexpr uint64_t apparent_next = boundary - 1 + 320'000;
    constexpr std::array timestamps{boundary - 1, apparent_next, boundary, apparent_next};
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
    for (size_t block = 0; block < timestamps.size(); ++block) {
        auto batch = make_batch(block, FIRST_BLOCK_SAMPLES + block, 0x01);
        batch.host_timestamp_ns = timestamps[block];
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch).has_value()));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(path).has_value()));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_timestamp(boundary - 2) == 0));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_timestamp(boundary) == 2));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_timestamp(apparent_next - 1) == 2));
    EXPECT_TRUE(static_cast<bool>(reader.seek_by_timestamp(apparent_next) == 3));
    EXPECT_TRUE(static_cast<bool>(reader.total_samples_per_channel() == 70));
    for (size_t block = 0; block < timestamps.size(); ++block) {
        const auto entry = reader.index_entry(block);
        EXPECT_TRUE(static_cast<bool>(entry.timestamp_ns == timestamps[block]));
        EXPECT_TRUE(static_cast<bool>(entry.points_per_channel == 16 + block));
        EXPECT_TRUE(static_cast<bool>(reader.seek_by_sample_index(entry.global_sample_offset + entry.points_per_channel - 1) == block));
    }
    EXPECT_TRUE(static_cast<bool>(!reader.seek_by_sample_index(70)));
    const auto window = reader.read_window(0, 33, 0, nullptr, 0x01);
    EXPECT_TRUE(static_cast<bool>(window && window->sample_count(0) == 33 && !window->has_discontinuity));
    EXPECT_TRUE(static_cast<bool>(!window->is_sample_rate_valid()));
    reader.close();
    safe_remove(path);
}

// 7. Teto de memória do cache na leitura repetida do dataset.
void test_ram_ceiling_under_large_replay() {
    constexpr int BLOCK_COUNT = 40;
    constexpr int CACHE_BUDGET_BYTES = 32 * 1024 * 1024;
    constexpr int READ_COUNT = 200;
    constexpr int READ_STRIDE_BLOCKS = 13;
    const std::filesystem::path file_path = IndexedCaptureReplayTest_temp_dir() / "test_ram_ceiling.lsrec";
    safe_remove(file_path);

    {
        CaptureWriter writer;
        EXPECT_TRUE(static_cast<bool>(writer.open(file_path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value()));
        for (uint64_t i = 0; i < BLOCK_COUNT; ++i) {
            EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_batch(i)).has_value()));
        }
        EXPECT_TRUE(static_cast<bool>(writer.close().has_value()));
    }

    IndexedCaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open_file(file_path).has_value()));
    reader.set_cache_memory_limit(CACHE_BUDGET_BYTES);

    for (size_t iter = 0; iter < READ_COUNT; ++iter) {
        size_t blk = (iter * READ_STRIDE_BLOCKS) % BLOCK_COUNT;
        auto b = reader.read_block(blk);
        EXPECT_TRUE(static_cast<bool>(b.has_value()));
    }

    EXPECT_TRUE(static_cast<bool>(reader.cache_memory_bytes() <= CACHE_BUDGET_BYTES));

    reader.close();
    safe_remove(file_path);
}

} // namespace


class IndexedCaptureReplayTest : public ::testing::Test {
protected:
    void SetUp() override {
        temp_ = std::make_unique<test::TempDirectory>();
        g_IndexedCaptureReplayTest_dir = &temp_->path();
    }
    void TearDown() override {
        g_IndexedCaptureReplayTest_dir = nullptr;
        temp_.reset();
    }
    std::unique_ptr<test::TempDirectory> temp_;
};

TEST_F(IndexedCaptureReplayTest, OverviewExtremaAcrossPayloadChunks) {
    test_overview_extrema_across_payload_chunks();
}

TEST_F(IndexedCaptureReplayTest, OverviewPreservesPeaksAndGapsAfterCompaction) {
    test_overview_preserves_peaks_and_gaps_after_compaction();
}

TEST_F(IndexedCaptureReplayTest, DenseBlockAttributesPreserveGapLocations) {
    test_dense_block_attributes_preserve_gap_locations();
}

TEST_F(IndexedCaptureReplayTest, IndexedTerminalGapAndTrailer) {
    test_indexed_terminal_gap_and_trailer();
}

TEST_F(IndexedCaptureReplayTest, IndexedPayloadCrc) {
    test_indexed_payload_crc();
}

TEST_F(IndexedCaptureReplayTest, RecoveryPreservesExplicitGaps) {
    test_recovery_preserves_explicit_gaps();
}

TEST_F(IndexedCaptureReplayTest, WindowCrossesMultipleRecordedGaps) {
    test_window_crosses_multiple_recorded_gaps();
}

TEST_F(IndexedCaptureReplayTest, RawRangesInIndexAndWindow) {
    test_raw_ranges_in_index_and_window();
}

TEST_F(IndexedCaptureReplayTest, RecordedBlockTimeQuality) {
    test_recorded_block_time_quality();
}

TEST_F(IndexedCaptureReplayTest, RawTransformExtension) {
    test_raw_transform_extension();
}

TEST_F(IndexedCaptureReplayTest, IndexingSingleFile) {
    test_indexing_single_file();
}

TEST_F(IndexedCaptureReplayTest, TimestampSeekWithRegressionAcrossWordBoundary) {
    test_timestamp_seek_with_regression_across_word_boundary();
}

TEST_F(IndexedCaptureReplayTest, RandomSeekLatency) {
    test_random_seek_latency();
}

TEST_F(IndexedCaptureReplayTest, LruCacheHitAndEviction) {
    test_lru_cache_hit_and_eviction();
}

TEST_F(IndexedCaptureReplayTest, CacheBudgetIncludesPartialScan) {
    test_cache_budget_includes_partial_scan();
}

TEST_F(IndexedCaptureReplayTest, LargeSelectiveRawWindowCachesOnReuse) {
    const auto path = IndexedCaptureReplayTest_temp_dir() / "selective_raw_window.lsrec";
    constexpr size_t points = 20'000;
    constexpr size_t window_points = 64;
    constexpr size_t first_sample = 123;
    constexpr uint8_t recorded_channels = 0x81;
    constexpr uint8_t selected_channel = 0x01;
    constexpr double rate = 50'000;
    CaptureTransformExtension extension;
    extension.curves[0].size = 3;
    extension.curves[0].points[0] = {-400.0F, -0.3F};
    extension.curves[0].points[2] = {200.0F, 0.5F};
    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, rate, recorded_channels, SampleStorageFormat::RawAdc12_Int16,
                            0, 0, CaptureCreation::Exclusive, std::nullopt, false, extension));
    core::SampleBatch batch;
    batch.raw_channels[0].assign(points, 2148);
    batch.raw_channels[7].assign(points, 1848);
    ASSERT_TRUE(writer.write_batch(batch));
    ASSERT_TRUE(writer.close());

    IndexedCaptureReader reader;
    ASSERT_TRUE(reader.open_file(path));
    const auto read = [&] { return reader.read_window(first_sample, window_points, 0, nullptr, selected_channel); };
    const auto first = read();
    ASSERT_TRUE(first);
    EXPECT_EQ(first->channels[0], std::vector<float>(window_points, 0.25F));
    EXPECT_TRUE(first->channels[7].empty());
    EXPECT_EQ(reader.cache_memory_bytes(), 0U);

    const auto second = read();
    ASSERT_TRUE(second);
    EXPECT_EQ(second->channels, first->channels);
    EXPECT_GT(reader.cache_memory_bytes(), 0U);
    const auto third = read();
    ASSERT_TRUE(third);
    EXPECT_EQ(third->channels, first->channels);
    EXPECT_EQ(reader.cache_misses(), 2U);
    EXPECT_EQ(reader.cache_hits(), 1U);
}

TEST_F(IndexedCaptureReplayTest, SessionEnvelopeOverviewZeroLoad) {
    test_session_envelope_overview_zero_load();
}

TEST_F(IndexedCaptureReplayTest, WindowedReadAndDecimation) {
    test_windowed_read_and_decimation();
}

TEST_F(IndexedCaptureReplayTest, MultiSegmentSessionNavigation) {
    test_multi_segment_session_navigation();
}

TEST_F(IndexedCaptureReplayTest, ManifestRelativeSegmentPath) {
    test_manifest_relative_segment_path();
}

TEST_F(IndexedCaptureReplayTest, RamCeilingUnderLargeReplay) {
    test_ram_ceiling_under_large_replay();
}
