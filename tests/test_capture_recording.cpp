#include "temp_directory.hpp"
#include <iostream>
#include <vector>
#include <cmath>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <thread>
#include <future>
#include "hantek/recording/recording_queue.hpp"
#include "hantek/service/acquisition.hpp"
#include <chrono>

#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/backends/simulated_device.hpp"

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

#define TEST_ASSERT_NEAR(a, b, eps) \
    do { \
        if (std::abs((a) - (b)) > (eps)) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| <= " + #eps + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

void test_crc32_calculation() {
    std::string test_data = "123456789";
    auto span = std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(test_data.data()), test_data.size());
    // CRC-32 padrão de "123456789" é 0xCBF43926
    uint32_t crc = Crc32::calculate(span);
    TEST_ASSERT(crc == 0xCBF43926);
}

void test_basic_write_read_roundtrip() {
    std::filesystem::path test_path = test::temp_directory() / "temp_roundtrip_test.lsrec";
    std::filesystem::remove(test_path);

    // 1. Grava 5 blocos sintéticos
    CaptureWriter writer;
    auto wr_res = writer.open(test_path, 200'000.0, 0x03, SampleStorageFormat::Float32_Volts);
    TEST_ASSERT(wr_res.has_value());
    TEST_ASSERT(writer.is_open());
    {
        CaptureReader observer;
        TEST_ASSERT(observer.open(test_path));
        TEST_ASSERT(observer.verify_remaining());
        TEST_ASSERT(observer.valid_blocks_read() == 0);
    }

    constexpr std::array block_sizes{200u, 7u, 180u, 1u, 300u};
    const size_t num_blocks = block_sizes.size();

    for (size_t b = 0; b < num_blocks; ++b) {
        const auto pts_per_block = block_sizes[b];
        core::SampleBatch batch{};
        batch.sequence_id = b;
        batch.timestamp_seconds = static_cast<double>(b) * 0.001;
        batch.sample_rate_hz = 200'000.0;

        batch.channels[0].resize(pts_per_block);
        batch.channels[1].resize(pts_per_block);

        for (size_t i = 0; i < pts_per_block; ++i) {
            batch.channels[0][i] = static_cast<float>(b * 1000 + i);
            batch.channels[1][i] = static_cast<float>(-(static_cast<int>(b * 1000 + i)));
        }

        auto w_res = writer.write_batch(batch);
        TEST_ASSERT(w_res.has_value());
        if (b == 0) {
            TEST_ASSERT(writer.flushed_blocks() == 0);
            TEST_ASSERT(writer.flush());
            CaptureWriter moved(std::move(writer));
            TEST_ASSERT(moved.is_open() && !writer.is_open());
            writer = std::move(moved);
            TEST_ASSERT(writer.flushed_blocks() == 1);
        }
    }

    TEST_ASSERT(writer.close());
    TEST_ASSERT(!writer.is_open());
    TEST_ASSERT(writer.flushed_blocks() == num_blocks);

    // 2. Lê de volta e valida
    CaptureReader reader;
    auto rd_res = reader.open(test_path);
    TEST_ASSERT(rd_res.has_value());
    TEST_ASSERT(reader.is_open());
    TEST_ASSERT(reader.header().channel_count == 2);
    TEST_ASSERT(reader.header().sample_rate_hz == 200'000.0);

    auto all_batches = reader.read_all_batches();
    TEST_ASSERT(all_batches.has_value());
    TEST_ASSERT(all_batches->size() == num_blocks);
    TEST_ASSERT(reader.valid_blocks_read() == num_blocks);
    TEST_ASSERT(reader.corrupted_blocks_count() == 0);
    TEST_ASSERT(reader.gaps_detected() == 0);
    TEST_ASSERT(!reader.is_truncated());

    // Valida igualdade numérica exata
    for (size_t b = 0; b < num_blocks; ++b) {
        const auto pts_per_block = block_sizes[b];
        const auto& batch = (*all_batches)[b];
        TEST_ASSERT(batch.sequence_id == b);
        TEST_ASSERT(batch.channels[0].size() == pts_per_block);
        TEST_ASSERT(batch.channels[1].size() == pts_per_block);
        for (size_t i = 0; i < pts_per_block; ++i) {
            TEST_ASSERT(batch.channels[0][i] == static_cast<float>(b * 1000 + i));
            TEST_ASSERT(batch.channels[1][i] == static_cast<float>(-(static_cast<int>(b * 1000 + i))));
        }
    }

    reader.close();
    std::filesystem::remove(test_path);
}

void test_sequence_gap_detection() {
    std::filesystem::path test_path = test::temp_directory() / "temp_gap_test.lsrec";
    std::filesystem::remove(test_path);

    CaptureWriter writer;
    (void)writer.open(test_path, 100'000.0, 0x01);

    core::SampleBatch b0{};
    b0.sequence_id = 0;
    b0.channels[0] = {1.0f, 2.0f};
    (void)writer.write_batch(b0);

    core::SampleBatch b1{};
    b1.sequence_id = 1;
    b1.channels[0] = {3.0f, 4.0f};
    b1.gap_duration_ns = 1'000;
    TEST_ASSERT(writer.write_batch(b1).has_value());

    // Salta a sequência para 10 (GAP intencional)
    core::SampleBatch b10{};
    b10.sequence_id = 10;
    b10.channels[0] = {5.0f, 6.0f};
    (void)writer.write_batch(b10);

    TEST_ASSERT(writer.close());

    CaptureReader reader;
    (void)reader.open(test_path);
    auto batches = reader.read_all_batches();
    TEST_ASSERT(batches.has_value());
    TEST_ASSERT(batches->size() == 3);
    TEST_ASSERT(!(*batches)[0].has_discontinuity);
    TEST_ASSERT((*batches)[1].has_discontinuity);
    TEST_ASSERT((*batches)[2].has_discontinuity);
    TEST_ASSERT(reader.gaps_detected() == 2);

    reader.close();
    std::filesystem::remove(test_path);
}

void test_corrupted_crc_detection() {
    std::filesystem::path test_path = test::temp_directory() / "temp_crc_corrupt_test.lsrec";
    std::filesystem::remove(test_path);

    CaptureWriter writer;
    (void)writer.open(test_path, 100'000.0, 0x01);

    core::SampleBatch b{};
    b.sequence_id = 0;
    b.channels[0] = {1.0f, 2.0f, 3.0f, 4.0f};
    (void)writer.write_batch(b);
    TEST_ASSERT(writer.close());

    // Corrompe um byte do payload diretamente no disco
    {
        std::fstream file(test_path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(sizeof(CaptureFileHeader) + sizeof(BlockHeader) + 2);
        file.put(static_cast<char>(0xFF));
    }

    CaptureReader reader;
    (void)reader.open(test_path);
    auto next = reader.read_next_block();
    TEST_ASSERT(!next.has_value());
    TEST_ASSERT(next.error() == ReadError::ChecksumMismatch);
    TEST_ASSERT(reader.corrupted_blocks_count() == 1);

    reader.close();
    std::filesystem::remove(test_path);
}

void test_truncated_recovery_simulating_crash() {
    std::filesystem::path test_path = test::temp_directory() / "temp_trunc_test.lsrec";
    std::filesystem::remove(test_path);

    // Grava 4 blocos
    CaptureWriter writer;
    (void)writer.open(test_path, 100'000.0, 0x01);

    for (int i = 0; i < 4; ++i) {
        core::SampleBatch b{};
        b.sequence_id = i;
        b.channels[0] = {10.0f, 20.0f, 30.0f};
        (void)writer.write_batch(b);
    }
    TEST_ASSERT(writer.close());

    auto full_size = std::filesystem::file_size(test_path);
    // Trunca o arquivo no meio do último bloco (apagando os últimos 10 bytes)
    std::filesystem::resize_file(test_path, full_size - 10);

    CaptureReader reader;
    (void)reader.open(test_path);
    auto batches = reader.read_all_batches();
    TEST_ASSERT(batches.has_value());
    // Deve ter recuperado com sucesso os primeiros 3 blocos intactos
    TEST_ASSERT(batches->size() == 3);
    TEST_ASSERT(reader.is_truncated());

    reader.close();
    std::filesystem::remove(test_path);
}

void test_simulated_streaming_to_writer() {
    std::filesystem::path test_path = test::temp_directory() / "temp_stream_sim.lsrec";
    std::filesystem::remove(test_path);

    CaptureWriter writer;
    auto wr_res = writer.open(test_path, 200'000.0, 0x03);
    TEST_ASSERT(wr_res.has_value());

    backends::SimulatedDevice sim;
    TEST_ASSERT(sim.open().has_value());

    std::atomic<int> batches_received{0};
    sim.set_data_callback([&writer, &batches_received](const core::SampleBatch& batch) {
        (void)writer.write_batch(batch);
        batches_received.fetch_add(1);
    });

    (void)sim.start_acquisition(core::AcquisitionMode::Triggered);

    // Deixa rodar por ~250 ms
    std::this_thread::sleep_for(std::chrono::milliseconds(250));

    (void)sim.stop_acquisition();
    sim.close();
    TEST_ASSERT(writer.close());

    TEST_ASSERT(batches_received.load() >= 2);
    TEST_ASSERT(std::filesystem::exists(test_path));

    CaptureReader reader;
    auto rd_res = reader.open(test_path);
    TEST_ASSERT(rd_res.has_value());

    auto batches = reader.read_all_batches();
    TEST_ASSERT(batches.has_value());
    TEST_ASSERT(batches->size() >= 2);
    TEST_ASSERT(reader.corrupted_blocks_count() == 0);

    reader.close();
    std::filesystem::remove(test_path);
}

void test_checked_writer_and_raw_roundtrip() {
    const std::filesystem::path path = test::temp_directory() / "temp_checked_writer.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(!writer.open(path, 1000, 0));
    TEST_ASSERT(!writer.open(path, std::numeric_limits<double>::infinity(), 1));
    TEST_ASSERT(!writer.open(path, 1000, 1, static_cast<SampleStorageFormat>(9)));
    TEST_ASSERT(writer.open(path, 1000, 0x81, SampleStorageFormat::RawAdc12_Int16, 500));
    core::SampleBatch b{};
    b.sample_rate_hz = 500;
    b.raw_channels[0] = {0, 4095};
    TEST_ASSERT(!writer.write_batch(b));
    b.raw_channels[7] = {17};
    TEST_ASSERT(!writer.write_batch(b));
    b.raw_channels[7].push_back(4096);
    TEST_ASSERT(!writer.write_batch(b));
    b.raw_channels[7].back() = 2048;
    TEST_ASSERT(writer.write_batch(b));
    TEST_ASSERT(writer.close());
    TEST_ASSERT(std::filesystem::file_size(path) == sizeof(CaptureFileHeader) + sizeof(BlockHeader) + 8);
    CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    auto decoded = reader.read_next_block();
    TEST_ASSERT(decoded && decoded->raw_channels == b.raw_channels);
    TEST_ASSERT(reader.header().magic == CAPTURE_FILE_MAGIC_V3);
    TEST_ASSERT(reader.header().sample_rate_hz == 1000);
    TEST_ASSERT(decoded->sample_rate_hz == 500);
    TEST_ASSERT(decoded->channels[0].empty());
    TEST_ASSERT(decoded->sample_count(0) == 2 && decoded->is_channel_active(0));
    TEST_ASSERT(decoded->sample_count(7) == 2 && decoded->is_channel_active(7));
    TEST_ASSERT(decoded->sample_count(1) == 0 && !decoded->is_channel_active(1));
    TEST_ASSERT(!decoded->has_voltage_samples(0) && !decoded->calculate_statistics(0).valid);
    TEST_ASSERT(decoded->max_voltage_sample_count() == 0);
    TEST_ASSERT(decoded->sample_count(8) == 0 && !decoded->is_channel_active(8));
    decoded->channels[7] = {0.0f, 0.0f};
    TEST_ASSERT(decoded->sample_count(7) == 2 && decoded->max_voltage_sample_count() == 2);
    TEST_ASSERT(decoded->calculate_statistics(7).valid && decoded->calculate_statistics(7).vpp_volts == 0);
    TEST_ASSERT(reader.verify_remaining());
    reader.close();
    std::filesystem::remove(path);
}

void test_strict_streaming_verification() {
    const std::filesystem::path path = test::temp_directory() / "temp_strict_verify.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 1000, 1));
    core::SampleBatch b{};
    b.channels[0] = {1};
    TEST_ASSERT(writer.write_batch(b));
    b.sequence_id = 1;
    TEST_ASSERT(writer.write_batch(b));
    TEST_ASSERT(writer.close());

    const auto second_offset = sizeof(CaptureFileHeader) + sizeof(BlockHeader) + sizeof(float);
    BlockHeader original{};
    {
        std::ifstream file(path, std::ios::binary);
        file.seekg(second_offset);
        TEST_ASSERT(file.read(reinterpret_cast<char*>(&original), sizeof(original)));
    }
    CaptureReader reader;
    auto check = [&](const BlockHeader& block, ReadError expected) {
        {
            std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
            file.seekp(second_offset);
            TEST_ASSERT(file.write(reinterpret_cast<const char*>(&block), sizeof(block)));
        }
        TEST_ASSERT(reader.open(path));
        auto result = reader.verify_remaining();
        TEST_ASSERT(!result && result.error() == expected);
        const auto valid = reader.valid_blocks_read();
        const auto damaged = reader.corrupted_blocks_count();
        result = reader.verify_remaining();
        TEST_ASSERT(!result && result.error() == expected);
        TEST_ASSERT(reader.valid_blocks_read() == valid && reader.corrupted_blocks_count() == damaged);
        if (expected == ReadError::ChecksumMismatch) {
            TEST_ASSERT(reader.open(path) && reader.read_next_block());
            auto corrupt = reader.read_next_block();
            TEST_ASSERT(!corrupt && corrupt.error() == expected);
            auto retry = reader.read_next_block();
            TEST_ASSERT(!retry && retry.error() == expected);
            auto remaining = reader.read_all_batches();
            TEST_ASSERT(!remaining && remaining.error() == expected);
            TEST_ASSERT(reader.valid_blocks_read() == 1 && reader.corrupted_blocks_count() == 1);
            CaptureReader moved(std::move(reader));
            result = moved.verify_remaining();
            TEST_ASSERT(!result && result.error() == expected);
            reader = std::move(moved);
            result = reader.verify_remaining();
            TEST_ASSERT(!result && result.error() == expected);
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
            TEST_ASSERT(file.write(reinterpret_cast<const char*>(&original), sizeof(original)));
        }
        std::filesystem::resize_file(path, second_offset + bytes);
        TEST_ASSERT(reader.open(path));
        auto result = reader.verify_remaining();
        TEST_ASSERT(!result && result.error() == ReadError::PayloadTruncated);
        TEST_ASSERT(reader.valid_blocks_read() == 1);
        reader.close();
    }
    std::filesystem::remove(path);
}

void test_replay_exaggerated_payload() {
    const std::filesystem::path path = test::temp_directory() / "temp_replay_length.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 1000, 1));
    core::SampleBatch batch{};
    batch.channels[0] = {1.0f};
    TEST_ASSERT(writer.write_batch(batch));
    const auto second = sizeof(CaptureFileHeader) + sizeof(BlockHeader) + sizeof(float);
    batch.sequence_id = 1;
    TEST_ASSERT(writer.write_batch(batch));
    batch.sequence_id = 2;
    batch.channels[0].assign(20000, 2.5f);
    TEST_ASSERT(writer.write_batch(batch) && writer.close());
    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(second + offsetof(BlockHeader, points_per_channel));
        const uint32_t lengths[] = {MAX_BLOCK_PAYLOAD_BYTES / sizeof(float), MAX_BLOCK_PAYLOAD_BYTES};
        TEST_ASSERT(file.write(reinterpret_cast<const char*>(lengths), sizeof(lengths)));
    }
    CaptureReader reader;
    TEST_ASSERT(reader.open(path) && reader.read_next_block());
    std::vector<CaptureGap> gaps;
    auto collect = [&](const CaptureGap& gap) { gaps.push_back(gap); };
    auto resumed = reader.read_next_recovering(collect);
    TEST_ASSERT(resumed && resumed->sequence_id == 2 && resumed->channels[0] == batch.channels[0]);
    TEST_ASSERT(gaps.size() == 1 && gaps.front().reason == ReadError::PayloadTruncated);
    TEST_ASSERT(gaps.front().begin_offset == second && gaps.front().expected_sequence == 1);
    TEST_ASSERT(reader.read_next_recovering(collect).error() == ReadError::EndOfFile);
    reader.close();
    std::filesystem::remove(path);
}

void test_legacy_raw_label_and_invalid_file_headers() {
    const std::filesystem::path path = test::temp_directory() / "temp_legacy_writer.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 1000, 1));
    core::SampleBatch batch{};
    batch.channels[0] = {0.25f, -1.75f};
    TEST_ASSERT(writer.write_batch(batch));
    TEST_ASSERT(writer.close());

    CaptureFileHeader header{};
    {
        std::ifstream file(path, std::ios::binary);
        TEST_ASSERT(file.read(reinterpret_cast<char*>(&header), sizeof(header)));
    }
    auto install_header = [&](CaptureFileHeader h) {
        h.header_crc32 = Crc32::calculate({reinterpret_cast<const uint8_t*>(&h), offsetof(CaptureFileHeader, header_crc32)});
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        TEST_ASSERT(file.write(reinterpret_cast<const char*>(&h), sizeof(h)));
    };
    CaptureReader reader;
    auto invalid = header;
    invalid.reserved_flags |= HAS_CHANNEL_RANGES;
    install_header(invalid);
    TEST_ASSERT(!reader.open(path));
    invalid.channel_ranges[0] = 2;
    invalid.channel_ranges[1] = 1;
    install_header(invalid);
    TEST_ASSERT(!reader.open(path));
    invalid.channel_ranges[1] = 0;
    install_header(invalid);
    TEST_ASSERT(reader.open(path) && reader.header().channel_ranges[0] == 2 && reader.verify_remaining());
    reader.close();
    invalid = header;
    invalid.version = 99;
    install_header(invalid);
    TEST_ASSERT(!reader.open(path));
    invalid = header;
    invalid.channel_count = 2;
    install_header(invalid);
    TEST_ASSERT(!reader.open(path));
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
        TEST_ASSERT(file.write(reinterpret_cast<const char*>(&legacy_crc), sizeof(legacy_crc)));
    }
    TEST_ASSERT(reader.open(path));
    auto decoded = reader.read_next_block();
    TEST_ASSERT(decoded && decoded->channels[0] == batch.channels[0]);
    TEST_ASSERT(decoded->raw_channels[0].empty());
    TEST_ASSERT(reader.verify_remaining());
    reader.close();
    {
        IndexedCaptureReader indexed;
        TEST_ASSERT(indexed.open_file(path));
        const auto window = indexed.read_window(0, batch.channels[0].size());
        TEST_ASSERT(window && window->channels[0] == batch.channels[0]);

        const auto csv = test::temp_directory() / "legacy_v1.csv";
        ExportOptions options;
        options.time_reference = TimeReference::SampleIndex;
        options.include_gap_column = false;
        const auto exported = StreamingExporter{}.export_to_file(indexed, csv, options);
        TEST_ASSERT(exported && exported->samples_written_per_channel == 2);
        std::ifstream input(csv);
        std::string row;
        while (std::getline(input, row) && row.starts_with('#')) {}
        TEST_ASSERT(row == "SampleIndex,CH1_V");
        TEST_ASSERT(std::getline(input, row) && row == "0,0.25000");
        TEST_ASSERT(std::getline(input, row) && row == "1,-1.75000");
        TEST_ASSERT(!std::getline(input, row));
    }
    const auto migrated = test::temp_directory() / "migrated_v1.lsrec";
    const auto recovery = recover_capture(path, migrated);
    TEST_ASSERT(recovery && recovery->success);
    TEST_ASSERT(reader.open(migrated) && reader.header().version == CAPTURE_FORMAT_VERSION_3);
    const auto migrated_batch = reader.read_next_block();
    TEST_ASSERT(migrated_batch && migrated_batch->channels[0] == batch.channels[0]);
    TEST_ASSERT(reader.verify_remaining());
    reader.close();
    std::filesystem::remove(path);
}

void test_partial_physical_scans() {
    for (const auto format : {SampleStorageFormat::Float32_Volts, SampleStorageFormat::RawAdc12_Int16}) {
        const std::filesystem::path path = test::temp_directory() / "temp_partial_scan.lsrec";
        CaptureWriter writer;
        TEST_ASSERT(writer.open(path, 800000, 0x3f, format));
        core::SampleBatch batch{};
        constexpr size_t points = 10923;
        for (size_t ch = 0; ch < 6; ++ch) {
            batch.channels[ch].assign(points, static_cast<float>(ch));
            batch.raw_channels[ch].assign(points, static_cast<uint16_t>(ch));
        }
        batch.trailing_adc_words = {12, 25, 50, 4095};
        batch.physical_scan_width = 4;
        TEST_ASSERT(!writer.write_batch(batch));
        batch.physical_scan_width = 6;
        TEST_ASSERT(writer.write_batch(batch));
        TEST_ASSERT(writer.close());
        TEST_ASSERT(writer.telemetry().trailing_adc_words() == 4);
        TEST_ASSERT(writer.telemetry().total_samples() == 6 * points);
        CaptureReader reader;
        TEST_ASSERT(reader.open(path) && reader.verify_remaining());
        TEST_ASSERT(reader.open(path));
        auto decoded = reader.read_next_block();
        TEST_ASSERT(decoded && decoded->physical_scan_width == 6);
        TEST_ASSERT(decoded->trailing_adc_words == batch.trailing_adc_words);
        TEST_ASSERT(reader.verify_remaining());
        reader.close();
        {
            std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
            file.seekg(sizeof(CaptureFileHeader));
            BlockHeader header{};
            TEST_ASSERT(file.read(reinterpret_cast<char*>(&header), sizeof(header)));
            std::vector<uint8_t> payload(header.payload_bytes);
            TEST_ASSERT(file.read(reinterpret_cast<char*>(payload.data()), payload.size()));
            // Exercise the ADC domain check independently of CRC, in each layout.
            const size_t high = format == SampleStorageFormat::Float32_Volts ? payload.size() - 1 : 65537;
            payload[high] = 0x10;
            header.block_crc32 = Crc32::calculate(payload, block_crc_seed(CAPTURE_FORMAT_VERSION_3, header));
            file.seekp(sizeof(CaptureFileHeader));
            TEST_ASSERT(file.write(reinterpret_cast<const char*>(&header), sizeof(header)));
            TEST_ASSERT(file.write(reinterpret_cast<const char*>(payload.data()), payload.size()));
        }
        TEST_ASSERT(reader.open(path));
        auto verified = reader.verify_remaining();
        TEST_ASSERT(!verified && verified.error() == ReadError::InvalidBlock);
        TEST_ASSERT(reader.valid_blocks_read() == 0);
        reader.close();
        TEST_ASSERT(reader.open(path));
        auto rejected = reader.read_next_block();
        TEST_ASSERT(!rejected && rejected.error() == ReadError::InvalidBlock);
        reader.close();
        std::filesystem::remove(path);
    }
}

void test_bounded_queue_preserves_accepted_blocks() {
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
    TEST_ASSERT(queue.submit(batch));
    entered.get_future().wait();
    bool accepted = true;
    for (size_t i = 1; i < queue.capacity(); ++i) {
        batch.sequence_id = i;
        accepted &= queue.submit(batch);
    }
    const bool overflow_accepted = queue.submit(batch);
    release.set_value();
    queue.finish();
    TEST_ASSERT(accepted && !overflow_accepted);
    TEST_ASSERT(queue.peak_size() == queue.capacity());
    TEST_ASSERT(queue.dropped() == 1);
    TEST_ASSERT(queue.statistics().rejected == 1 && queue.statistics().abandoned == 0);
    TEST_ASSERT(queue.error() == core::DeviceError::BufferOverflow);
    TEST_ASSERT(written.size() == queue.capacity());
    for (size_t i = 0; i < written.size(); ++i) TEST_ASSERT(written[i] == i);
}

void test_queue_propagates_disk_failure() {
    std::promise<void> entered, release;
    auto resume = release.get_future();
    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        entered.set_value();
        resume.wait();
        return std::unexpected(core::DeviceError::IoError);
    });
    TEST_ASSERT(queue.submit({}));
    entered.get_future().wait();
    const bool second = queue.submit({});
    const bool third = queue.submit({});
    release.set_value();
    queue.finish();
    TEST_ASSERT(second && third && !queue.submit({}));
    TEST_ASSERT(queue.error() == core::DeviceError::IoError);
    TEST_ASSERT(queue.statistics().rejected == 1 && queue.statistics().abandoned == 3);
    TEST_ASSERT(queue.dropped() == 4);
    TEST_ASSERT(queue.in_flight_bytes() == 0);
}

void test_idle_queue_flush() {
    constexpr auto delay = std::chrono::milliseconds(20);
    std::promise<void> flushed;
    std::promise<void> release;
    auto gate = release.get_future();
    unsigned flushes = 0;
    unsigned writes = 0;
    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        if (++writes == 1) gate.wait();
        std::this_thread::sleep_for(delay);
        return {};
    }, [&]() -> std::expected<void, core::DeviceError> {
        std::this_thread::sleep_for(delay);
        if (++flushes == 1) flushed.set_value();
        return {};
    });
    const bool first = queue.submit({});
    const bool second = queue.submit({});
    std::this_thread::sleep_for(delay);
    release.set_value();
    TEST_ASSERT(first && second);
    TEST_ASSERT(flushed.get_future().wait_for(std::chrono::seconds(3)) == std::future_status::ready);
    queue.finish();
    TEST_ASSERT(flushes == 1);
    const auto timings = queue.statistics();
    const auto expected_ns = static_cast<uint64_t>(std::chrono::nanoseconds(delay).count());
    TEST_ASSERT(timings.max_write_ns >= expected_ns);
    TEST_ASSERT(timings.max_flush_ns >= expected_ns);
    TEST_ASSERT(timings.max_queue_wait_ns >= expected_ns);

    RecordingQueue failing([](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        return {};
    }, []() -> std::expected<void, core::DeviceError> {
        return std::unexpected(core::DeviceError::IoError);
    });
    TEST_ASSERT(failing.submit({}));
    failing.finish();
    TEST_ASSERT(failing.error() == core::DeviceError::IoError);
    TEST_ASSERT(failing.dropped() == 0);
}

void test_queued_host_timestamp() {
    const std::filesystem::path path = test::temp_directory() / "test_queued_host_time.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 1000, 1));
    std::promise<void> release;
    auto gate = release.get_future().share();
    core::SampleBatch saved_prefix;
    RecordingQueue queue([&](const core::SampleBatch& batch) {
        gate.wait();
        if (batch.sequence_id == 1) saved_prefix = batch;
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
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    release.set_value();
    queue.finish();
    TEST_ASSERT(submitted && submitted_prefix && writer.close());
    TEST_ASSERT(saved_prefix.session_id == batch.session_id && saved_prefix.configuration_segment_id == 3);
    TEST_ASSERT(saved_prefix.host_arrival_ns == batch.host_arrival_ns && saved_prefix.utc_anchor_ns == batch.utc_anchor_ns);
    TEST_ASSERT(!saved_prefix.trigger_sample_index && saved_prefix.channel_skew_ns == batch.channel_skew_ns);
    TEST_ASSERT(saved_prefix.has_discontinuity && saved_prefix.gap_duration_ns == batch.gap_duration_ns);
    CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    const auto first = reader.read_next_block();
    TEST_ASSERT(first && first->host_timestamp_ns && *first->host_timestamp_ns >= before &&
                *first->host_timestamp_ns <= after);
    const auto second = reader.read_next_block();
    TEST_ASSERT(second && second->host_timestamp_ns == batch.host_timestamp_ns && second->sample_count(0) == 1 &&
                second->has_discontinuity);
    reader.close();
    std::filesystem::remove(path);
}

void test_terminal_usb_gap() {
    const std::filesystem::path path = test::temp_directory() / "test_terminal_gap.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 1000, 1));
    core::SampleBatch batch{};
    batch.sequence_id = 41;
    batch.channels[0] = {1.5f};
    TEST_ASSERT(writer.write_batch(batch) && writer.close(true));
    CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    TEST_ASSERT(reader.verify_remaining().error() == ReadError::SequenceGap);
    TEST_ASSERT(reader.valid_blocks_read() == 1 && reader.gaps_detected() == 1);
    TEST_ASSERT(reader.open(path));
    std::vector<CaptureGap> gaps;
    auto collect = [&](const CaptureGap& gap) { gaps.push_back(gap); };
    TEST_ASSERT(reader.read_next_recovering(collect)->sequence_id == 41);
    TEST_ASSERT(reader.read_next_recovering(collect).error() == ReadError::EndOfFile);
    TEST_ASSERT(reader.read_next_recovering(collect).error() == ReadError::EndOfFile);
    TEST_ASSERT(gaps.size() == 1 && gaps[0].expected_sequence == 42 && !gaps[0].resumed_sequence);
    reader.close();
    std::ofstream(path, std::ios::binary | std::ios::app).put('x');
    TEST_ASSERT(reader.open(path) && reader.verify_remaining().error() == ReadError::ExtraData);
    reader.close();
    std::filesystem::remove(path);
}

void test_raw_preview() {
    service::Preview preview;
    std::array<core::ChannelConfig, 8> config{};
    config[7].range = core::VoltageRange::Range_2V5;
    config[7].offset_volts = 0.5f;
    config[7].probe_attenuation = 10;
    core::SampleBatch batch{};
    batch.transforms[7] = core::ChannelTransform::from_config(config[7]);
    batch.raw_channels[7].assign(service::Preview::measurement_points + 1, 2128);
    batch.raw_channels[7].front() = 1968;
    preview.publish(batch);
    auto snapshot = preview.read(service::Preview::measurement_points + 1, {}).second;
    TEST_ASSERT(snapshot && snapshot->channels[0].empty());
    TEST_ASSERT(snapshot->channels[7].size() == service::Preview::measurement_points);
    TEST_ASSERT(std::abs(snapshot->channels[7].front() + 0.5f) < 1e-6f);
    TEST_ASSERT(std::abs(snapshot->channels[7].back() - 1.5f) < 1e-6f);
}

void test_preview_usb_recovery() {
    service::Preview preview;
    core::SampleBatch batch{};
    batch.sequence_id = 5;
    batch.channels[0] = {1, 2};
    preview.publish(batch);
    const auto [previous_revision, previous] = preview.read(2, {});
    TEST_ASSERT(previous && previous->sequence_id == 5);

    preview.begin_usb_recovery(6, service::Preview::UsbGapCause{core::DeviceError::Timeout, 0xC7, true});
    preview.begin_usb_recovery(6); // Termination can revisit the pending gap.
    const auto [gap_revision, gap] = preview.read(2, previous_revision);
    TEST_ASSERT(gap && !gap->max_voltage_sample_count());
    const auto pending = preview.gap_status();
    TEST_ASSERT(pending.pending == 6 && pending.pending_usb_cause &&
                pending.pending_usb_cause->opcode == 0xC7 && pending.pending_usb_cause->inbound);

    batch.sequence_id = 7;
    batch.session_id = "resumed";
    batch.configuration_segment_id = 12;
    batch.host_timestamp_ns = 9'007'199'254'740'993ULL;
    batch.host_arrival_ns = 2000;
    batch.has_discontinuity = true;
    batch.gap_duration_ns = 150;
    preview.mark_gap(6, 7);
    preview.publish(batch);
    const auto resumed = preview.read(2, gap_revision).second;
    TEST_ASSERT(resumed && resumed->sequence_id == 7 && resumed->channels[0] == batch.channels[0]);
    TEST_ASSERT(resumed->session_id == batch.session_id && resumed->configuration_segment_id == 12);
    TEST_ASSERT(resumed->host_timestamp_ns == batch.host_timestamp_ns && resumed->host_arrival_ns == 2000);
    TEST_ASSERT(resumed->has_discontinuity && resumed->gap_duration_ns == 150);
    const auto status = preview.gap_status();
    TEST_ASSERT(!status.pending && status.last && status.last->first == 6 && status.last->second == 7);
    TEST_ASSERT(status.last_host_recovery_ns.has_value());
    TEST_ASSERT(!status.pending_usb_cause && status.last_usb_cause &&
                status.last_usb_cause->error == core::DeviceError::Timeout);
    preview.mark_gap(8, 9);
    const auto unrelated = preview.gap_status();
    TEST_ASSERT(!unrelated.last_host_recovery_ns && !unrelated.last_usb_cause);
}

int main() {
    std::cout << "=== Hantek 1008C - Capture Recording & Headless Datalogger Tests ===\n";

    run_test("Partial USB scan survives raw and volt storage", test_partial_physical_scans);
    run_test("USB interruption at end of recording", test_terminal_usb_gap);
    run_test("Queued timestamps survive delayed disk writes and prefix recording", test_queued_host_timestamp);
    run_test("Replay resumes after an exaggerated payload length", test_replay_exaggerated_payload);
    run_test("Raw preview converts only the measurement window using channel settings", test_raw_preview);
    run_test("USB recovery invalidates the stale preview", test_preview_usb_recovery);
    run_test("Bounded queue drains accepted blocks on saturation", test_bounded_queue_preserves_accepted_blocks);
    run_test("Queue propagates disk failure", test_queue_propagates_disk_failure);
    run_test("Idle queue flushes pending data and reports flush failure", test_idle_queue_flush);
    run_test("Raw ADC and checked channel layouts", test_checked_writer_and_raw_roundtrip);
    run_test("Streaming validation and incomplete final blocks", test_strict_streaming_verification);
    run_test("V1 raw-labelled floats and invalid headers", test_legacy_raw_label_and_invalid_file_headers);
    run_test("Standard IEEE 802.3 CRC32 Calculation", test_crc32_calculation);
    run_test("Basic Write & Read Round-Trip (Multi-Block)", test_basic_write_read_roundtrip);
    run_test("Monotonic Sequence Gap Detection", test_sequence_gap_detection);
    run_test("Corrupted Payload CRC32 Detection", test_corrupted_crc_detection);
    run_test("Truncated File Resilient Recovery (Crash simulation)", test_truncated_recovery_simulating_crash);
    run_test("SimulatedDevice Live Streaming to CaptureWriter", test_simulated_streaming_to_writer);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All Capture Recording tests passed successfully!\n";
    return 0;
}
