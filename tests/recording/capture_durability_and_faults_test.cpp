#include <gtest/gtest.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "support/temp_directory.hpp"

using namespace hantek;
using namespace hantek::recording;

namespace {

constexpr double FIXTURE_SAMPLE_RATE_HZ = 50'000.0;
constexpr int FIXTURE_CHANNEL_COUNT = 8;
constexpr int FIXTURE_SAMPLES_PER_CHANNEL = 100;
constexpr int FIXTURE_CHANNEL_MASK = 0xFF;
// The fixture offsets use the documented disk layout independently of the
// reader and writer types: a 64-byte file header and 36 + 8 * 100 * 4 bytes per block.
constexpr int FILE_HEADER_BYTES = 64;
constexpr int FIXTURE_BLOCK_BYTES = 3236;

std::vector<uint8_t> read_file_bytes(const std::filesystem::path& path) {
    std::ifstream is(path, std::ios::binary);
    EXPECT_TRUE(is.good());
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

void write_file_bytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(os.good());
    os.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

core::SampleBatch make_batch(uint64_t seq, size_t points = FIXTURE_SAMPLES_PER_CHANNEL) {
    constexpr double BLOCK_SPACING_S = 0.02;
    constexpr auto FIRST_HOST_TIMESTAMP_NS = 1'000'000'000ULL;
    constexpr auto HOST_BLOCK_SPACING_NS = 20'000'000ULL;
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * BLOCK_SPACING_S;
    b.host_timestamp_ns = FIRST_HOST_TIMESTAMP_NS + seq * HOST_BLOCK_SPACING_NS;
    b.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HostMonotonic;
    for (size_t ch = 0; ch < FIXTURE_CHANNEL_COUNT; ++ch) {
        b.channels[ch].resize(points);
        for (size_t i = 0; i < points; ++i) {
            b.channels[ch][i] = static_cast<float>(std::sin(i * 0.1 + seq));
        }
    }
    return b;
}

void create_test_file(const std::filesystem::path& path, uint64_t block_count, bool trailer = true) {
    CaptureWriter writer;
    ASSERT_TRUE(writer.open(path, FIXTURE_SAMPLE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                            SampleStorageFormat::Float32_Volts, FIXTURE_SAMPLE_RATE_HZ).has_value());
    if (trailer) {
        writer.enable_completion_trailer(true);
    }

    for (uint64_t i = 0; i < block_count; ++i) {
        ASSERT_TRUE(writer.write_batch(make_batch(i)).has_value());
    }
    ASSERT_TRUE(writer.close(false, ClosureReason::Normal, trailer ? std::optional(true) : std::optional(false)).has_value());
}

} // namespace

TEST(CaptureDurabilityAndFaultsTest, FaultTruncationMidBlockHeader) {
    // This historical case removes bytes from the end of the final payload.
    constexpr int MISSING_PAYLOAD_TAIL_BYTES = 15;
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_trunc_hdr_orig.lsrec";
    const auto recovered = temp.path() / "fault_trunc_hdr_rec.lsrec";

    create_test_file(original, 5, false);
    auto bytes = read_file_bytes(original);
    bytes.resize(bytes.size() - MISSING_PAYLOAD_TAIL_BYTES);
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_TRUE(rec_res->success);
    EXPECT_EQ(rec_res->valid_blocks_recovered, 4U);

    CaptureReader reader;
    ASSERT_TRUE(reader.open(recovered).has_value());
    const auto verified = reader.verify_remaining();
    ASSERT_FALSE(verified.has_value());
    EXPECT_EQ(verified.error(), ReadError::SequenceGap);
    EXPECT_EQ(reader.valid_blocks_read(), 4U);
    reader.close();
}

TEST(CaptureDurabilityAndFaultsTest, FaultTruncationMidPayload) {
    constexpr int MISSING_PAYLOAD_TAIL_BYTES = 500;
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_trunc_payload_orig.lsrec";
    const auto recovered = temp.path() / "fault_trunc_payload_rec.lsrec";

    create_test_file(original, 6, false);
    auto bytes = read_file_bytes(original);
    bytes.resize(bytes.size() - MISSING_PAYLOAD_TAIL_BYTES);
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_TRUE(rec_res->success);
    EXPECT_EQ(rec_res->valid_blocks_recovered, 5U);
    EXPECT_EQ(rec_res->gaps_detected, 1U);
    EXPECT_EQ(read_file_bytes(original), bytes);

    CaptureReader buffered(CaptureReader::sequential_buffer_bytes);
    ASSERT_TRUE(buffered.open(recovered).has_value());
    CaptureReader moved(std::move(buffered));
    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    reader = std::move(moved);
    const auto audit = reader.audit_integrity();
    EXPECT_EQ(audit.status, CaptureIntegrityStatus::RecordedGaps);
    EXPECT_TRUE(audit.has_terminal_gap);
    EXPECT_FALSE(audit.has_completion_trailer);
    EXPECT_FALSE(audit.is_truncated);
    EXPECT_EQ(audit.total_blocks_found, 5U);
    EXPECT_EQ(audit.gaps_detected, 1U);
    reader.close();
}

TEST(CaptureDurabilityAndFaultsTest, FaultTruncationExactBlockBoundary) {
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_exact_boundary_orig.lsrec";
    const auto recovered = temp.path() / "fault_exact_boundary_rec.lsrec";

    create_test_file(original, 7, false);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_EQ(rec_res->valid_blocks_recovered, 7U);
    EXPECT_EQ(rec_res->original_status, CaptureIntegrityStatus::InterruptedRecoverable);

    CaptureReader reader;
    ASSERT_TRUE(reader.open(recovered).has_value());
    auto audit = reader.audit_integrity();
    EXPECT_EQ(audit.status, CaptureIntegrityStatus::Complete);
    EXPECT_EQ(audit.closure_reason, ClosureReason::Recovered);
    reader.close();
}

TEST(CaptureDurabilityAndFaultsTest, FaultSingleBitFlipInPayload) {
    constexpr int CORRUPTED_BLOCK_INDEX = 2;
    constexpr int FLIP_OFFSET_IN_BLOCK_BYTES = 100;
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_bitflip_orig.lsrec";
    const auto recovered = temp.path() / "fault_bitflip_rec.lsrec";

    create_test_file(original, 8, true);
    auto bytes = read_file_bytes(original);

    const size_t flip_pos = FILE_HEADER_BYTES + FIXTURE_BLOCK_BYTES * CORRUPTED_BLOCK_INDEX +
        FLIP_OFFSET_IN_BLOCK_BYTES;
    ASSERT_LT(flip_pos, bytes.size());
    bytes[flip_pos] ^= 0x01;
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_EQ(rec_res->valid_blocks_recovered, 7U);
    EXPECT_GE(rec_res->corrupted_blocks_discarded, 1U);
    EXPECT_GE(rec_res->gaps_detected, 1U);
}

TEST(CaptureDurabilityAndFaultsTest, FaultCorruptedSyncMarker) {
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_sync_orig.lsrec";
    const auto recovered = temp.path() / "fault_sync_rec.lsrec";

    create_test_file(original, 5, true);
    auto bytes = read_file_bytes(original);

    const size_t sync_pos = FILE_HEADER_BYTES + FIXTURE_BLOCK_BYTES;
    bytes[sync_pos] = 0x00;
    bytes[sync_pos + 1] = 0x00;
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_TRUE(rec_res->success);
    EXPECT_GE(rec_res->valid_blocks_recovered, 1U);
}

TEST(CaptureDurabilityAndFaultsTest, FaultCorruptedCompletionTrailer) {
    constexpr int CORRUPTED_TRAILER_TAIL_BYTES = 20;
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_trailer_orig.lsrec";
    const auto recovered = temp.path() / "fault_trailer_rec.lsrec";

    create_test_file(original, 6, true);
    auto bytes = read_file_bytes(original);
    for (size_t i = bytes.size() - CORRUPTED_TRAILER_TAIL_BYTES; i < bytes.size(); ++i) {
        bytes[i] ^= 0xAA;
    }
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_EQ(rec_res->valid_blocks_recovered, 6U);

    CaptureReader reader;
    ASSERT_TRUE(reader.open(recovered).has_value());
    const auto verified = reader.verify_remaining();
    ASSERT_FALSE(verified.has_value());
    EXPECT_EQ(verified.error(), ReadError::SequenceGap);
    EXPECT_EQ(reader.valid_blocks_read(), rec_res->valid_blocks_recovered);
    reader.close();
}

TEST(CaptureDurabilityAndFaultsTest, FaultMultipleCorruptedBlocksInterleaved) {
    constexpr int BLOCK_CRC_OFFSET_BYTES = 32;
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_interleaved_orig.lsrec";
    const auto recovered = temp.path() / "fault_interleaved_rec.lsrec";

    create_test_file(original, 10, false);
    auto bytes = read_file_bytes(original);

    for (const int block_index : {0, 1, 4}) {
        bytes[FILE_HEADER_BYTES + FIXTURE_BLOCK_BYTES * block_index + BLOCK_CRC_OFFSET_BYTES] ^= 0xFF;
    }
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_EQ(rec_res->valid_blocks_recovered, 7U);
    EXPECT_GE(rec_res->corrupted_blocks_discarded, 3U);
    EXPECT_EQ(rec_res->gaps_detected, 2U);
    EXPECT_EQ(read_file_bytes(original), bytes);

    CaptureReader reader;
    ASSERT_TRUE(reader.open(recovered).has_value());
    for (const uint64_t sequence : {2, 3, 5, 6, 7, 8, 9}) {
        const auto block = reader.read_next_block();
        ASSERT_TRUE(block.has_value());
        EXPECT_EQ(block->sequence_id, sequence);
        EXPECT_EQ(block->has_discontinuity, (sequence == 2 || sequence == 5));
    }
    const auto end = reader.read_next_block();
    ASSERT_FALSE(end.has_value());
    EXPECT_EQ(end.error(), ReadError::EndOfFile);
    reader.close();
}

TEST(CaptureDurabilityAndFaultsTest, FaultTimestampJitterAndTimeReversal) {
    constexpr int CORRUPTED_BLOCK_INDEX = 2;
    constexpr int HOST_TIMESTAMP_OFFSET_BYTES = 12;
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_time_reversal_orig.lsrec";
    const auto recovered = temp.path() / "fault_time_reversal_rec.lsrec";

    create_test_file(original, 5, true);
    auto bytes = read_file_bytes(original);

    const size_t ts_pos = FILE_HEADER_BYTES + FIXTURE_BLOCK_BYTES * CORRUPTED_BLOCK_INDEX +
        HOST_TIMESTAMP_OFFSET_BYTES;
    std::memset(&bytes[ts_pos], 0, sizeof(uint64_t));
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_GT(rec_res->valid_blocks_recovered, 0U);
}

TEST(CaptureDurabilityAndFaultsTest, DurabilityPostFlushResilience) {
    test::TempDirectory temp;
    const auto crash_file = temp.path() / "durability_crash.lsrec";

    {
        CaptureWriter writer;
        ASSERT_TRUE(writer.open(crash_file, FIXTURE_SAMPLE_RATE_HZ, FIXTURE_CHANNEL_MASK,
                                SampleStorageFormat::Float32_Volts, FIXTURE_SAMPLE_RATE_HZ).has_value());
        for (uint64_t i = 0; i < 4; ++i) {
            ASSERT_TRUE(writer.write_batch(make_batch(i)).has_value());
        }
        ASSERT_TRUE(writer.flush().has_value());
    }

    CaptureReader reader;
    ASSERT_TRUE(reader.open(crash_file).has_value());
    auto audit = reader.audit_integrity();
    EXPECT_EQ(audit.status, CaptureIntegrityStatus::InterruptedRecoverable);

    ASSERT_TRUE(reader.open(crash_file).has_value());
    auto batches = reader.read_all_batches();
    ASSERT_TRUE(batches.has_value());
    ASSERT_EQ(batches->size(), 4U);
    for (uint64_t i = 0; i < 4; ++i) {
        EXPECT_EQ((*batches)[i].sequence_id, i);
    }
    reader.close();
}

TEST(CaptureDurabilityAndFaultsTest, FaultTruncatedFileHeader) {
    test::TempDirectory temp;
    const auto original = temp.path() / "fault_short_hdr.lsrec";
    const auto recovered = temp.path() / "fault_short_rec.lsrec";

    std::vector<uint8_t> short_bytes = {'L', 'S', 'R', 'E', 'C', '0', '2', 0};
    write_file_bytes(original, short_bytes);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    EXPECT_FALSE(rec_res->success);
    EXPECT_EQ(rec_res->original_status, CaptureIntegrityStatus::Corrupted);
}

TEST(CaptureDurabilityAndFaultsTest, RecoveryCliDiagnostics) {
    test::TempDirectory temp;
    const auto original = temp.path() / "diag_orig.lsrec";
    const auto recovered = temp.path() / "diag_rec.lsrec";

    create_test_file(original, 10, true);

    auto rec_res = recover_capture(original, recovered);
    ASSERT_TRUE(rec_res.has_value());
    const auto& rep = *rec_res;

    EXPECT_TRUE(rep.success);
    EXPECT_EQ(rep.valid_blocks_recovered, 10U);
    EXPECT_EQ(rep.total_samples_per_channel, 10U * 100U);
    EXPECT_GT(rep.start_timestamp_ns, 0U);
    EXPECT_GE(rep.end_timestamp_ns, rep.start_timestamp_ns);
    EXPECT_GT(rep.time_span_seconds, 0.0);
}
