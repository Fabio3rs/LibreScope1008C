#include <gtest/gtest.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/service/acquisition.hpp"
#include "support/temp_directory.hpp"

using namespace hantek;
using namespace hantek::recording;

TEST(CaptureRecordingTest, Crc32Calculation) {
    std::string test_data = "123456789";
    auto span = std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(test_data.data()), test_data.size());
    EXPECT_EQ(Crc32::calculate(span), 0xCBF43926U);
}

TEST(CaptureRecordingTest, BasicWriteReadRoundtrip) {
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 200'000.0;
    constexpr double FIXTURE_BATCH_STEP_S = 0.001;
    constexpr int SAMPLE_VALUE_STEP_PER_BLOCK = 1000;
    test::TempDirectory temp;
    const std::filesystem::path test_path = temp.path() / "temp_roundtrip_test.lsrec";

    CaptureWriter writer;
    ASSERT_TRUE(writer.open(test_path, FIXTURE_SAMPLE_RATE_HZ, 0x03, SampleStorageFormat::Float32_Volts).has_value());
    EXPECT_TRUE(writer.is_open());
    {
        CaptureReader observer;
        ASSERT_TRUE(observer.open(test_path).has_value());
        EXPECT_TRUE(observer.verify_remaining().has_value());
        EXPECT_EQ(observer.valid_blocks_read(), 0U);
    }

    constexpr std::array block_sizes{200U, 7U, 180U, 1U, 300U};
    const size_t num_blocks = block_sizes.size();

    for (size_t b = 0; b < num_blocks; ++b) {
        const auto pts_per_block = block_sizes[b];
        core::SampleBatch batch{};
        batch.sequence_id = b;
        batch.timestamp_seconds = static_cast<double>(b) * FIXTURE_BATCH_STEP_S;
        batch.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;

        batch.channels[0].resize(pts_per_block);
        batch.channels[1].resize(pts_per_block);

        for (size_t i = 0; i < pts_per_block; ++i) {
            const auto sample_value = b * SAMPLE_VALUE_STEP_PER_BLOCK + i;
            batch.channels[0][i] = static_cast<float>(sample_value);
            batch.channels[1][i] = static_cast<float>(-(static_cast<int>(sample_value)));
        }

        ASSERT_TRUE(writer.write_batch(batch).has_value());
        if (b == 0) {
            EXPECT_EQ(writer.flushed_blocks(), 0U);
            EXPECT_TRUE(writer.flush().has_value());
            CaptureWriter moved(std::move(writer));
            EXPECT_TRUE(moved.is_open());
            // NOLINTNEXTLINE(bugprone-use-after-move): moving leaves the source writer closed.
            EXPECT_FALSE(writer.is_open());
            writer = std::move(moved);
            EXPECT_EQ(writer.flushed_blocks(), 1U);
        }
    }

    EXPECT_TRUE(writer.close().has_value());
    EXPECT_FALSE(writer.is_open());
    EXPECT_EQ(writer.flushed_blocks(), num_blocks);

    CaptureReader reader;
    ASSERT_TRUE(reader.open(test_path).has_value());
    EXPECT_TRUE(reader.is_open());
    EXPECT_EQ(reader.header().channel_count, 2);
    EXPECT_EQ(reader.header().sample_rate_hz, 200'000.0);

    auto all_batches = reader.read_all_batches();
    ASSERT_TRUE(all_batches.has_value());
    ASSERT_EQ(all_batches->size(), num_blocks);
    EXPECT_EQ(reader.valid_blocks_read(), num_blocks);
    EXPECT_EQ(reader.corrupted_blocks_count(), 0U);
    EXPECT_EQ(reader.gaps_detected(), 0U);
    EXPECT_FALSE(reader.is_truncated());

    for (size_t b = 0; b < num_blocks; ++b) {
        const auto pts_per_block = block_sizes[b];
        const auto& batch = (*all_batches)[b];
        EXPECT_EQ(batch.sequence_id, b);
        ASSERT_EQ(batch.channels[0].size(), pts_per_block);
        ASSERT_EQ(batch.channels[1].size(), pts_per_block);
        for (size_t i = 0; i < pts_per_block; ++i) {
            EXPECT_EQ(batch.channels[0][i], static_cast<float>(b * 1000 + i));
            EXPECT_EQ(batch.channels[1][i], static_cast<float>(-(static_cast<int>(b * 1000 + i))));
        }
    }

    reader.close();
}

TEST(CaptureRecordingTest, SequenceGapDetection) {
    test::TempDirectory temp;
    const std::filesystem::path test_path = temp.path() / "temp_gap_test.lsrec";

    CaptureWriter writer;
    ASSERT_TRUE(writer.open(test_path, 100'000.0, 0x01).has_value());

    core::SampleBatch b0{};
    b0.sequence_id = 0;
    b0.channels[0] = {1.0F, 2.0F};
    ASSERT_TRUE(writer.write_batch(b0).has_value());

    core::SampleBatch b1{};
    b1.sequence_id = 1;
    b1.channels[0] = {3.0F, 4.0F};
    b1.gap_duration_ns = 1'000;
    ASSERT_TRUE(writer.write_batch(b1).has_value());

    core::SampleBatch b10{};
    b10.sequence_id = 10;
    b10.channels[0] = {5.0F, 6.0F};
    ASSERT_TRUE(writer.write_batch(b10).has_value());
    EXPECT_TRUE(writer.close().has_value());

    CaptureReader reader;
    ASSERT_TRUE(reader.open(test_path).has_value());
    auto batches = reader.read_all_batches();
    ASSERT_TRUE(batches.has_value());
    ASSERT_EQ(batches->size(), 3U);
    EXPECT_FALSE((*batches)[0].has_discontinuity);
    EXPECT_TRUE((*batches)[1].has_discontinuity);
    EXPECT_TRUE((*batches)[2].has_discontinuity);
    EXPECT_EQ(reader.gaps_detected(), 2U);
    reader.close();
}

TEST(CaptureRecordingTest, CorruptedCrcDetection) {
    test::TempDirectory temp;
    const std::filesystem::path test_path = temp.path() / "temp_crc_corrupt_test.lsrec";

    CaptureWriter writer;
    ASSERT_TRUE(writer.open(test_path, 100'000.0, 0x01).has_value());

    core::SampleBatch b{};
    b.sequence_id = 0;
    b.channels[0] = {1.0F, 2.0F, 3.0F, 4.0F};
    ASSERT_TRUE(writer.write_batch(b).has_value());
    EXPECT_TRUE(writer.close().has_value());

    {
        std::fstream file(test_path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(sizeof(CaptureFileHeader) + sizeof(BlockHeader) + 2);
        file.put(static_cast<char>(0xFF));
    }

    CaptureReader reader;
    ASSERT_TRUE(reader.open(test_path).has_value());
    auto next = reader.read_next_block();
    ASSERT_FALSE(next.has_value());
    EXPECT_EQ(next.error(), ReadError::ChecksumMismatch);
    EXPECT_EQ(reader.corrupted_blocks_count(), 1U);
    reader.close();
}

TEST(CaptureRecordingTest, TruncatedRecoverySimulatingCrash) {
    test::TempDirectory temp;
    const std::filesystem::path test_path = temp.path() / "temp_trunc_test.lsrec";

    CaptureWriter writer;
    ASSERT_TRUE(writer.open(test_path, 100'000.0, 0x01).has_value());
    for (int i = 0; i < 4; ++i) {
        core::SampleBatch b{};
        b.sequence_id = i;
        b.channels[0] = {10.0F, 20.0F, 30.0F};
        ASSERT_TRUE(writer.write_batch(b).has_value());
    }
    EXPECT_TRUE(writer.close().has_value());

    auto full_size = std::filesystem::file_size(test_path);
    constexpr int TRUNCATED_TAIL_BYTES = 10;
    std::filesystem::resize_file(test_path, full_size - TRUNCATED_TAIL_BYTES);

    CaptureReader reader;
    ASSERT_TRUE(reader.open(test_path).has_value());
    auto batches = reader.read_all_batches();
    ASSERT_TRUE(batches.has_value());
    EXPECT_EQ(batches->size(), 3U);
    EXPECT_TRUE(reader.is_truncated());
    reader.close();
}

TEST(CaptureRecordingTest, SimulatedStreamingToWriter) {
    test::TempDirectory temp;
    const std::filesystem::path test_path = temp.path() / "temp_stream_sim.lsrec";

    CaptureWriter writer;
    ASSERT_TRUE(writer.open(test_path, 200'000.0, 0x03).has_value());

    backends::SimulatedDevice sim;
    ASSERT_TRUE(sim.open().has_value());

    std::atomic<int> batches_received{0};
    sim.set_data_callback([&writer, &batches_received](const core::SampleBatch& batch) {
        (void)writer.write_batch(batch);
        batches_received.fetch_add(1);
    });

    ASSERT_TRUE(sim.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    constexpr auto CAPTURE_DURATION = std::chrono::milliseconds(250);
    std::this_thread::sleep_for(CAPTURE_DURATION);
    ASSERT_TRUE(sim.stop_acquisition().has_value());
    sim.close();
    EXPECT_TRUE(writer.close().has_value());

    EXPECT_GE(batches_received.load(), 2);
    EXPECT_TRUE(std::filesystem::exists(test_path));

    CaptureReader reader;
    ASSERT_TRUE(reader.open(test_path).has_value());
    auto batches = reader.read_all_batches();
    ASSERT_TRUE(batches.has_value());
    EXPECT_GE(batches->size(), 2U);
    EXPECT_EQ(reader.corrupted_blocks_count(), 0U);
    reader.close();
}

TEST(CaptureRecordingTest, CheckedWriterAndRawRoundtrip) {
    constexpr int AGGREGATE_RATE_HZ = 1000;
    constexpr int CHANNEL_RATE_HZ = 500;
    constexpr int CAPTURE_CHANNEL_MASK = 0x81;
    constexpr int LAST_ACTIVE_CHANNEL_INDEX = 7;
    constexpr int MAX_VALID_ADC_CODE = 4095;
    constexpr int OUT_OF_RANGE_ADC_CODE = 4096;
    constexpr int MIDPOINT_ADC_CODE = 2048;
    test::TempDirectory temp;
    const std::filesystem::path path = temp.path() / "temp_checked_writer.lsrec";
    CaptureWriter writer;
    EXPECT_FALSE(writer.open(path, AGGREGATE_RATE_HZ, 0).has_value());
    EXPECT_FALSE(writer.open(path, std::numeric_limits<double>::infinity(), 1).has_value());
    EXPECT_FALSE(writer.open(path, AGGREGATE_RATE_HZ, 1, static_cast<SampleStorageFormat>(9)).has_value());
    ASSERT_TRUE(writer.open(path, AGGREGATE_RATE_HZ, CAPTURE_CHANNEL_MASK,
                            SampleStorageFormat::RawAdc12_Int16, CHANNEL_RATE_HZ).has_value());
    core::SampleBatch b{};
    b.sample_rate_hz = CHANNEL_RATE_HZ;
    b.raw_channels[0] = {0, MAX_VALID_ADC_CODE};
    EXPECT_FALSE(writer.write_batch(b).has_value());
    b.raw_channels[LAST_ACTIVE_CHANNEL_INDEX] = {17};
    EXPECT_FALSE(writer.write_batch(b).has_value());
    b.raw_channels[LAST_ACTIVE_CHANNEL_INDEX].push_back(OUT_OF_RANGE_ADC_CODE);
    EXPECT_FALSE(writer.write_batch(b).has_value());
    b.raw_channels[LAST_ACTIVE_CHANNEL_INDEX].back() = MIDPOINT_ADC_CODE;
    EXPECT_TRUE(writer.write_batch(b).has_value());
    EXPECT_TRUE(writer.close().has_value());
    EXPECT_EQ(std::filesystem::file_size(path), sizeof(CaptureFileHeader) + sizeof(BlockHeader) + 8);
    CaptureReader reader;
    ASSERT_TRUE(reader.open(path).has_value());
    auto decoded = reader.read_next_block();
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->raw_channels, b.raw_channels);
    EXPECT_EQ(reader.header().magic, CAPTURE_FILE_MAGIC_V3);
    EXPECT_EQ(reader.header().sample_rate_hz, 1000.0);
    EXPECT_EQ(decoded->sample_rate_hz, 500.0);
    EXPECT_TRUE(decoded->channels[0].empty());
    EXPECT_EQ(decoded->sample_count(0), 2U);
    EXPECT_TRUE(decoded->is_channel_active(0));
    EXPECT_EQ(decoded->sample_count(7), 2U);
    EXPECT_TRUE(decoded->is_channel_active(7));
    EXPECT_EQ(decoded->sample_count(1), 0U);
    EXPECT_FALSE(decoded->is_channel_active(1));
    EXPECT_FALSE(decoded->has_voltage_samples(0));
    EXPECT_FALSE(decoded->calculate_statistics(0).valid);
    EXPECT_EQ(decoded->max_voltage_sample_count(), 0U);
    EXPECT_EQ(decoded->sample_count(8), 0U);
    EXPECT_FALSE(decoded->is_channel_active(8));
    decoded->channels[7] = {0.0F, 0.0F};
    EXPECT_EQ(decoded->sample_count(7), 2U);
    EXPECT_EQ(decoded->max_voltage_sample_count(), 2U);
    EXPECT_TRUE(decoded->calculate_statistics(7).valid);
    EXPECT_EQ(decoded->calculate_statistics(7).vpp_volts, 0.0);
    EXPECT_TRUE(reader.verify_remaining().has_value());
    reader.close();
}

TEST(CaptureRecordingTest, StrictStreamingVerification) {
    test::TempDirectory temp;
    const std::filesystem::path path = temp.path() / "temp_strict_verify.lsrec";
    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, 1000, 1).has_value());
    core::SampleBatch b{};
    b.channels[0] = {1};
    ASSERT_TRUE(writer.write_batch(b).has_value());
    b.sequence_id = 1;
    ASSERT_TRUE(writer.write_batch(b).has_value());
    ASSERT_TRUE(writer.close().has_value());

    const auto second_offset = sizeof(CaptureFileHeader) + sizeof(BlockHeader) + sizeof(float);
    BlockHeader original{};
    {
        std::ifstream file(path, std::ios::binary);
        file.seekg(second_offset);
        ASSERT_TRUE(bool(file.read(reinterpret_cast<char*>(&original), sizeof(original))));
    }
    CaptureReader reader;
    auto check = [&](const BlockHeader& block, ReadError expected) {
        {
            std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
            file.seekp(second_offset);
            ASSERT_TRUE(bool(file.write(reinterpret_cast<const char*>(&block), sizeof(block))));
        }
        ASSERT_TRUE(reader.open(path).has_value());
        auto result = reader.verify_remaining();
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error(), expected);
        const auto valid = reader.valid_blocks_read();
        const auto damaged = reader.corrupted_blocks_count();
        result = reader.verify_remaining();
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error(), expected);
        EXPECT_EQ(reader.valid_blocks_read(), valid);
        EXPECT_EQ(reader.corrupted_blocks_count(), damaged);
        if (expected == ReadError::ChecksumMismatch) {
            ASSERT_TRUE(reader.open(path).has_value());
            ASSERT_TRUE(reader.read_next_block().has_value());
            auto corrupt = reader.read_next_block();
            ASSERT_FALSE(corrupt.has_value());
            EXPECT_EQ(corrupt.error(), expected);
            auto retry = reader.read_next_block();
            ASSERT_FALSE(retry.has_value());
            EXPECT_EQ(retry.error(), expected);
            auto remaining = reader.read_all_batches();
            ASSERT_FALSE(remaining.has_value());
            EXPECT_EQ(remaining.error(), expected);
            EXPECT_EQ(reader.valid_blocks_read(), 1U);
            EXPECT_EQ(reader.corrupted_blocks_count(), 1U);
            CaptureReader moved(std::move(reader));
            result = moved.verify_remaining();
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error(), expected);
            reader = std::move(moved);
            result = reader.verify_remaining();
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error(), expected);
        }
        reader.close();
    };
    const std::span payload{reinterpret_cast<const uint8_t*>(b.channels[0].data()), sizeof(float)};
    auto refresh_crc = [&](BlockHeader& block) {
        block.block_crc32 = Crc32::calculate(payload, block_crc_seed(CAPTURE_FORMAT_VERSION_3, block));
    };
    auto bad = original;
    bad.points_per_channel = UINT32_MAX;
    check(bad, ReadError::InvalidBlock);
    bad = original;
    bad.channel_mask = 0x80;
    check(bad, ReadError::InvalidBlock);
    bad = original;
    bad.seq_id = 0;
    refresh_crc(bad);
    check(bad, ReadError::SequenceGap);
    bad = original;
    bad.block_crc32 ^= 1;
    check(bad, ReadError::ChecksumMismatch);
    bad = original;
    bad.flags = Flag_BufferOverrun;
    refresh_crc(bad);
    check(bad, ReadError::AcquisitionError);
    bad = original;
    bad.sync_marker = 0;
    check(bad, ReadError::ExtraData);
    for (unsigned bytes = 1; bytes < sizeof(BlockHeader) + sizeof(float); ++bytes) {
        {
            std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
            file.seekp(second_offset);
            ASSERT_TRUE(bool(file.write(reinterpret_cast<const char*>(&original), sizeof(original))));
        }
        std::filesystem::resize_file(path, second_offset + bytes);
        ASSERT_TRUE(reader.open(path).has_value());
        auto result = reader.verify_remaining();
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error(), ReadError::PayloadTruncated);
        EXPECT_EQ(reader.valid_blocks_read(), 1U);
        reader.close();
    }
}

TEST(CaptureRecordingTest, ReplayExaggeratedPayload) {
    test::TempDirectory temp;
    const std::filesystem::path path = temp.path() / "temp_replay_length.lsrec";
    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, 1000, 1).has_value());
    core::SampleBatch batch{};
    batch.channels[0] = {1.0F};
    ASSERT_TRUE(writer.write_batch(batch).has_value());
    const auto second = sizeof(CaptureFileHeader) + sizeof(BlockHeader) + sizeof(float);
    batch.sequence_id = 1;
    ASSERT_TRUE(writer.write_batch(batch).has_value());
    batch.sequence_id = 2;
    constexpr int RECOVERED_BLOCK_SAMPLES = 20'000;
    batch.channels[0].assign(RECOVERED_BLOCK_SAMPLES, 2.5F);
    ASSERT_TRUE(writer.write_batch(batch).has_value());
    ASSERT_TRUE(writer.close().has_value());
    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(second + offsetof(BlockHeader, points_per_channel));
        const uint32_t lengths[] = {MAX_BLOCK_PAYLOAD_BYTES / sizeof(float), MAX_BLOCK_PAYLOAD_BYTES};
        ASSERT_TRUE(bool(file.write(reinterpret_cast<const char*>(lengths), sizeof(lengths))));
    }
    CaptureReader reader;
    ASSERT_TRUE(reader.open(path).has_value());
    ASSERT_TRUE(reader.read_next_block().has_value());
    std::vector<CaptureGap> gaps;
    auto collect = [&](const CaptureGap& gap) { gaps.push_back(gap); };
    auto resumed = reader.read_next_recovering(collect);
    ASSERT_TRUE(resumed.has_value());
    EXPECT_EQ(resumed->sequence_id, 2U);
    EXPECT_EQ(resumed->channels[0], batch.channels[0]);
    ASSERT_EQ(gaps.size(), 1U);
    EXPECT_EQ(gaps.front().reason, ReadError::PayloadTruncated);
    EXPECT_EQ(gaps.front().begin_offset, second);
    EXPECT_EQ(gaps.front().expected_sequence, 1U);
    EXPECT_EQ(reader.read_next_recovering(collect).error(), ReadError::EndOfFile);
    reader.close();
}

TEST(CaptureRecordingTest, LegacyRawLabelAndInvalidFileHeaders) {
    test::TempDirectory temp;
    const std::filesystem::path path = temp.path() / "temp_legacy_writer.lsrec";
    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, 1000, 1).has_value());
    core::SampleBatch batch{};
    batch.channels[0] = {0.25F, -1.75F};
    ASSERT_TRUE(writer.write_batch(batch).has_value());
    ASSERT_TRUE(writer.close().has_value());

    CaptureFileHeader header{};
    {
        std::ifstream file(path, std::ios::binary);
        ASSERT_TRUE(bool(file.read(reinterpret_cast<char*>(&header), sizeof(header))));
    }
    auto install_header = [&](CaptureFileHeader h) {
        h.header_crc32 = Crc32::calculate({reinterpret_cast<const uint8_t*>(&h), offsetof(CaptureFileHeader, header_crc32)});
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(bool(file.write(reinterpret_cast<const char*>(&h), sizeof(h))));
    };
    CaptureReader reader;
    auto invalid = header;
    invalid.reserved_flags |= HAS_CHANNEL_RANGES;
    install_header(invalid);
    EXPECT_FALSE(reader.open(path).has_value());
    invalid.channel_ranges[0] = 2;
    invalid.channel_ranges[1] = 1;
    install_header(invalid);
    EXPECT_FALSE(reader.open(path).has_value());
    invalid.channel_ranges[1] = 0;
    install_header(invalid);
    ASSERT_TRUE(reader.open(path).has_value());
    EXPECT_EQ(reader.header().channel_ranges[0], 2);
    EXPECT_TRUE(reader.verify_remaining().has_value());
    reader.close();

    invalid = header;
    invalid.version = 99;
    install_header(invalid);
    EXPECT_FALSE(reader.open(path).has_value());
    invalid = header;
    invalid.channel_count = 2;
    install_header(invalid);
    EXPECT_FALSE(reader.open(path).has_value());

    header.magic = CAPTURE_FILE_MAGIC;
    header.version = CAPTURE_FORMAT_VERSION;
    header.sample_format = static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
    install_header(header);
    {
        const auto payload = std::span(reinterpret_cast<const uint8_t*>(batch.channels[0].data()),
                                       batch.channels[0].size() * sizeof(float));
        const auto legacy_crc = Crc32::calculate(payload);
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(sizeof(CaptureFileHeader) + offsetof(BlockHeader, block_crc32));
        ASSERT_TRUE(bool(file.write(reinterpret_cast<const char*>(&legacy_crc), sizeof(legacy_crc))));
    }
    ASSERT_TRUE(reader.open(path).has_value());
    auto decoded = reader.read_next_block();
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->channels[0], batch.channels[0]);
    EXPECT_TRUE(decoded->raw_channels[0].empty());
    EXPECT_TRUE(reader.verify_remaining().has_value());
    reader.close();
    {
        IndexedCaptureReader indexed;
        ASSERT_TRUE(indexed.open_file(path).has_value());
        const auto window = indexed.read_window(0, batch.channels[0].size());
        ASSERT_TRUE(window.has_value());
        EXPECT_EQ(window->channels[0], batch.channels[0]);

        const auto csv = temp.path() / "legacy_v1.csv";
        ExportOptions options;
        options.time_reference = TimeReference::SampleIndex;
        options.include_gap_column = false;
        const auto exported = StreamingExporter{}.export_to_file(indexed, csv, options);
        ASSERT_TRUE(exported.has_value());
        EXPECT_EQ(exported->samples_written_per_channel, 2U);
        std::ifstream input(csv);
        std::string row;
        while (std::getline(input, row) && row.starts_with('#')) {}
        EXPECT_EQ(row, "SampleIndex,CH1_V");
        EXPECT_TRUE(bool(std::getline(input, row)));
        EXPECT_EQ(row, "0,0.25000");
        EXPECT_TRUE(bool(std::getline(input, row)));
        EXPECT_EQ(row, "1,-1.75000");
        EXPECT_FALSE(std::getline(input, row));
    }
    const auto migrated = temp.path() / "migrated_v1.lsrec";
    const auto recovery = recover_capture(path, migrated);
    ASSERT_TRUE(recovery.has_value());
    EXPECT_TRUE(recovery->success);
    ASSERT_TRUE(reader.open(migrated).has_value());
    EXPECT_EQ(reader.header().version, CAPTURE_FORMAT_VERSION_3);
    const auto migrated_batch = reader.read_next_block();
    ASSERT_TRUE(migrated_batch.has_value());
    EXPECT_EQ(migrated_batch->channels[0], batch.channels[0]);
    EXPECT_TRUE(reader.verify_remaining().has_value());
    reader.close();
}

TEST(CaptureRecordingTest, PartialPhysicalScans) {
    constexpr int VALID_SCAN_LANES = 6;
    test::TempDirectory temp;
    for (const auto format : {SampleStorageFormat::Float32_Volts, SampleStorageFormat::RawAdc12_Int16}) {
        const std::filesystem::path path = temp.path() / "temp_partial_scan.lsrec";
        std::filesystem::remove(path);
        CaptureWriter writer;
        ASSERT_TRUE(writer.open(path, 800000, 0x3f, format).has_value());
        core::SampleBatch batch{};
        constexpr size_t points = 10923;
        for (size_t ch = 0; ch < VALID_SCAN_LANES; ++ch) {
            batch.channels[ch].assign(points, static_cast<float>(ch));
            batch.raw_channels[ch].assign(points, static_cast<uint16_t>(ch));
        }
        batch.trailing_adc_words = {12, 25, 50, 4095};
        batch.physical_scan_width = 4;
        EXPECT_FALSE(writer.write_batch(batch).has_value());
        batch.physical_scan_width = VALID_SCAN_LANES;
        ASSERT_TRUE(writer.write_batch(batch).has_value());
        EXPECT_TRUE(writer.close().has_value());
        EXPECT_EQ(writer.telemetry().trailing_adc_words(), 4U);
        EXPECT_EQ(writer.telemetry().total_samples(), 6 * points);
        CaptureReader reader;
        ASSERT_TRUE(reader.open(path).has_value());
        EXPECT_TRUE(reader.verify_remaining().has_value());
        ASSERT_TRUE(reader.open(path).has_value());
        auto decoded = reader.read_next_block();
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded->physical_scan_width, 6U);
        EXPECT_EQ(decoded->trailing_adc_words, batch.trailing_adc_words);
        EXPECT_TRUE(reader.verify_remaining().has_value());
        reader.close();
        {
            std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
            file.seekg(sizeof(CaptureFileHeader));
            BlockHeader header{};
            ASSERT_TRUE(bool(file.read(reinterpret_cast<char*>(&header), sizeof(header))));
            std::vector<uint8_t> payload(header.payload_bytes);
            ASSERT_TRUE(bool(file.read(reinterpret_cast<char*>(payload.data()), payload.size())));
            const size_t high = format == SampleStorageFormat::Float32_Volts ? payload.size() - 1 : 65537;
            payload[high] = 0x10;
            header.block_crc32 = Crc32::calculate(payload, block_crc_seed(CAPTURE_FORMAT_VERSION_3, header));
            file.seekp(sizeof(CaptureFileHeader));
            ASSERT_TRUE(bool(file.write(reinterpret_cast<const char*>(&header), sizeof(header))));
            ASSERT_TRUE(bool(file.write(reinterpret_cast<const char*>(payload.data()), payload.size())));
        }
        ASSERT_TRUE(reader.open(path).has_value());
        auto verified = reader.verify_remaining();
        ASSERT_FALSE(verified.has_value());
        EXPECT_EQ(verified.error(), ReadError::InvalidBlock);
        EXPECT_EQ(reader.valid_blocks_read(), 0U);
        reader.close();
        ASSERT_TRUE(reader.open(path).has_value());
        auto rejected = reader.read_next_block();
        ASSERT_FALSE(rejected.has_value());
        EXPECT_EQ(rejected.error(), ReadError::InvalidBlock);
        reader.close();
    }
}

TEST(CaptureRecordingTest, BoundedQueuePreservesAcceptedBlocks) {
    std::promise<void> entered;
    std::promise<void> release;
    auto resume = release.get_future();
    std::vector<uint64_t> written;
    RecordingQueue queue([&](const core::SampleBatch& batch) -> std::expected<void, core::DeviceError> {
        if (written.empty()) {
            entered.set_value();
            resume.wait();
        }
        written.push_back(batch.sequence_id);
        return {};
    });
    core::SampleBatch batch{};
    ASSERT_TRUE(queue.submit(batch));
    entered.get_future().wait();
    bool accepted = true;
    for (size_t i = 1; i < queue.capacity(); ++i) {
        batch.sequence_id = i;
        accepted &= queue.submit(batch);
    }
    const bool overflow_accepted = queue.submit(batch);
    release.set_value();
    queue.finish();
    EXPECT_TRUE(accepted);
    EXPECT_FALSE(overflow_accepted);
    EXPECT_EQ(queue.peak_size(), queue.capacity());
    EXPECT_EQ(queue.dropped(), 1U);
    EXPECT_EQ(queue.statistics().rejected, 1U);
    EXPECT_EQ(queue.statistics().abandoned, 0U);
    EXPECT_EQ(queue.error(), core::DeviceError::BufferOverflow);
    ASSERT_EQ(written.size(), queue.capacity());
    for (size_t i = 0; i < written.size(); ++i) {
        EXPECT_EQ(written[i], i);
    }
}

TEST(CaptureRecordingTest, QueuePropagatesDiskFailure) {
    std::promise<void> entered, release;
    auto resume = release.get_future();
    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        entered.set_value();
        resume.wait();
        return std::unexpected(core::DeviceError::IoError);
    });
    ASSERT_TRUE(queue.submit({}));
    entered.get_future().wait();
    const bool second = queue.submit({});
    const bool third = queue.submit({});
    release.set_value();
    queue.finish();
    EXPECT_TRUE(second);
    EXPECT_TRUE(third);
    EXPECT_FALSE(queue.submit({}));
    EXPECT_EQ(queue.error(), core::DeviceError::IoError);
    EXPECT_EQ(queue.statistics().rejected, 1U);
    EXPECT_EQ(queue.statistics().abandoned, 3U);
    EXPECT_EQ(queue.dropped(), 4U);
    EXPECT_EQ(queue.in_flight_bytes(), 0U);
}

TEST(CaptureRecordingTest, IdleQueueFlush) {
    constexpr auto delay = std::chrono::milliseconds(20);
    std::promise<void> flushed;
    std::promise<void> release;
    auto gate = release.get_future();
    unsigned flushes = 0;
    unsigned writes = 0;
    RecordingQueue queue(
        [&](const core::SampleBatch &)
            -> std::expected<void, core::DeviceError> {
            if (++writes == 1) {
                gate.wait();
            }
            std::this_thread::sleep_for(delay);
            return {};
        },
        [&]() -> std::expected<void, core::DeviceError> {
            std::this_thread::sleep_for(delay);
            if (++flushes == 1) {
                flushed.set_value();
            }
            return {};
        });
    const bool first = queue.submit({});
    const bool second = queue.submit({});
    std::this_thread::sleep_for(delay);
    release.set_value();
    EXPECT_TRUE(first);
    EXPECT_TRUE(second);
    EXPECT_EQ(flushed.get_future().wait_for(std::chrono::seconds(3)), std::future_status::ready);
    queue.finish();
    EXPECT_EQ(flushes, 1U);
    const auto timings = queue.statistics();
    const auto expected_ns = static_cast<uint64_t>(std::chrono::nanoseconds(delay).count());
    EXPECT_GE(timings.max_write_ns, expected_ns);
    EXPECT_GE(timings.max_flush_ns, expected_ns);
    EXPECT_GE(timings.max_queue_wait_ns, expected_ns);

    RecordingQueue failing([](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        return {};
    }, []() -> std::expected<void, core::DeviceError> {
        return std::unexpected(core::DeviceError::IoError);
    });
    EXPECT_TRUE(failing.submit({}));
    failing.finish();
    EXPECT_EQ(failing.error(), core::DeviceError::IoError);
    EXPECT_EQ(failing.dropped(), 0U);
}

TEST(CaptureRecordingTest, QueuedHostTimestamp) {
    test::TempDirectory temp;
    const std::filesystem::path path = temp.path() / "test_queued_host_time.lsrec";
    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, 1000, 1).has_value());
    std::promise<void> release;
    auto gate = release.get_future().share();
    core::SampleBatch saved_prefix;
    RecordingQueue queue([&](const core::SampleBatch& batch) {
        gate.wait();
        if (batch.sequence_id == 1) {
            saved_prefix = batch;
        }
        return writer.write_batch(batch);
    });
    const auto now_ns = []() -> uint64_t {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    };
    core::SampleBatch batch{};
    batch.channels[0] = {1, 2};
    const auto before = now_ns();
    const bool submitted = queue.submit(batch);
    const auto after = now_ns();
    batch.sequence_id = 1;
    batch.session_id = "queued-prefix";
    batch.configuration_segment_id = 3;
    batch.host_timestamp_ns = 1234567890123456789ULL;
    batch.host_arrival_ns = 7654321;
    batch.utc_anchor_ns = 987654321;
    batch.trigger_sample_index = 1;
    batch.channel_skew_ns[0] = 125.0;
    batch.has_discontinuity = true;
    batch.gap_duration_ns = 4000;
    const bool submitted_prefix = queue.submit(batch, 1);
    constexpr auto QUEUED_WRITE_DELAY = std::chrono::milliseconds(30);
    std::this_thread::sleep_for(QUEUED_WRITE_DELAY);
    release.set_value();
    queue.finish();
    EXPECT_TRUE(submitted);
    EXPECT_TRUE(submitted_prefix);
    EXPECT_TRUE(writer.close().has_value());
    EXPECT_EQ(saved_prefix.session_id, batch.session_id);
    EXPECT_EQ(saved_prefix.configuration_segment_id, 3U);
    EXPECT_EQ(saved_prefix.host_arrival_ns, batch.host_arrival_ns);
    EXPECT_EQ(saved_prefix.utc_anchor_ns, batch.utc_anchor_ns);
    EXPECT_FALSE(saved_prefix.trigger_sample_index.has_value());
    EXPECT_EQ(saved_prefix.channel_skew_ns, batch.channel_skew_ns);
    EXPECT_TRUE(saved_prefix.has_discontinuity);
    EXPECT_EQ(saved_prefix.gap_duration_ns, batch.gap_duration_ns);
    CaptureReader reader;
    ASSERT_TRUE(reader.open(path).has_value());
    const auto first = reader.read_next_block();
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(first->host_timestamp_ns.has_value());
    EXPECT_GE(*first->host_timestamp_ns, before);
    EXPECT_LE(*first->host_timestamp_ns, after);
    const auto second = reader.read_next_block();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->host_timestamp_ns, batch.host_timestamp_ns);
    EXPECT_EQ(second->sample_count(0), 1U);
    EXPECT_TRUE(second->has_discontinuity);
    reader.close();
}

TEST(CaptureRecordingTest, TerminalUsbGap) {
    test::TempDirectory temp;
    const std::filesystem::path path = temp.path() / "test_terminal_gap.lsrec";
    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, 1000, 1).has_value());
    core::SampleBatch batch{};
    batch.sequence_id = 41;
    batch.channels[0] = {1.5F};
    ASSERT_TRUE(writer.write_batch(batch).has_value());
    ASSERT_TRUE(writer.close(true).has_value());
    CaptureReader reader;
    ASSERT_TRUE(reader.open(path).has_value());
    EXPECT_EQ(reader.verify_remaining().error(), ReadError::SequenceGap);
    EXPECT_EQ(reader.valid_blocks_read(), 1U);
    EXPECT_EQ(reader.gaps_detected(), 1U);
    ASSERT_TRUE(reader.open(path).has_value());
    std::vector<CaptureGap> gaps;
    auto collect = [&](const CaptureGap& gap) { gaps.push_back(gap); };
    auto blk = reader.read_next_recovering(collect);
    ASSERT_TRUE(blk.has_value());
    EXPECT_EQ(blk->sequence_id, 41U);
    EXPECT_EQ(reader.read_next_recovering(collect).error(), ReadError::EndOfFile);
    EXPECT_EQ(reader.read_next_recovering(collect).error(), ReadError::EndOfFile);
    ASSERT_EQ(gaps.size(), 1U);
    EXPECT_EQ(gaps[0].expected_sequence, 42U);
    EXPECT_FALSE(gaps[0].resumed_sequence.has_value());
    reader.close();
    std::ofstream(path, std::ios::binary | std::ios::app).put('x');
    ASSERT_TRUE(reader.open(path).has_value());
    EXPECT_EQ(reader.verify_remaining().error(), ReadError::ExtraData);
    reader.close();
}

TEST(CaptureRecordingTest, RawPreview) {
    service::Preview preview;
    constexpr int PREVIEW_CHANNEL_INDEX = 7;
    constexpr float DISPLAY_OFFSET_V = 0.5F;
    constexpr int PROBE_ATTENUATION = 10;
    constexpr int LOWER_ADC_CODE = 1968;
    constexpr int UPPER_ADC_CODE = 2128;
    core::ChannelConfig config{};
    config.range = core::VoltageRange::Range_2V5;
    config.offset_volts = DISPLAY_OFFSET_V;
    config.probe_attenuation = PROBE_ATTENUATION;
    core::SampleBatch batch{};
    batch.transforms[PREVIEW_CHANNEL_INDEX] = core::ChannelTransform::from_config(config);
    batch.raw_channels[PREVIEW_CHANNEL_INDEX].assign(service::Preview::measurement_points + 1, UPPER_ADC_CODE);
    batch.raw_channels[PREVIEW_CHANNEL_INDEX].front() = LOWER_ADC_CODE;
    preview.publish(batch);
    auto snapshot = preview.read(service::Preview::measurement_points + 1, {}).second;
    ASSERT_TRUE(snapshot.has_value());
    EXPECT_TRUE(snapshot->channels[0].empty());
    EXPECT_EQ(snapshot->channels[7].size(), service::Preview::measurement_points);
    EXPECT_NEAR(snapshot->channels[7].front(), -0.5F, 1e-6F);
    EXPECT_NEAR(snapshot->channels[7].back(), 1.5F, 1e-6F);
}

TEST(CaptureRecordingTest, PreviewUsbRecovery) {
    constexpr int LAST_PRE_RECOVERY_SEQUENCE = 5;
    constexpr int MISSING_SEQUENCE = 6;
    constexpr int RESUMED_SEQUENCE = 7;
    constexpr int RESUMED_CONFIGURATION_SEGMENT = 12;
    constexpr auto RESUMED_HOST_TIMESTAMP_NS = 9'007'199'254'740'993ULL;
    constexpr int RESUMED_HOST_ARRIVAL_NS = 2000;
    constexpr int RESUMED_GAP_DURATION_NS = 150;
    service::Preview preview;
    core::SampleBatch batch{};
    batch.sequence_id = LAST_PRE_RECOVERY_SEQUENCE;
    batch.channels[0] = {1, 2};
    preview.publish(batch);
    const auto [previous_revision, previous] = preview.read(2, {});
    ASSERT_TRUE(previous.has_value());
    EXPECT_EQ(previous->sequence_id, 5U);

    preview.begin_usb_recovery(MISSING_SEQUENCE, service::Preview::UsbGapCause{core::DeviceError::Timeout, 0xC7, true});
    preview.begin_usb_recovery(MISSING_SEQUENCE);
    const auto [gap_revision, gap] = preview.read(2, previous_revision);
    ASSERT_TRUE(gap.has_value());
    EXPECT_EQ(gap->max_voltage_sample_count(), 0U);
    const auto pending = preview.gap_status();
    EXPECT_EQ(pending.pending, 6U);
    ASSERT_TRUE(pending.pending_usb_cause.has_value());
    EXPECT_EQ(pending.pending_usb_cause->opcode, 0xC7);
    EXPECT_TRUE(pending.pending_usb_cause->inbound);

    batch.sequence_id = RESUMED_SEQUENCE;
    batch.session_id = "resumed";
    batch.configuration_segment_id = RESUMED_CONFIGURATION_SEGMENT;
    batch.host_timestamp_ns = RESUMED_HOST_TIMESTAMP_NS;
    batch.host_arrival_ns = RESUMED_HOST_ARRIVAL_NS;
    batch.has_discontinuity = true;
    batch.gap_duration_ns = RESUMED_GAP_DURATION_NS;
    preview.mark_gap(MISSING_SEQUENCE, RESUMED_SEQUENCE);
    preview.publish(batch);
    const auto resumed = preview.read(2, gap_revision).second;
    ASSERT_TRUE(resumed.has_value());
    EXPECT_EQ(resumed->sequence_id, 7U);
    EXPECT_EQ(resumed->channels[0], batch.channels[0]);
    EXPECT_EQ(resumed->session_id, batch.session_id);
    EXPECT_EQ(resumed->configuration_segment_id, 12U);
    EXPECT_EQ(resumed->host_timestamp_ns, batch.host_timestamp_ns);
    EXPECT_EQ(resumed->host_arrival_ns, 2000U);
    EXPECT_TRUE(resumed->has_discontinuity);
    EXPECT_EQ(resumed->gap_duration_ns, 150U);
    const auto status = preview.gap_status();
    EXPECT_FALSE(status.pending.has_value());
    ASSERT_TRUE(status.last.has_value());
    EXPECT_EQ(status.last->first, 6U);
    EXPECT_EQ(status.last->second, 7U);
    EXPECT_TRUE(status.last_host_recovery_ns.has_value());
    EXPECT_FALSE(status.pending_usb_cause.has_value());
    ASSERT_TRUE(status.last_usb_cause.has_value());
    EXPECT_EQ(status.last_usb_cause->error, core::DeviceError::Timeout);
    preview.mark_gap(8, 9);
    const auto unrelated = preview.gap_status();
    EXPECT_FALSE(unrelated.last_host_recovery_ns.has_value());
    EXPECT_FALSE(unrelated.last_usb_cause.has_value());
}

TEST(CaptureRecordingTest, MultipointRawHeaderPreservesCurveAndChecksCrc) {
    test::TempDirectory temp;
    const auto path = temp.path() / "multipoint.lsrec";
    CaptureTransformExtension extension;
    extension.curves[0].size = 3;
    extension.curves[0].points[0] = {-400.0F, -0.3F};
    extension.curves[0].points[2] = {200.0F, 0.5F};

    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, 200'000, 1, SampleStorageFormat::RawAdc12_Int16,
                            0, std::nullopt, CaptureCreation::Exclusive, std::nullopt, false, extension));
    core::SampleBatch batch;
    batch.raw_channels[0] = {1848, 2048, 2148};
    ASSERT_TRUE(writer.write_batch(batch));
    ASSERT_TRUE(writer.close());

    CaptureReader reader;
    ASSERT_TRUE(reader.open(path));
    EXPECT_EQ(reader.header().version, CAPTURE_FORMAT_VERSION_6);
    EXPECT_FLOAT_EQ(reader.raw_transform(0).raw_to_physical(2148), 0.25F);
    EXPECT_FLOAT_EQ(reader.raw_transform(0).raw_to_physical(1848), -0.15F);
    const auto read = reader.read_next_block();
    ASSERT_TRUE(read);
    EXPECT_EQ(read->raw_channels[0], batch.raw_channels[0]);
    EXPECT_FLOAT_EQ(read->transforms[0].raw_to_physical(read->raw_channels[0][2]), 0.25F);
    EXPECT_TRUE(reader.verify_remaining());
    reader.close();

    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(sizeof(CaptureFileHeader) + CAPTURE_AFFINE_TRANSFORM_BYTES);
        file.put(1);
        ASSERT_TRUE(file);
    }
    const auto corrupted = reader.open(path);
    ASSERT_FALSE(corrupted);
    EXPECT_EQ(corrupted.error(), ReadError::CorruptedHeader);
}
