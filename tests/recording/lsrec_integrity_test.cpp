#include <gtest/gtest.h>
#include <memory>
#include "support/temp_directory.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <string_view>
#include <algorithm>
#include <future>
#include <iostream>
#include <vector>
#include <filesystem>
#include <cstring>
#include <fstream>
#include <cassert>
#include <cmath>

#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"

namespace {
thread_local const std::filesystem::path* g_LsrecIntegrityTest_dir = nullptr;
const std::filesystem::path& LsrecIntegrityTest_temp_dir() {
    return g_LsrecIntegrityTest_dir ? *g_LsrecIntegrityTest_dir : test::temp_directory();
}
}

using namespace hantek;
using namespace hantek::recording;

namespace {

// Fixture offsets come from the on-disk layout, independently of the writer.
constexpr int FIXTURE_FILE_HEADER_BYTES = 64;
constexpr int FIXTURE_BLOCK_HEADER_BYTES = 36;
constexpr int FIXTURE_HEADER_CRC_PREFIX_BYTES = 60;
constexpr int FIXTURE_CHANNEL_COUNT = 4;
constexpr int FIXTURE_SAMPLES_PER_CHANNEL = 100;
constexpr int FIXTURE_CHANNEL_MASK = 0x0F;
constexpr double CAPTURE_AGGREGATE_RATE_HZ = 100'000.0;
constexpr double CAPTURE_CHANNEL_RATE_HZ = 25'000.0;
constexpr auto FIXTURE_FIRST_HOST_TIMESTAMP_NS = 1000000000ULL;
constexpr auto FIXTURE_HOST_BLOCK_SPACING_NS = 10000000ULL;
constexpr size_t FIXTURE_FLOAT_BLOCK_BYTES =
    FIXTURE_BLOCK_HEADER_BYTES + FIXTURE_CHANNEL_COUNT * FIXTURE_SAMPLES_PER_CHANNEL * sizeof(float);

static_assert(sizeof(CaptureFileHeader) == FIXTURE_FILE_HEADER_BYTES);
static_assert(sizeof(BlockHeader) == FIXTURE_BLOCK_HEADER_BYTES);
static_assert(offsetof(CaptureFileHeader, header_crc32) == FIXTURE_HEADER_CRC_PREFIX_BYTES);

void safe_remove(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

std::vector<uint8_t> read_entire_file(const std::filesystem::path& path) {
    std::ifstream is(path, std::ios::binary | std::ios::ate);
    EXPECT_TRUE(static_cast<bool>(is.good()));
    auto size = is.tellg();
    std::vector<uint8_t> buffer(size);
    is.seekg(0, std::ios::beg);
    is.read(reinterpret_cast<char*>(buffer.data()), size);
    return buffer;
}

void write_entire_file(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(static_cast<bool>(os.good()));
    os.write(reinterpret_cast<const char*>(data.data()), data.size());
}

core::SampleBatch make_test_batch(uint64_t seq, uint64_t timestamp_ns,
                               size_t points = FIXTURE_SAMPLES_PER_CHANNEL, double rate = 100'000.0) {
    core::SampleBatch batch{};
    batch.sequence_id = seq;
    batch.host_timestamp_ns = timestamp_ns;
    batch.sample_rate_hz = rate;
    for (size_t ch = 0; ch < FIXTURE_CHANNEL_COUNT; ++ch) {
        batch.channels[ch].resize(points);
        for (size_t i = 0; i < points; ++i) {
            batch.channels[ch][i] =
                static_cast<float>(seq * 1000 + ch * 100 + i) * 0.01F;
        }
    }
    return batch;
}

} // namespace

// 1. Validação estrutural do layout e CRC32 do trailer de 64 bytes
void test_trailer_structure_and_crc() {
    static_assert(sizeof(CaptureCompletionTrailer) == 64, "Trailer must be exactly 64 bytes");

    CaptureCompletionTrailer tr{};
    tr.magic = CAPTURE_TRAILER_MAGIC;
    tr.version = 1;
    tr.trailer_size = sizeof(CaptureCompletionTrailer);
    tr.closure_reason = static_cast<uint32_t>(ClosureReason::Normal);
    tr.gaps_count = 0;
    tr.total_blocks = 42;
    tr.total_samples_per_channel = 42000;
    tr.end_timestamp_ns = 1760000000000000000ULL;
    tr.first_sequence = 0;
    tr.overruns_count = 0;
    tr.trailer_crc32 = calculate_trailer_crc32(tr);

    EXPECT_TRUE(static_cast<bool>(is_valid_trailer(tr)));

    // Replace the closure reason without updating the CRC.
    tr.closure_reason = 999;
    EXPECT_TRUE(static_cast<bool>(!is_valid_trailer(tr)));
}

// 2. Gravação completa com trailer verificável
void test_complete_recording_with_trailer() {
    constexpr int COMPLETE_BLOCK_SAMPLES_PER_CHANNEL = 200;
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_complete.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    auto wr_res = writer.open(path, CAPTURE_AGGREGATE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                              SampleStorageFormat::Float32_Volts, CAPTURE_CHANNEL_RATE_HZ, 0);
    EXPECT_TRUE(static_cast<bool>(wr_res.has_value()));
    writer.enable_completion_trailer(true);

    const size_t num_blocks = 5;
    for (size_t i = 0; i < num_blocks; ++i) {
        auto batch = make_test_batch(i, FIXTURE_FIRST_HOST_TIMESTAMP_NS + i * FIXTURE_HOST_BLOCK_SPACING_NS,
                                     COMPLETE_BLOCK_SAMPLES_PER_CHANNEL, CAPTURE_CHANNEL_RATE_HZ);
        auto w_res = writer.write_batch(batch);
        EXPECT_TRUE(static_cast<bool>(w_res.has_value()));
    }

    auto cl_res = writer.close(false, ClosureReason::Normal, true);
    EXPECT_TRUE(static_cast<bool>(cl_res.has_value()));

    CaptureReader reader;
    auto rd_res = reader.open(path);
    EXPECT_TRUE(static_cast<bool>(rd_res.has_value()));

    auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::Complete));
    EXPECT_TRUE(static_cast<bool>(report.has_completion_trailer == true));
    EXPECT_TRUE(static_cast<bool>(report.closure_reason.has_value() && *report.closure_reason == ClosureReason::Normal));
    EXPECT_TRUE(static_cast<bool>(report.total_blocks_found == 5));
    EXPECT_TRUE(static_cast<bool>(report.total_samples_per_channel == 1000));
    EXPECT_TRUE(static_cast<bool>(report.first_verified_timestamp_ns == 1'000'000'000ULL));
    EXPECT_TRUE(static_cast<bool>(report.last_verified_timestamp_ns == 1'040'000'000ULL));
    EXPECT_TRUE(static_cast<bool>(report.max_verified_block_interval_ns == 10'000'000ULL));
    EXPECT_TRUE(static_cast<bool>(report.max_interval_end_sequence == 1));
    EXPECT_TRUE(static_cast<bool>(report.max_interval_end_timestamp_ns == 1'010'000'000ULL));
    EXPECT_TRUE(static_cast<bool>(report.gaps_detected == 0));
    EXPECT_TRUE(static_cast<bool>(report.corrupted_blocks_count == 0));
    EXPECT_TRUE(static_cast<bool>(!report.is_truncated));

    reader.close();
    safe_remove(path);
}

// 3. Gravação interrompida terminando exatamente na borda de um bloco (ausência de conclusão identificável)
void test_interrupted_recoverable_at_block_boundary() {
    constexpr int INTERRUPTED_BLOCK_SAMPLES_PER_CHANNEL = 150;
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_unclosed.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    auto wr_res = writer.open(path, CAPTURE_AGGREGATE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                              SampleStorageFormat::Float32_Volts, CAPTURE_CHANNEL_RATE_HZ, 0);
    EXPECT_TRUE(static_cast<bool>(wr_res.has_value()));
    writer.enable_completion_trailer(false);

    for (size_t i = 0; i < 4; ++i) {
        auto batch = make_test_batch(i, FIXTURE_FIRST_HOST_TIMESTAMP_NS + i * FIXTURE_HOST_BLOCK_SPACING_NS,
                                     INTERRUPTED_BLOCK_SAMPLES_PER_CHANNEL, CAPTURE_CHANNEL_RATE_HZ);
        auto w_res = writer.write_batch(batch);
        EXPECT_TRUE(static_cast<bool>(w_res.has_value()));
    }

    // Fecha sem trailer
    auto cl_res = writer.close(false, ClosureReason::Normal, false);
    EXPECT_TRUE(static_cast<bool>(cl_res.has_value()));

    CaptureReader reader;
    auto rd_res = reader.open(path);
    EXPECT_TRUE(static_cast<bool>(rd_res.has_value()));

    auto report = reader.audit_integrity();
    // Ausência de conclusão identificável mesmo quando termina na borda de bloco!
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::InterruptedRecoverable));
    EXPECT_TRUE(static_cast<bool>(report.has_completion_trailer == false));
    EXPECT_TRUE(static_cast<bool>(report.total_blocks_found == 4));
    EXPECT_TRUE(static_cast<bool>(report.total_samples_per_channel == 600));
    EXPECT_TRUE(static_cast<bool>(report.corrupted_blocks_count == 0));
    EXPECT_TRUE(static_cast<bool>(!report.is_truncated));

    reader.close();
    safe_remove(path);
}

// 4. Detecção de adulteração de payload (CRC Mismatch)
void test_corrupted_payload_detection() {
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_bad_payload.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, CAPTURE_AGGREGATE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                                             SampleStorageFormat::Float32_Volts).has_value()));
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 3; ++i) {
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(
            i, FIXTURE_FIRST_HOST_TIMESTAMP_NS + i * FIXTURE_HOST_BLOCK_SPACING_NS)).has_value()));
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    // Adultera 1 byte de amostra no meio do arquivo
    constexpr int PAYLOAD_MUTATION_OFFSET_BYTES = 50;
    bytes[FIXTURE_FILE_HEADER_BYTES + FIXTURE_BLOCK_HEADER_BYTES + PAYLOAD_MUTATION_OFFSET_BYTES] ^= 0x5A;
    write_entire_file(path, bytes);

    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path).has_value()));
    auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::Corrupted));
    EXPECT_TRUE(static_cast<bool>(report.corrupted_blocks_count > 0));

    reader.close();
    safe_remove(path);
}

// 5. Detecção de inversão / adulteração temporal (timestamp inconsistente)
void test_timestamp_inversion_detection() {
    constexpr auto FIRST_TIMESTAMP_BEFORE_MUTATION_NS = 2000000000ULL;
    constexpr auto REVERSED_TIMESTAMP_NS = 1000000000ULL;
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_bad_timestamp.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, CAPTURE_AGGREGATE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                                             SampleStorageFormat::Float32_Volts).has_value()));
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 3; ++i) {
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(
            i, FIRST_TIMESTAMP_BEFORE_MUTATION_NS + i * FIXTURE_HOST_BLOCK_SPACING_NS)).has_value()));
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    // Force the second block's timestamp below the first block's.
    BlockHeader block{};
    constexpr size_t block_offset = FIXTURE_FILE_HEADER_BYTES + FIXTURE_FLOAT_BLOCK_BYTES;
    std::memcpy(&block, bytes.data() + block_offset, sizeof(block));
    block.timestamp_ns = REVERSED_TIMESTAMP_NS;
    // Exercise timestamp ordering independently of block checksum validation.
    const auto payload = std::span(bytes).subspan(block_offset + sizeof(block), block.payload_bytes);
    block.block_crc32 = Crc32::calculate(payload, block_crc_seed(CAPTURE_FORMAT_VERSION_3, block));
    std::memcpy(bytes.data() + block_offset, &block, sizeof(block));
    write_entire_file(path, bytes);

    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path).has_value()));
    auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::Corrupted));
    EXPECT_TRUE(static_cast<bool>(report.diagnostic_message.find("timestamp inconsistente") != std::string::npos));
    EXPECT_TRUE(static_cast<bool>(report.block_timestamp_regressions == 1));
    EXPECT_TRUE(static_cast<bool>(report.max_block_timestamp_regression_ns == 1'000'000'000));
    EXPECT_TRUE(static_cast<bool>(report.corrupted_blocks_count == 0 && report.gaps_detected == 0));

    reader.close();
    safe_remove(path);
}

// 6. Detecção de bloco truncado no meio
void test_truncated_block_detection() {
    constexpr int MISSING_FILE_TAIL_BYTES = 100;
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_trunc.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, CAPTURE_AGGREGATE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                                             SampleStorageFormat::Float32_Volts).has_value()));
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 3; ++i) {
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(
            i, FIXTURE_FIRST_HOST_TIMESTAMP_NS + i * FIXTURE_HOST_BLOCK_SPACING_NS)).has_value()));
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    // Trunca 100 bytes do final
    bytes.resize(bytes.size() - MISSING_FILE_TAIL_BYTES);
    write_entire_file(path, bytes);

    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path).has_value()));
    auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::Corrupted));

    reader.close();
    safe_remove(path);
}

// 7. Remoção de blocos inteiros com trailer presente detecta divergência
void test_removed_blocks_detection() {
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_removed_block.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, CAPTURE_AGGREGATE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                                             SampleStorageFormat::Float32_Volts).has_value()));
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 4; ++i) {
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(
            i, FIXTURE_FIRST_HOST_TIMESTAMP_NS + i * FIXTURE_HOST_BLOCK_SPACING_NS)).has_value()));
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    // Remove the third block and leave the completion trailer at EOF.
    const auto removed_block = bytes.begin() + FIXTURE_FILE_HEADER_BYTES + 2 * FIXTURE_FLOAT_BLOCK_BYTES;
    bytes.erase(removed_block, removed_block + FIXTURE_FLOAT_BLOCK_BYTES);
    write_entire_file(path, bytes);

    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path).has_value()));
    auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::Corrupted));

    reader.close();
    safe_remove(path);
}

void test_v3_metadata_crc_and_v2_compatibility() {
    const auto path = LsrecIntegrityTest_temp_dir() / "metadata_versions.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 100'000, 0x0F)));
    for (uint64_t seq = 0; seq < 3; ++seq) {
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(
            make_test_batch(seq, 2'000'000'000ULL + seq * 10'000'000ULL))));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close()));

    const auto original = read_entire_file(path);
    for (const size_t field : {offsetof(BlockHeader, timestamp_ns), offsetof(BlockHeader, seq_id),
                               offsetof(BlockHeader, flags)}) {
        auto changed = original;
        changed[sizeof(CaptureFileHeader) + field] ^= 1;
        write_entire_file(path, changed);
        CaptureReader reader;
        EXPECT_TRUE(static_cast<bool>(reader.open(path)));
        const auto batch = reader.read_next_block();
        EXPECT_TRUE(static_cast<bool>(!batch && batch.error() == ReadError::ChecksumMismatch));
    }

    auto legacy = original;
    CaptureFileHeader header{};
    std::memcpy(&header, legacy.data(), sizeof(header));
    header.version = CAPTURE_FORMAT_VERSION_2;
    header.magic = CAPTURE_FILE_MAGIC_V2;
    header.header_crc32 = Crc32::calculate({reinterpret_cast<const uint8_t*>(&header),
                                           offsetof(CaptureFileHeader, header_crc32)});
    std::memcpy(legacy.data(), &header, sizeof(header));

    size_t offset = sizeof(header);
    size_t middle_payload = 0;
    for (uint64_t seq = 0; seq < 3; ++seq) {
        BlockHeader block{};
        std::memcpy(&block, legacy.data() + offset, sizeof(block));
        EXPECT_TRUE(static_cast<bool>(block.seq_id == seq));
        const auto payload_offset = offset + sizeof(block);
        const auto payload = std::span(legacy).subspan(payload_offset, block.payload_bytes);
        block.block_crc32 = Crc32::calculate(payload);
        std::memcpy(legacy.data() + offset, &block, sizeof(block));
        if (seq == 1) {
            middle_payload = payload_offset;
        }
        offset = payload_offset + block.payload_bytes;
    }
    write_entire_file(path, legacy);
    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path)));
    const auto batch = reader.read_next_block();
    EXPECT_TRUE(static_cast<bool>(batch && batch->sequence_id == 0 && batch->host_timestamp_ns == 2'000'000'000ULL));
    EXPECT_TRUE(static_cast<bool>(reader.verify_remaining()));
    reader.close();
    IndexedCaptureReader index;
    EXPECT_TRUE(static_cast<bool>(index.open_file(path) && index.total_blocks() == 3));
    const auto last = index.read_block(2);
    EXPECT_TRUE(static_cast<bool>(last && last->sequence_id == 2));
    index.close();

    legacy[middle_payload] ^= 1;
    write_entire_file(path, legacy);
    const auto target = LsrecIntegrityTest_temp_dir() / "recovered_legacy_v2.lsrec";
    const auto recovered = recover_capture(path, target);
    EXPECT_TRUE(static_cast<bool>(recovered && recovered->success && recovered->valid_blocks_recovered == 2 &&
                recovered->corrupted_blocks_discarded == 1 && recovered->gaps_detected == 1));
    EXPECT_TRUE(static_cast<bool>(read_entire_file(path) == legacy));
    EXPECT_TRUE(static_cast<bool>(index.open_file(target) && index.total_blocks() == 2 && !index.has_terminal_gap_at_end()));
    const auto resumed = index.read_block(1);
    EXPECT_TRUE(static_cast<bool>(resumed && resumed->has_gap_before() && resumed->sequence_id == last->sequence_id &&
                resumed->host_timestamp_ns == last->host_timestamp_ns && resumed->channels == last->channels));
}

// 8. Arquivo legado V1 (LSREC01) e preservação de garantias
void test_legacy_v1_file_guarantees() {
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_legacy_v1.lsrec";
    safe_remove(path);

    // Cria arquivo V1 manualmente
    constexpr auto FIRST_V1_TIMESTAMP_NS = 1'700'000'000'000'000'000ULL;
    constexpr int V1_BLOCK_INTERVAL_NS = 100'000;
    constexpr int V1_CHANNEL_COUNT = 2;
    constexpr int V1_SAMPLES_PER_CHANNEL = 10;
    constexpr int V1_PAYLOAD_SAMPLES = V1_CHANNEL_COUNT * V1_SAMPLES_PER_CHANNEL;
    CaptureFileHeader h{};
    h.magic = CAPTURE_FILE_MAGIC;
    h.version = 1;
    h.header_size = sizeof(CaptureFileHeader);
    h.start_timestamp_ns = FIRST_V1_TIMESTAMP_NS;
    h.sample_rate_hz = 100'000.0;
    h.active_channels_mask = 0x03;
    h.sample_format = static_cast<uint8_t>(SampleStorageFormat::Float32_Volts);
    h.channel_count = V1_CHANNEL_COUNT;
    h.header_crc32 = Crc32::calculate({reinterpret_cast<const uint8_t*>(&h), FIXTURE_HEADER_CRC_PREFIX_BYTES});

    std::vector<uint8_t> data(sizeof(CaptureFileHeader));
    std::memcpy(data.data(), &h, sizeof(h));

    // Bloco 0
    BlockHeader bh{};
    bh.sync_marker = BLOCK_SYNC_MARKER;
    bh.seq_id = 0;
    bh.timestamp_ns = FIRST_V1_TIMESTAMP_NS;
    bh.points_per_channel = V1_SAMPLES_PER_CHANNEL;
    bh.payload_bytes = V1_PAYLOAD_SAMPLES * sizeof(float);
    bh.channel_mask = 0x03;
    bh.flags = 0;
    std::vector<float> samples(V1_PAYLOAD_SAMPLES, 1.23F);
    bh.block_crc32 = Crc32::calculate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(samples.data()), bh.payload_bytes));

    data.resize(sizeof(CaptureFileHeader) + sizeof(BlockHeader) + bh.payload_bytes);
    std::memcpy(data.data() + sizeof(CaptureFileHeader), &bh, sizeof(bh));
    std::memcpy(data.data() + sizeof(CaptureFileHeader) + sizeof(bh), samples.data(), bh.payload_bytes);

    write_entire_file(path, data);

    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path).has_value()));
    auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::InterruptedRecoverable));
    EXPECT_TRUE(static_cast<bool>(report.demonstrated_guarantees.find("Versao 1 (legada)") != std::string::npos));

    reader.close();
    IndexedCaptureReader index;
    EXPECT_TRUE(static_cast<bool>(index.open_file(path) && index.total_blocks() == 1));
    const auto indexed = index.read_block(0);
    const std::vector<float> expected(10, 1.23F);
    EXPECT_TRUE(static_cast<bool>(indexed && indexed->sequence_id == 0 && indexed->channels[0] == expected &&
                indexed->channels[1] == expected));
    index.close();

    // A second V1 block was interrupted midway through its payload.
    const auto second_offset = data.size();
    bh.seq_id = 1;
    bh.timestamp_ns += V1_BLOCK_INTERVAL_NS;
    data.resize(second_offset + sizeof(bh) + bh.payload_bytes / 2);
    std::memcpy(data.data() + second_offset, &bh, sizeof(bh));
    std::memcpy(data.data() + second_offset + sizeof(bh), samples.data(), bh.payload_bytes / 2);
    write_entire_file(path, data);

    EXPECT_TRUE(static_cast<bool>(reader.open(path)));
    const auto sequential = reader.read_next_block();
    EXPECT_TRUE(static_cast<bool>(sequential && sequential->sequence_id == indexed->sequence_id &&
                sequential->host_timestamp_ns == indexed->host_timestamp_ns &&
                sequential->channels == indexed->channels));
    EXPECT_TRUE(static_cast<bool>(!reader.read_next_block()));
    reader.close();
    const auto recovered = LsrecIntegrityTest_temp_dir() / "recovered_legacy_v1.lsrec";
    const auto recovery = recover_capture(path, recovered);
    EXPECT_TRUE(static_cast<bool>(recovery && recovery->success && recovery->valid_blocks_recovered == 1 &&
                recovery->gaps_detected == 1));
    EXPECT_TRUE(static_cast<bool>(read_entire_file(path) == data));
    EXPECT_TRUE(static_cast<bool>(index.open_file(recovered) && index.total_blocks() == 1 && index.has_terminal_gap_at_end()));
    const auto recovered_block = index.read_block(0);
    EXPECT_TRUE(static_cast<bool>(recovered_block && recovered_block->sequence_id == indexed->sequence_id &&
                recovered_block->host_timestamp_ns == indexed->host_timestamp_ns &&
                recovered_block->channels == indexed->channels));
    index.close();
    safe_remove(recovered);

    // Put a plausible header with a bad CRC between the damaged block and the valid one.
    const auto decoy_offset = second_offset + sizeof(bh) + bh.payload_bytes;
    const auto third_offset = decoy_offset + sizeof(bh) + bh.payload_bytes;
    data.resize(third_offset + sizeof(bh) + bh.payload_bytes);
    std::memcpy(data.data() + second_offset + sizeof(bh), samples.data(), bh.payload_bytes);
    data[second_offset + sizeof(bh)] ^= 1;
    bh.seq_id = 2;
    bh.timestamp_ns += V1_BLOCK_INTERVAL_NS;
    std::ranges::fill(samples, 2.5F);
    bh.block_crc32 = Crc32::calculate(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(samples.data()), bh.payload_bytes));
    auto decoy = bh;
    decoy.block_crc32 ^= 1;
    std::memcpy(data.data() + decoy_offset, &decoy, sizeof(decoy));
    std::memcpy(data.data() + decoy_offset + sizeof(decoy), samples.data(), bh.payload_bytes);
    std::memcpy(data.data() + third_offset, &bh, sizeof(bh));
    std::memcpy(data.data() + third_offset + sizeof(bh), samples.data(), bh.payload_bytes);
    write_entire_file(path, data);

    const auto resumed = recover_capture(path, recovered);
    EXPECT_TRUE(static_cast<bool>(resumed && resumed->success && resumed->valid_blocks_recovered == 2 &&
                resumed->corrupted_blocks_discarded == 2 && resumed->gaps_detected == 1));
    EXPECT_TRUE(static_cast<bool>(read_entire_file(path) == data));
    EXPECT_TRUE(static_cast<bool>(index.open_file(recovered) && index.total_blocks() == 2 && !index.has_terminal_gap_at_end()));
    const auto final = index.read_block(1);
    const std::vector<float> final_expected(10, 2.5F);
    const auto bh_ts = bh.timestamp_ns;
    EXPECT_TRUE(static_cast<bool>(final && final->sequence_id == 2 && final->has_gap_before() &&
                final->host_timestamp_ns == bh_ts &&
                final->channels[0] == final_expected && final->channels[1] == final_expected));
    index.close();
    safe_remove(recovered);
    safe_remove(path);
}

// 9. Versão não suportada
void test_unsupported_version_detection() {
    std::filesystem::path path = LsrecIntegrityTest_temp_dir() / "temp_test_unsupported.lsrec";
    safe_remove(path);

    CaptureFileHeader h{};
    h.magic = {'L','S','R','E','C','9','9',0};
    h.version = 99;
    h.header_size = FIXTURE_FILE_HEADER_BYTES;
    h.sample_rate_hz = 100000.0;
    h.active_channels_mask = 1;
    h.channel_count = 1;
    h.header_crc32 = Crc32::calculate({reinterpret_cast<const uint8_t*>(&h), FIXTURE_HEADER_CRC_PREFIX_BYTES});

    std::vector<uint8_t> data(FIXTURE_FILE_HEADER_BYTES);
    std::memcpy(data.data(), &h, FIXTURE_FILE_HEADER_BYTES);
    write_entire_file(path, data);

    CaptureReader reader;
    auto res = reader.open(path);
    // Mágica desconhecida rejeitada logo no open()
    EXPECT_TRUE(static_cast<bool>(!res.has_value()));
    EXPECT_TRUE(static_cast<bool>(res.error() == ReadError::InvalidMagic));

    reader.close();
    safe_remove(path);
}

// 10. Recuperação não destrutiva: gera saída separada e conserva arquivo original intacto
void test_recovery_conserves_origin_and_produces_complete_output() {
    std::filesystem::path input_path = LsrecIntegrityTest_temp_dir() / "temp_recover_input.lsrec";
    std::filesystem::path output_path = LsrecIntegrityTest_temp_dir() / "temp_recover_output.lsrec";
    safe_remove(input_path);
    safe_remove(output_path);

    // Cria arquivo com 4 blocos, sem trailer
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(input_path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts).has_value()));
    writer.enable_completion_trailer(false);
    constexpr auto last_stamp = std::numeric_limits<uint64_t>::max();
    constexpr std::array qualities{core::TimeQuality::HardwareClock, core::TimeQuality::HostMonotonic,
                                  core::TimeQuality::InterpolatedOrInferred, core::TimeQuality::Unknown};
    for (size_t i = 0; i < 4; ++i) {
        const auto stamp = i == 3 ? last_stamp : 1'000'000'000ULL + i * 10'000'000ULL;
        auto batch = make_test_batch(i, stamp, 100);
        batch.time_quality = qualities[i];
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch).has_value()));
    }
    writer.close(false, ClosureReason::Normal, false);

    // Salva cópia exata do conteúdo de entrada
    auto original_bytes = read_entire_file(input_path);

    // Executa recuperação
    auto rec_res = recover_capture(input_path, output_path);
    EXPECT_TRUE(static_cast<bool>(rec_res.has_value()));
    const auto& report = *rec_res;
    EXPECT_TRUE(static_cast<bool>(report.success));
    EXPECT_TRUE(static_cast<bool>(report.valid_blocks_recovered == 4));
    EXPECT_TRUE(static_cast<bool>(report.total_samples_per_channel == 400));
    EXPECT_TRUE(static_cast<bool>(report.start_timestamp_ns == 1'000'000'000ULL));
    EXPECT_TRUE(static_cast<bool>(report.end_timestamp_ns == last_stamp));

    // 1. Conservação da origem: input_path não foi alterado em nenhum byte!
    auto current_input_bytes = read_entire_file(input_path);
    EXPECT_TRUE(static_cast<bool>(current_input_bytes == original_bytes));

    // 2. Arquivo recuperado possui status Complete e trailer com ClosureReason::Recovered
    CaptureReader rec_reader;
    EXPECT_TRUE(static_cast<bool>(rec_reader.open(output_path).has_value()));
    for (const auto quality : qualities) {
        const auto recovered = rec_reader.read_next_block();
        EXPECT_TRUE(static_cast<bool>(recovered && recovered->time_quality == quality));
    }
    auto audit = rec_reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(audit.status == CaptureIntegrityStatus::Complete));
    EXPECT_TRUE(static_cast<bool>(audit.has_completion_trailer));
    EXPECT_TRUE(static_cast<bool>(audit.closure_reason.has_value() && *audit.closure_reason == ClosureReason::Recovered));
    EXPECT_TRUE(static_cast<bool>(audit.total_blocks_found == 4));
    EXPECT_TRUE(static_cast<bool>(audit.total_samples_per_channel == 400));

    rec_reader.close();
    safe_remove(input_path);
    safe_remove(output_path);
}

void test_recovery_refuses_aliases_and_existing_destinations() {
    const auto &directory = LsrecIntegrityTest_temp_dir();
    const auto source = directory / "protected_source.lsrec";
    const auto destination = directory / "protected_destination.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 100'000, 0x04)));
    auto batch = make_test_batch(0, 2'000'000'000ULL);
    for (const auto ch : {0, 1, 3}) {
        batch.channels[ch].clear();
    }
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    EXPECT_TRUE(static_cast<bool>(writer.close(true)));
    const auto original = read_entire_file(source);
    EXPECT_TRUE(static_cast<bool>(!recover_capture(source, directory / "." / source.filename())));
    EXPECT_TRUE(static_cast<bool>(read_entire_file(source) == original));

    const auto hardlink = directory / "source_hardlink.lsrec";
    std::error_code link_error;
    std::filesystem::create_hard_link(source, hardlink, link_error);
    if (!link_error) {
        EXPECT_TRUE(static_cast<bool>(!recover_capture(source, hardlink)));
        EXPECT_TRUE(static_cast<bool>(read_entire_file(hardlink) == original));
    }
    const auto symlink = directory / "source_symlink.lsrec";
    std::filesystem::create_symlink(source, symlink, link_error);
    if (!link_error) {
        EXPECT_TRUE(static_cast<bool>(!recover_capture(source, symlink)));
        EXPECT_TRUE(static_cast<bool>(read_entire_file(symlink) == original));
    }

    auto recover = [&] { return recover_capture(source, destination); };
    auto competing = std::async(std::launch::async, recover);
    const auto first = recover();
    const auto second = competing.get();
    EXPECT_TRUE(static_cast<bool>(first.has_value() != second.has_value()));
    const auto& successful = first ? *first : *second;
    EXPECT_TRUE(static_cast<bool>(successful.success && successful.total_samples_per_channel == batch.channels[2].size()));
    EXPECT_TRUE(static_cast<bool>(successful.gaps_detected == 1));
    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(destination)));
    const auto decoded = reader.read_next_block();
    EXPECT_TRUE(static_cast<bool>(decoded && decoded->channels[2] == batch.channels[2]));
    const auto final = reader.read_next_block();
    EXPECT_TRUE(static_cast<bool>(!final && final.error() == ReadError::SequenceGap));
    reader.close();
    const auto recovered = read_entire_file(destination);
    EXPECT_TRUE(static_cast<bool>(!recover_capture(source, destination)));
    EXPECT_TRUE(static_cast<bool>(read_entire_file(destination) == recovered));
    EXPECT_TRUE(static_cast<bool>(read_entire_file(source) == original));
}

void test_recovery_does_not_publish_empty_output() {
    const auto &directory = LsrecIntegrityTest_temp_dir();
    const auto source = directory / "empty_recovery_source.lsrec";
    const auto destination = directory / "empty_recovery_output.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 100'000, 1)));
    EXPECT_TRUE(static_cast<bool>(writer.close()));
    const auto report = recover_capture(source, destination);
    EXPECT_TRUE(static_cast<bool>(report && !report->success && report->valid_blocks_recovered == 0));
    EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(destination)));
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        EXPECT_TRUE(
            static_cast<bool>(!entry.path().filename().string().starts_with(
                ".librescope-output-")));
    }
}

void test_crc32_unaligned_and_incremental() {
    constexpr int INPUT_BUFFER_BYTES = 128;
    constexpr int TESTED_LEADING_OFFSETS = 8;
    constexpr int MAX_TESTED_PAYLOAD_BYTES = 64;
    constexpr uint32_t LCG_MULTIPLIER = 1664525U;
    constexpr uint32_t LCG_INCREMENT = 1013904223U;
    constexpr int LCG_HIGH_BYTE_SHIFT_BITS = 24;
    std::array<uint8_t, INPUT_BUFFER_BYTES> bytes{};
    uint32_t random = 1;
    for (auto& byte : bytes) {
        random = random * LCG_MULTIPLIER + LCG_INCREMENT;
        byte = static_cast<uint8_t>(random >> LCG_HIGH_BYTE_SHIFT_BITS);
    }
    const auto reference = [](std::span<const uint8_t> data, uint32_t crc) {
        for (uint8_t byte : data) {
            crc ^= byte;
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320U : 0U);
            }
        }
        return ~crc;
    };
    for (size_t offset = 0; offset < TESTED_LEADING_OFFSETS; ++offset) {
        for (size_t size = 0; size <= MAX_TESTED_PAYLOAD_BYTES; ++size) {
            const auto data = std::span(bytes).subspan(offset, size);
            constexpr uint32_t seed = 0x12345678U;
            const auto expected = reference(data, seed);
            EXPECT_TRUE(static_cast<bool>(Crc32::calculate(data, seed) == expected));
            const auto split = size / 2;
            const auto prefix = Crc32::calculate(data.first(split), seed);
            EXPECT_TRUE(static_cast<bool>(Crc32::calculate(data.subspan(split), ~prefix) == expected));
        }
    }
}

void test_audit_counts_each_gap_once_on_repeat() {
    const auto path = LsrecIntegrityTest_temp_dir() / "audit_gap.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 100'000, 0x0F, SampleStorageFormat::Float32_Volts, 0, 0)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(0, 1'000'000'000ULL))));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(2, 1'020'000'000ULL), Flag_BufferOverrun)));
    EXPECT_TRUE(static_cast<bool>(writer.close(true)));
    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path)));
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto report = reader.audit_integrity();
        EXPECT_TRUE(static_cast<bool>(report.gaps_detected == 2 && report.total_blocks_found == 2));
        EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::RecordedGaps));
        EXPECT_TRUE(static_cast<bool>(reader.acquisition_errors().overruns == 1));
    }
    reader.close();
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 100'000, 0x0F)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(0, 1'000'000'000ULL))));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(2, 1'020'000'000ULL))));
    EXPECT_TRUE(static_cast<bool>(writer.close(false, ClosureReason::DiskSpaceLow, true)));
    EXPECT_TRUE(static_cast<bool>(reader.open(path)));
    const auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::RecordedGaps && report.gaps_detected == 1));
    EXPECT_TRUE(static_cast<bool>(report.has_completion_trailer && report.closure_reason == ClosureReason::DiskSpaceLow));
    EXPECT_TRUE(static_cast<bool>(report.trailer_total_blocks == 2));
    reader.close();
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 100'000, 0x0F)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(0, 1'000'000'000ULL), Flag_HardwareError)));
    EXPECT_TRUE(static_cast<bool>(writer.close(false, ClosureReason::Normal, true)));
    EXPECT_TRUE(static_cast<bool>(reader.open(path)));
    const auto failed_acquisition = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(failed_acquisition.status == CaptureIntegrityStatus::RecordedGaps));
    EXPECT_TRUE(static_cast<bool>(failed_acquisition.gaps_detected == 1 && failed_acquisition.has_completion_trailer));
}

void test_audit_detects_evicted_first_block() {
    const auto path = LsrecIntegrityTest_temp_dir() / "missing_initial_block.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 100'000, 0x0F, SampleStorageFormat::Float32_Volts, 0, 10)));
    constexpr size_t points = 100;
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(10, 1'000'000'000ULL, points))));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(11, 1'010'000'000ULL, points))));
    EXPECT_TRUE(static_cast<bool>(writer.close(false, ClosureReason::Normal, false)));

    auto bytes = read_entire_file(path);
    const auto first = bytes.begin() + sizeof(CaptureFileHeader);
    bytes.erase(first, first + sizeof(BlockHeader) + 4 * points * sizeof(float));
    write_entire_file(path, bytes);

    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path)));
    const auto report = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::Corrupted));
    EXPECT_TRUE(static_cast<bool>(report.gaps_detected == 1 && report.total_blocks_found == 1));
    EXPECT_TRUE(static_cast<bool>(report.first_verified_sequence == 11 && report.last_verified_sequence == 11));
}

void check_integrity_across_byte_boundaries(bool raw,
        std::optional<CaptureSegmentIdentity> identity = std::nullopt) {
    const auto original = LsrecIntegrityTest_temp_dir() / "byte_boundary_original.lsrec";
    const auto candidate = LsrecIntegrityTest_temp_dir() / "byte_boundary_candidate.lsrec";
    const auto recovered = LsrecIntegrityTest_temp_dir() / "byte_boundary_recovered.lsrec";
    constexpr size_t points = 4;
    constexpr size_t block_count = 2;
    const size_t header_bytes = sizeof(CaptureFileHeader) + (raw ? CAPTURE_AFFINE_TRANSFORM_BYTES : 0) +
                                (identity ? sizeof(CaptureSegmentExtension) : 0);
    const size_t block_bytes = sizeof(BlockHeader) + points * 4 * (raw ? sizeof(core::RawSample) : sizeof(float));
    const bool check_index = raw || identity.has_value();
    auto check_candidate = [&](const std::vector<uint8_t>& bytes, size_t complete_blocks,
                               bool header_valid, bool indexable, const std::string& context) {
        write_entire_file(candidate, bytes);
        CaptureReader reader;
        if (reader.open(candidate).has_value() != header_valid) {
            throw std::runtime_error(context +
                                     ": unexpected file header verdict");
        }
        if (!header_valid) {
            if (check_index) {
                IndexedCaptureReader index;
                EXPECT_TRUE(static_cast<bool>(!index.open_file(candidate)));
                const auto result = recover_capture(candidate, recovered);
                EXPECT_TRUE(static_cast<bool>(result && !result->success && !std::filesystem::exists(recovered)));
            }
            return;
        }
        const auto report = reader.audit_integrity();
        if (report.status == CaptureIntegrityStatus::Complete ||
            report.total_blocks_found > complete_blocks) {
            throw std::runtime_error(
                context +
                ": audit accepted more data than the file can verify");
        }
        if (check_index) {
            IndexedCaptureReader index;
            if (index.open_file(candidate).has_value() != indexable ||
                (indexable && index.total_blocks() != complete_blocks)) {
                throw std::runtime_error(
                    context +
                    ": index disagrees with the verified block boundary");
            }
        }
    };

    safe_remove(original);
    CaptureWriter writer;
    const auto format = raw ? SampleStorageFormat::RawAdc12_Int16 : SampleStorageFormat::Float32_Volts;
    std::optional<CaptureTransformExtension> extension;
    if (raw) {
        extension.emplace();
    }
    EXPECT_TRUE(static_cast<bool>(writer.open(original, 100'000.0, 0x0F, format, 0, {}, CaptureCreation::Exclusive,
                            {}, false, extension, identity)));
    writer.enable_completion_trailer(true);
    for (size_t i = 0; i < block_count; ++i) {
        auto batch = make_test_batch(i, 1'000'000'000ULL + i * 10'000'000ULL, points);
        if (raw) {
            for (size_t ch = 0; ch < 4; ++ch) {
                batch.raw_channels[ch].assign(
                    points, static_cast<core::RawSample>(2048 + ch + i));
            }
        }
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close(false, ClosureReason::Normal, true)));
    const auto valid = read_entire_file(original);
    EXPECT_TRUE(static_cast<bool>(valid.size() == header_bytes + block_count * block_bytes + sizeof(CaptureCompletionTrailer)));
    {
        CaptureReader reader;
        EXPECT_TRUE(static_cast<bool>(reader.open(original)));
        const auto report = reader.audit_integrity();
        EXPECT_TRUE(static_cast<bool>(report.status == CaptureIntegrityStatus::Complete && report.total_blocks_found == block_count));
    }

    for (size_t cut = 0; cut < valid.size(); ++cut) {
        const bool header_valid = cut >= header_bytes;
        const size_t complete = header_valid ? std::min(block_count, (cut - header_bytes) / block_bytes) : 0;
        const bool indexable = header_valid && cut == header_bytes + complete * block_bytes;
        check_candidate({valid.begin(), valid.begin() + cut}, complete, header_valid, indexable,
                        "truncation at byte " + std::to_string(cut));
    }

    auto changed = valid;
    for (size_t offset = check_index ? 0 : header_bytes; offset < changed.size(); ++offset) {
        changed[offset] ^= 1;
        check_candidate(changed, block_count, offset >= header_bytes, false,
                        "single-bit change at byte " + std::to_string(offset));
        changed[offset] ^= 1;
    }
    if (identity) {
        CaptureReader baseline;
        EXPECT_TRUE(static_cast<bool>(baseline.open(original)));
        const auto expected = baseline.read_next_block();
        EXPECT_TRUE(static_cast<bool>(expected));
        auto damaged_payload = valid;
        damaged_payload[header_bytes + block_bytes + sizeof(BlockHeader)] ^= 1;
        const auto recover_prefix = [&](const std::vector<uint8_t>& damaged) {
            write_entire_file(candidate, damaged);
            const auto result = recover_capture(candidate, recovered);
            EXPECT_TRUE(static_cast<bool>(result && result->success && result->valid_blocks_recovered == 1));
            EXPECT_TRUE(static_cast<bool>(read_entire_file(candidate) == damaged));
            CaptureReader sequential;
            EXPECT_TRUE(static_cast<bool>(sequential.open(recovered)));
            EXPECT_TRUE(static_cast<bool>(sequential.header().version == CAPTURE_FORMAT_VERSION_5 &&
                        sequential.segment_identity() == identity));
            const auto audit = sequential.audit_integrity();
            EXPECT_TRUE(static_cast<bool>(audit.status == CaptureIntegrityStatus::RecordedGaps &&
                        audit.total_blocks_found == 1 && audit.has_terminal_gap &&
                        !audit.has_completion_trailer));
            EXPECT_TRUE(static_cast<bool>(sequential.open(recovered)));
            const auto actual = sequential.read_next_block();
            EXPECT_TRUE(static_cast<bool>(actual && actual->sequence_id == expected->sequence_id &&
                        actual->host_timestamp_ns == expected->host_timestamp_ns &&
                        actual->time_quality == expected->time_quality &&
                        actual->session_id == expected->session_id));
            EXPECT_TRUE(static_cast<bool>(actual->channels == expected->channels && actual->raw_channels == expected->raw_channels));
            IndexedCaptureReader index;
            EXPECT_TRUE(static_cast<bool>(index.open_file(recovered) && index.total_blocks() == 1));
            EXPECT_TRUE(static_cast<bool>(index.terminal_gap_offsets().size() == 1));
            const auto indexed = index.read_block(0);
            EXPECT_TRUE(static_cast<bool>(indexed && indexed->sequence_id == actual->sequence_id &&
                        indexed->session_id == expected->session_id));
            if (raw) {
                for (size_t ch = 0; ch < 4; ++ch) {
                    std::vector<float> physical;
                    core::convert_adc_to_physical(actual->raw_channels[ch], actual->transforms[ch], physical);
                    EXPECT_TRUE(static_cast<bool>(indexed->channels[ch] == physical));
                }
            } else {
                EXPECT_TRUE(static_cast<bool>(indexed->channels == actual->channels));
            }
            sequential.close();
            index.close();
            safe_remove(recovered);
        };
        recover_prefix({valid.begin(), valid.begin() + header_bytes + block_bytes + sizeof(BlockHeader) + 1});
        recover_prefix(damaged_payload);
    }
    if (raw) {
        constexpr float largest = std::numeric_limits<float>::max();
        const std::array invalid_channels{
            CaptureChannelTransform{.v_per_lsb = largest, .cal_gain = 2.0F},
            CaptureChannelTransform{
                .cal_zero = std::numeric_limits<float>::quiet_NaN()},
            CaptureChannelTransform{.probe_attenuation = 0.0F},
            CaptureChannelTransform{.unit = 255},
            CaptureChannelTransform{.inverted = 2},
            CaptureChannelTransform{.reserved = 1}};
        for (size_t i = 0; i < invalid_channels.size(); ++i) {
            extension->channels[0] = invalid_channels[i];
            const auto bytes = std::span(reinterpret_cast<const uint8_t*>(&*extension),
                                         offsetof(CaptureTransformExtension, crc32));
            extension->crc32 = Crc32::calculate(bytes);
            std::memcpy(changed.data() + sizeof(CaptureFileHeader), &*extension, CAPTURE_AFFINE_TRANSFORM_BYTES);
            check_candidate(changed, 0, false, false, "invalid transform with valid CRC " + std::to_string(i));
            const auto opened = writer.open(recovered, 100'000.0, 0x0F, format, 0, {}, CaptureCreation::Exclusive,
                                            {}, false, extension);
            EXPECT_TRUE(static_cast<bool>(!opened && opened.error() == core::DeviceError::InvalidParameter));
            EXPECT_TRUE(static_cast<bool>(!std::filesystem::exists(recovered)));
        }
    }
    safe_remove(candidate);
    safe_remove(original);
}

void test_v3_integrity_across_byte_boundaries() {
    check_integrity_across_byte_boundaries(false);
}

void test_v4_integrity_across_byte_boundaries() {
    check_integrity_across_byte_boundaries(true);
}

void test_v5_integrity_across_byte_boundaries() {
    check_integrity_across_byte_boundaries(true, CaptureSegmentIdentity{{1}, 1});
    check_integrity_across_byte_boundaries(false, CaptureSegmentIdentity{{2}, 1});
}

void check_recovery_with_intact_final_block_and_trailer(bool raw,
        std::optional<CaptureSegmentIdentity> identity) {
    const auto &directory = LsrecIntegrityTest_temp_dir();
    const std::string suffix = identity ? (raw ? "-v5-raw.lsrec" : "-v5-volts.lsrec")
                                        : (raw ? "-v4.lsrec" : "-v3.lsrec");
    const auto source = directory / ("damaged-middle" + suffix);
    const auto target = directory / ("recovered-middle" + suffix);
    constexpr size_t points = 4;
    const size_t block_bytes = sizeof(BlockHeader) + points * 4 * (raw ? sizeof(core::RawSample) : sizeof(float));
    const auto format = raw ? SampleStorageFormat::RawAdc12_Int16 : SampleStorageFormat::Float32_Volts;
    std::optional<CaptureTransformExtension> extension;
    if (raw) {
        extension.emplace();
    }
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(source, 100'000, 0x0F, format,
                            0, 10, CaptureCreation::Exclusive, {}, false, extension, identity)));
    for (uint64_t seq = 10; seq < 13; ++seq) {
        auto batch = make_test_batch(seq, 1'000'000'000 + seq * 10'000'000, points);
        if (raw) {
            for (size_t ch = 0; ch < 4; ++ch) {
                batch.raw_channels[ch].assign(
                    points, static_cast<core::RawSample>(2048 + ch + seq));
            }
        }
        EXPECT_TRUE(static_cast<bool>(writer.write_batch(batch)));
    }
    EXPECT_TRUE(static_cast<bool>(writer.close(false, ClosureReason::Normal, true)));
    IndexedCaptureReader index;
    EXPECT_TRUE(static_cast<bool>(index.open_file(source) && index.total_blocks() == 3));
    const auto final_block = index.read_block(2);
    EXPECT_TRUE(static_cast<bool>(final_block));
    index.close();
    auto damaged = read_entire_file(source);
    const auto header_bytes = sizeof(CaptureFileHeader) + (extension ? CAPTURE_AFFINE_TRANSFORM_BYTES : 0) +
                              (identity ? sizeof(CaptureSegmentExtension) : 0);
    damaged[header_bytes + block_bytes + sizeof(BlockHeader)] ^= 1;
    write_entire_file(source, damaged);

    const auto result = recover_capture(source, target);
    EXPECT_TRUE(static_cast<bool>(result && result->success && result->valid_blocks_recovered == 2 &&
                result->corrupted_blocks_discarded == 1 && result->gaps_detected == 1));
    EXPECT_TRUE(static_cast<bool>(read_entire_file(source) == damaged));
    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(target) && reader.segment_identity() == identity));
    const auto audit = reader.audit_integrity();
    EXPECT_TRUE(static_cast<bool>(audit.status == CaptureIntegrityStatus::RecordedGaps && audit.gaps_detected == 1 &&
                audit.first_verified_sequence == 10 && audit.last_verified_sequence == 12 &&
                !audit.has_terminal_gap && audit.closure_reason == ClosureReason::Recovered));
    EXPECT_TRUE(static_cast<bool>(index.open_file(target) && index.total_blocks() == 2 && index.terminal_gap_offsets().empty()));
    const auto resumed = index.read_block(1);
    EXPECT_TRUE(static_cast<bool>(resumed && resumed->sequence_id == 12 && resumed->has_gap_before() &&
                resumed->host_timestamp_ns == final_block->host_timestamp_ns &&
                resumed->channels == final_block->channels && resumed->raw_channels == final_block->raw_channels));
}

void test_recovery_with_intact_final_block_and_trailer() {
    check_recovery_with_intact_final_block_and_trailer(false, std::nullopt);
    check_recovery_with_intact_final_block_and_trailer(true, std::nullopt);
    check_recovery_with_intact_final_block_and_trailer(false, CaptureSegmentIdentity{{1}, 1});
    check_recovery_with_intact_final_block_and_trailer(true, CaptureSegmentIdentity{{2}, 1});
}

void test_segment_identity_encoding() {
    const CaptureSegmentIdentity identity{
        .session_uuid = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16},
        .index = 0x01020304,
    };
    const CaptureSegmentExtension expected{
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
        4, 3, 2, 1, 0xe9, 0x76, 0xae, 0x13,
    };
    EXPECT_TRUE(static_cast<bool>(encode_segment_identity(identity) == expected));
    EXPECT_TRUE(static_cast<bool>(decode_segment_identity(expected) == identity));
    for (size_t i = 0; i < expected.size(); ++i) {
        auto damaged = expected;
        damaged[i] ^= 1;
        EXPECT_TRUE(static_cast<bool>(!decode_segment_identity(damaged)));
    }
    EXPECT_TRUE(static_cast<bool>(!decode_segment_identity(encode_segment_identity({identity.session_uuid, 0}))));
    EXPECT_TRUE(static_cast<bool>(!decode_segment_identity(encode_segment_identity({{}, 1}))));

    const auto path = LsrecIntegrityTest_temp_dir() / "identified-segment.lsrec";
    CaptureWriter writer;
    EXPECT_TRUE(static_cast<bool>(writer.open(path, 100'000.0, 0x0f, SampleStorageFormat::Float32_Volts,
                            25'000.0, 0, CaptureCreation::Exclusive, std::nullopt, false,
                            std::nullopt, identity)));
    EXPECT_TRUE(static_cast<bool>(writer.write_batch(make_test_batch(0, 1'000'000'000, 200, 25'000.0))));
    EXPECT_TRUE(static_cast<bool>(writer.close(false, ClosureReason::Normal, true)));
    CaptureReader reader;
    EXPECT_TRUE(static_cast<bool>(reader.open(path)));
    EXPECT_TRUE(static_cast<bool>(reader.header().version == CAPTURE_FORMAT_VERSION_5));
    EXPECT_TRUE(static_cast<bool>(reader.segment_identity() == identity));
    CaptureReader moved(std::move(reader));
    auto batch = moved.read_next_block();
    EXPECT_TRUE(static_cast<bool>(batch && batch->session_id == format_session_uuid(identity.session_uuid)));
    EXPECT_TRUE(static_cast<bool>(moved.audit_integrity().status == CaptureIntegrityStatus::Complete));
    moved.close();
    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(sizeof(CaptureFileHeader));
        file.put(0);
        EXPECT_TRUE(static_cast<bool>(file.good()));
    }
    // NOLINTNEXTLINE(bugprone-use-after-move): open() reinitializes the moved-from reader.
    EXPECT_TRUE(static_cast<bool>(!reader.open(path)));
}

// No arguments runs every case. Arguments select cases by name, and a
// leading '-' excludes one, so CTest can run the slow exhaustive cases as
// separate tests in parallel with the rest.

class LsrecIntegrityTest : public ::testing::Test {
protected:
    void SetUp() override {
        temp_ = std::make_unique<test::TempDirectory>();
        g_LsrecIntegrityTest_dir = &temp_->path();
    }
    void TearDown() override {
        g_LsrecIntegrityTest_dir = nullptr;
        temp_.reset();
    }
    std::unique_ptr<test::TempDirectory> temp_;
};

TEST_F(LsrecIntegrityTest, Crc32UnalignedAndIncremental) {
    test_crc32_unaligned_and_incremental();
}

TEST_F(LsrecIntegrityTest, SegmentIdentityEncoding) {
    test_segment_identity_encoding();
}

TEST_F(LsrecIntegrityTest, AuditCountsEachGapOnceOnRepeat) {
    test_audit_counts_each_gap_once_on_repeat();
}

TEST_F(LsrecIntegrityTest, AuditDetectsEvictedFirstBlock) {
    test_audit_detects_evicted_first_block();
}

TEST_F(LsrecIntegrityTest, RecoveryDoesNotPublishEmptyOutput) {
    test_recovery_does_not_publish_empty_output();
}

TEST_F(LsrecIntegrityTest, RecoveryRefusesAliasesAndExistingDestinations) {
    test_recovery_refuses_aliases_and_existing_destinations();
}

TEST_F(LsrecIntegrityTest, V3MetadataCrcAndV2Compatibility) {
    test_v3_metadata_crc_and_v2_compatibility();
}

TEST_F(LsrecIntegrityTest, TrailerStructureAndCrc) {
    test_trailer_structure_and_crc();
}

TEST_F(LsrecIntegrityTest, CompleteRecordingWithTrailer) {
    test_complete_recording_with_trailer();
}

TEST_F(LsrecIntegrityTest, InterruptedRecoverableAtBlockBoundary) {
    test_interrupted_recoverable_at_block_boundary();
}

TEST_F(LsrecIntegrityTest, CorruptedPayloadDetection) {
    test_corrupted_payload_detection();
}

TEST_F(LsrecIntegrityTest, TimestampInversionDetection) {
    test_timestamp_inversion_detection();
}

TEST_F(LsrecIntegrityTest, TruncatedBlockDetection) {
    test_truncated_block_detection();
}

TEST_F(LsrecIntegrityTest, V3IntegrityAcrossByteBoundaries) {
    test_v3_integrity_across_byte_boundaries();
}

TEST_F(LsrecIntegrityTest, V4IntegrityAcrossByteBoundaries) {
    test_v4_integrity_across_byte_boundaries();
}

TEST_F(LsrecIntegrityTest, V5IntegrityAcrossByteBoundaries) {
    test_v5_integrity_across_byte_boundaries();
}

TEST_F(LsrecIntegrityTest, RecoveryWithIntactFinalBlockAndTrailer) {
    test_recovery_with_intact_final_block_and_trailer();
}

TEST_F(LsrecIntegrityTest, RemovedBlocksDetection) {
    test_removed_blocks_detection();
}

TEST_F(LsrecIntegrityTest, LegacyV1FileGuarantees) {
    test_legacy_v1_file_guarantees();
}

TEST_F(LsrecIntegrityTest, UnsupportedVersionDetection) {
    test_unsupported_version_detection();
}

TEST_F(LsrecIntegrityTest, RecoveryConservesOriginAndProducesCompleteOutput) {
    test_recovery_conserves_origin_and_produces_complete_output();
}
