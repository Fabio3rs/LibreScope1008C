#include <gtest/gtest.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"
#include "support/temp_directory.hpp"
#include "vendor/json11/json11.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace hantek;
using namespace hantek::recording;

namespace {

constexpr int DEFAULT_FIXTURE_BATCH_POINTS = 200;
constexpr double FIXTURE_SAMPLE_RATE_HZ = 50'000.0;
constexpr int FIXTURE_DISK_RESERVE_BYTES = 1024;

core::SampleBatch make_batch(uint64_t seq, size_t points = DEFAULT_FIXTURE_BATCH_POINTS, uint8_t channel_mask = 0xFF) {
    constexpr double FIXTURE_BATCH_STEP_S = 0.01;
    constexpr unsigned long long FIXTURE_BATCH_STEP_NS = 10'000'000ULL;
    constexpr unsigned long long FIRST_HOST_TIMESTAMP_NS = 1'000'000'000ULL;
    constexpr double WAVE_PHASE_STEP_RAD = 0.05;
    constexpr int ADC_SEQUENCE_STEP_COUNTS = 100;
    constexpr int ADC_CODE_COUNT = 4096;
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * FIXTURE_BATCH_STEP_S;
    b.host_timestamp_ns = FIRST_HOST_TIMESTAMP_NS + seq * FIXTURE_BATCH_STEP_NS;
    b.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HostMonotonic;
    for (size_t ch = 0; ch < b.channels.size(); ++ch) {
        if (channel_mask & (1U << ch)) {
            b.channels[ch].resize(points);
            b.raw_channels[ch].resize(points);
            for (size_t i = 0; i < points; ++i) {
                b.channels[ch][i] = static_cast<float>(std::sin(i * WAVE_PHASE_STEP_RAD + seq));
                b.raw_channels[ch][i] = static_cast<core::RawSample>((seq * ADC_SEQUENCE_STEP_COUNTS + i) % ADC_CODE_COUNT);
            }
        }
    }
    return b;
}

} // namespace

TEST(CaptureRotationTest, RotationBySize) {
    constexpr int SEGMENT_LIMIT_BYTES = 8 * 1024;
    constexpr int FIXTURE_BLOCK_COUNT = 15;
    test::TempDirectory temp;
    const std::filesystem::path base = temp.path() / "test_rot_size.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = SEGMENT_LIMIT_BYTES;
    policy.min_disk_free_bytes = FIXTURE_DISK_RESERVE_BYTES;

    RotatingCaptureWriter writer;
    ASSERT_TRUE(writer.open(base, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy).has_value());
    EXPECT_EQ(writer.max_rotation_ns(), 0U);

    for (uint64_t i = 0; i < FIXTURE_BLOCK_COUNT; ++i) {
        ASSERT_TRUE(writer.write_batch(make_batch(i)).has_value());
    }

    ASSERT_TRUE(writer.close(ClosureReason::Normal).has_value());

    auto segs = writer.segments();
    EXPECT_GT(segs.size(), 1U);
    EXPECT_GT(writer.max_rotation_ns(), 0U);
    EXPECT_EQ(writer.total_blocks(), 15U);
    EXPECT_EQ(writer.total_samples_per_channel(), 15U * 200U);

    for (size_t i = 0; i + 1 < segs.size(); ++i) {
        EXPECT_EQ(segs[i].last_sequence + 1, segs[i + 1].first_sequence);
        EXPECT_GT(segs[i].file_size_bytes, 0U);
        EXPECT_TRUE(std::filesystem::exists(segs[i].file_path));
    }
}

TEST(CaptureRotationTest, RotationPreservesRawTransforms) {
    constexpr int PROBE_ATTENUATION = 10;
    test::TempDirectory temp;
    const auto base = temp.path() / "v4-rotated.lsrec";
    CaptureTransformExtension transforms{};
    transforms.channels[0].probe_attenuation = PROBE_ATTENUATION;
    transforms.channels[0].inverted = 1;
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    RotatingCaptureWriter writer;
    ASSERT_TRUE(writer.open(base, 50'000, 1, SampleStorageFormat::RawAdc12_Int16,
                            50'000, 0, CaptureCreation::Exclusive, {}, policy, transforms).has_value());
    for (uint64_t i = 0; i < 3; ++i) {
        ASSERT_TRUE(writer.write_batch(make_batch(i, 200, 1)).has_value());
    }
    ASSERT_TRUE(writer.close().has_value());
    const auto segments = writer.segments();
    ASSERT_EQ(segments.size(), 3U);
    for (const auto& segment : segments) {
        CaptureReader reader;
        ASSERT_TRUE(reader.open(segment.file_path).has_value());
        EXPECT_EQ(reader.header().version, CAPTURE_FORMAT_VERSION_5);
        ASSERT_TRUE(reader.segment_identity().has_value());
        EXPECT_EQ(reader.segment_identity()->index, segment.index);
        EXPECT_LT(
            std::abs(reader.raw_transform(0).raw_to_physical(2548) + 50.0F),
            1e-5F);
        EXPECT_EQ(reader.audit_integrity().status, CaptureIntegrityStatus::Complete);
    }
    IndexedCaptureReader indexed;
    ASSERT_TRUE(indexed.open_session(writer.manifest_path()).has_value());
    EXPECT_EQ(indexed.total_samples_per_channel(), 600U);

    std::ifstream input(writer.manifest_path());
    const std::string manifest_text((std::istreambuf_iterator<char>(input)), {});
    std::string error;
    auto manifest = json11::Json::parse(manifest_text, error).object_items();
    ASSERT_TRUE(error.empty());
    const auto across_rotation = indexed.read_window(195, 10);
    ASSERT_TRUE(across_rotation.has_value());
    EXPECT_EQ(across_rotation->sample_count(0), 10U);
    EXPECT_EQ(across_rotation->session_id, manifest.at("session_uuid").string_value());
    EXPECT_FALSE(across_rotation->is_sample_rate_valid());
    indexed.set_cache_memory_limit(0);
    const auto uncached = indexed.read_window(195, 10);
    ASSERT_TRUE(uncached.has_value());
    EXPECT_EQ(uncached->session_id, across_rotation->session_id);
    EXPECT_EQ(uncached->channels[0], across_rotation->channels[0]);

    const auto legacy = base.parent_path() / "legacy.manifest.json";
    manifest["manifest_version"] = 1;
    manifest.erase("session_uuid");
    {
        std::ofstream output(legacy);
        output << json11::Json(std::move(manifest)).dump();
        ASSERT_TRUE(output.good());
    }
    const auto opened = indexed.open_session(legacy);
    ASSERT_FALSE(opened.has_value());
    EXPECT_EQ(opened.error(), core::DeviceError::InvalidParameter);
    EXPECT_FALSE(indexed.is_open());
}

TEST(CaptureRotationTest, ManifestRejectsSegmentFromAnotherSession) {
    test::TempDirectory temp;
    const auto &directory = temp.path();
    const auto record = [&](const char* filename) {
        RotatingCaptureWriter writer;
        EXPECT_TRUE(writer.open(directory / filename, 50'000, 1).has_value());
        EXPECT_TRUE(writer.write_batch(make_batch(0, 200, 1)).has_value());
        EXPECT_TRUE(writer.close().has_value());
        std::ifstream input(writer.manifest_path());
        const std::string text((std::istreambuf_iterator<char>(input)), {});
        std::string error;
        auto manifest = json11::Json::parse(text, error).object_items();
        EXPECT_TRUE(error.empty());
        return manifest;
    };
    auto original = record("original.lsrec");
    auto other = record("other.lsrec");
    EXPECT_NE(original["session_uuid"], other["session_uuid"]);
    original["segments"] = other["segments"];
    const auto mixed = directory / "mixed.manifest.json";
    {
        std::ofstream output(mixed);
        output << json11::Json(std::move(original)).dump();
        ASSERT_TRUE(output.good());
    }
    IndexedCaptureReader indexed;
    const auto opened = indexed.open_session(mixed);
    ASSERT_FALSE(opened.has_value());
    EXPECT_EQ(opened.error(), core::DeviceError::InvalidParameter);
    EXPECT_FALSE(indexed.is_open());
}

TEST(CaptureRotationTest, RotationByDuration) {
    constexpr auto SEGMENT_DURATION = std::chrono::seconds(1);
    constexpr auto WAIT_PAST_SEGMENT_DURATION = std::chrono::milliseconds(1100);
    test::TempDirectory temp;
    const std::filesystem::path base = temp.path() / "test_rot_time.lsrec";

    RotationPolicy policy;
    policy.max_segment_duration = SEGMENT_DURATION;
    policy.min_disk_free_bytes = FIXTURE_DISK_RESERVE_BYTES;

    RotatingCaptureWriter writer;
    ASSERT_TRUE(writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy).has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(0, 100, 0x01)).has_value());
    std::this_thread::sleep_for(WAIT_PAST_SEGMENT_DURATION);
    ASSERT_TRUE(writer.write_batch(make_batch(1, 100, 0x01)).has_value());
    EXPECT_TRUE(writer.close(ClosureReason::Normal).has_value());

    auto segs = writer.segments();
    ASSERT_EQ(segs.size(), 2U);
    EXPECT_EQ(segs[0].total_blocks, 1U);
    EXPECT_EQ(segs[1].total_blocks, 1U);
    EXPECT_EQ(segs[0].last_sequence, 0U);
    EXPECT_EQ(segs[1].first_sequence, 1U);
}

TEST(CaptureRotationTest, ManifestGenerationAndValidation) {
    constexpr int SEGMENT_LIMIT_BYTES = 4 * 1024;
    constexpr int FIRST_SEQUENCE = 100;
    constexpr int SEQUENCE_END = 112;
    test::TempDirectory temp;
    const std::filesystem::path base = temp.path() / "test_manifest_session.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = SEGMENT_LIMIT_BYTES;
    policy.min_disk_free_bytes = FIXTURE_DISK_RESERVE_BYTES;

    RotatingCaptureWriter writer;
    ASSERT_TRUE(writer.open(base, FIXTURE_SAMPLE_RATE_HZ, 0x03, SampleStorageFormat::Float32_Volts,
                            FIXTURE_SAMPLE_RATE_HZ, FIRST_SEQUENCE, CaptureCreation::Replace, std::nullopt, policy).has_value());

    for (uint64_t i = FIRST_SEQUENCE; i < SEQUENCE_END; ++i) {
        auto batch = make_batch(i, DEFAULT_FIXTURE_BATCH_POINTS, 0x03);
        if (i == SEQUENCE_END - 1) {
            batch.host_timestamp_ns.reset();
            batch.timestamp_seconds = std::numeric_limits<double>::quiet_NaN();
        }
        ASSERT_TRUE(writer.write_batch(batch).has_value());
    }

    EXPECT_TRUE(writer.close(ClosureReason::Normal).has_value());

    const auto manifest_file = writer.manifest_path();
    ASSERT_TRUE(std::filesystem::exists(manifest_file));

    std::ifstream is(manifest_file);
    std::string json_text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    std::string err;
    auto json = json11::Json::parse(json_text, err);
    ASSERT_TRUE(err.empty());

    EXPECT_EQ(json["manifest_version"].int_value(), 2);
    EXPECT_EQ(json["session_uuid"].string_value().size(), 36U);
    EXPECT_EQ(json["total_blocks"].string_value(), "12");
    EXPECT_EQ(json["total_samples_per_channel"].string_value(), std::to_string(12 * 200));
    EXPECT_EQ(json["closure_reason"].string_value(), "Normal");

    auto segs_array = json["segments"].array_items();
    ASSERT_GE(segs_array.size(), 2U);

    for (size_t i = 0; i < segs_array.size(); ++i) {
        const auto& seg_json = segs_array[i];
        EXPECT_EQ(seg_json["index"].int_value(), static_cast<int>(i + 1));
        std::filesystem::path seg_path = seg_json["file_path"].string_value();
        ASSERT_TRUE(std::filesystem::exists(seg_path));
        CaptureReader reader;
        ASSERT_TRUE(reader.open(seg_path).has_value());
        ASSERT_TRUE(reader.segment_identity().has_value());
        EXPECT_EQ(format_session_uuid(reader.segment_identity()->session_uuid), json["session_uuid"].string_value());
        const auto first = reader.read_next_block();
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(first->host_timestamp_ns.has_value());
        EXPECT_EQ(first->session_id, json["session_uuid"].string_value());
        auto last_stamp = *first->host_timestamp_ns;
        for (;;) {
            const auto next = reader.read_next_block();
            if (!next) {
                EXPECT_EQ(next.error(), ReadError::EndOfFile);
                break;
            }
            ASSERT_TRUE(next->host_timestamp_ns.has_value());
            last_stamp = *next->host_timestamp_ns;
        }
        EXPECT_EQ(seg_json["start_timestamp_ns"].string_value(), std::to_string(*first->host_timestamp_ns));
        EXPECT_EQ(seg_json["end_timestamp_ns"].string_value(), std::to_string(last_stamp));

        const auto on_disk_size = std::filesystem::file_size(seg_path);
        EXPECT_EQ(std::to_string(on_disk_size), seg_json["file_size_bytes"].string_value());

        std::ifstream seg_is(seg_path, std::ios::binary);
        std::vector<uint8_t> seg_data((std::istreambuf_iterator<char>(seg_is)), std::istreambuf_iterator<char>());
        uint32_t calc_crc = Crc32::calculate(seg_data);

        std::ostringstream oss;
        constexpr int CRC32_HEX_DIGITS = 8;
        oss << "0x" << std::hex << std::setfill('0') << std::setw(CRC32_HEX_DIGITS) << calc_crc;
        EXPECT_EQ(oss.str(), seg_json["file_crc32"].string_value());
    }
}

TEST(CaptureRotationTest, LowDiskSpaceCleanStop) {
    constexpr int INITIAL_FREE_BYTES = 200 * 1024 * 1024;
    constexpr int MIN_FREE_BYTES = 100 * 1024 * 1024;
    constexpr int LOW_FREE_BYTES = 50 * 1024 * 1024;
    constexpr int FIXTURE_BLOCK_POINTS = 100;
    test::TempDirectory temp;
    const std::filesystem::path base = temp.path() / "test_disk_low.lsrec";

    uint64_t simulated_free_bytes = INITIAL_FREE_BYTES;
    RotationPolicy policy;
    policy.min_disk_free_bytes = MIN_FREE_BYTES;

    RotatingCaptureWriter writer;
    writer.set_disk_space_provider([&](const std::filesystem::path&) -> uint64_t {
        return simulated_free_bytes;
    });

    ASSERT_TRUE(writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy).has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(0, FIXTURE_BLOCK_POINTS, 0x01)).has_value());

    simulated_free_bytes = LOW_FREE_BYTES;
    auto w_res = writer.write_batch(make_batch(1, FIXTURE_BLOCK_POINTS, 0x01));
    ASSERT_FALSE(w_res.has_value());
    EXPECT_EQ(w_res.error(), core::DeviceError::DiskSpaceLow);
    EXPECT_FALSE(writer.is_open());

    auto segs = writer.segments();
    ASSERT_EQ(segs.size(), 1U);
    EXPECT_EQ(segs[0].closure_reason, ClosureReason::DiskSpaceLow);

    CaptureReader reader;
    ASSERT_TRUE(reader.open(segs[0].file_path).has_value());
    auto audit = reader.audit_integrity();
    EXPECT_EQ(audit.status, CaptureIntegrityStatus::Complete);
    EXPECT_EQ(audit.closure_reason, ClosureReason::DiskSpaceLow);
    EXPECT_TRUE(reader.has_completion_trailer());
    reader.close();

    std::ifstream is(writer.manifest_path());
    std::string json_text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    std::string err;
    auto json = json11::Json::parse(json_text, err);
    EXPECT_EQ(json["closure_reason"].string_value(), "DiskSpaceLow");
}

TEST(CaptureRotationTest, AdjacentSegmentsDataContinuity) {
    constexpr int SEGMENT_LIMIT_BYTES = 2 * 1024;
    test::TempDirectory temp;
    const std::filesystem::path base = temp.path() / "test_continuity.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = SEGMENT_LIMIT_BYTES;
    policy.min_disk_free_bytes = FIXTURE_DISK_RESERVE_BYTES;

    RotatingCaptureWriter writer;
    ASSERT_TRUE(writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy).has_value());

    constexpr uint64_t total_blocks = 20;
    for (uint64_t i = 0; i < total_blocks; ++i) {
        ASSERT_TRUE(writer.write_batch(make_batch(i, 100, 0x01)).has_value());
    }
    EXPECT_TRUE(writer.close(ClosureReason::Normal).has_value());

    auto segs = writer.segments();
    ASSERT_GE(segs.size(), 3U);

    uint64_t expected_seq = 0;
    uint64_t total_samples_verified = 0;

    for (const auto& seg : segs) {
        CaptureReader reader;
        ASSERT_TRUE(reader.open(seg.file_path).has_value());
        auto batches = reader.read_all_batches();
        ASSERT_TRUE(batches.has_value());
        for (const auto& b : *batches) {
            EXPECT_EQ(b.sequence_id, expected_seq);
            total_samples_verified += b.channels[0].size();
            ++expected_seq;
        }
        reader.close();
    }

    EXPECT_EQ(expected_seq, total_blocks);
    EXPECT_EQ(total_samples_verified, total_blocks * 100);
}

TEST(CaptureRotationTest, SessionManifestCheckpointsDoNotCollide) {
    constexpr int SAMPLE_RATE_HZ = 50'000;
    test::TempDirectory temp;
    const auto &directory = temp.path();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.min_disk_free_bytes = 0;
    RotatingCaptureWriter a, b;
    auto begin = [&](RotatingCaptureWriter& writer, const char* name) {
        return writer.open(directory / name, SAMPLE_RATE_HZ, 1, SampleStorageFormat::Float32_Volts, SAMPLE_RATE_HZ,
                           0, CaptureCreation::Exclusive, std::nullopt, policy);
    };
    auto manifest = [](const RotatingCaptureWriter& writer) {
        std::ifstream stream(writer.manifest_path(), std::ios::binary);
        const std::string data((std::istreambuf_iterator<char>(stream)), {});
        std::string error;
        const auto parsed = json11::Json::parse(data, error);
        EXPECT_TRUE(error.empty());
        return parsed;
    };
    ASSERT_TRUE(begin(a, "checkpoint_a.lsrec").has_value());
    ASSERT_TRUE(begin(b, "checkpoint_b.lsrec").has_value());
    EXPECT_NE(a.manifest_path(), b.manifest_path());
    ASSERT_TRUE(a.write_batch(make_batch(0, 4, 1)).has_value());
    ASSERT_TRUE(b.write_batch(make_batch(0, 4, 1)).has_value());
    ASSERT_TRUE(a.write_batch(make_batch(1, 4, 1)).has_value());
    const auto checkpoint = manifest(a);
    EXPECT_FALSE(checkpoint["final"].bool_value());
    EXPECT_EQ(checkpoint["total_blocks"].string_value(), "1");
    EXPECT_EQ(checkpoint["segments"].array_items().size(), 1U);
    ASSERT_TRUE(b.close().has_value());
    EXPECT_TRUE(manifest(b)["final"].bool_value());
    EXPECT_EQ(manifest(a), checkpoint);
    ASSERT_TRUE(a.close().has_value());
    EXPECT_TRUE(manifest(a)["final"].bool_value());
    EXPECT_EQ(manifest(a)["total_blocks"].string_value(), "2");

    RotatingCaptureWriter rejected;
    EXPECT_FALSE(begin(rejected, "checkpoint_a.lsrec").has_value());
    EXPECT_EQ(manifest(a)["total_blocks"].string_value(), "2");
}

#ifdef _WIN32
TEST(CaptureRotationTest, ManifestReplacementFailureKeepsCheckpoint) {
    test::TempDirectory temp;
    const auto &directory = temp.path();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.min_disk_free_bytes = 0;
    RotatingCaptureWriter writer;
    ASSERT_TRUE(writer.open(directory / "locked.lsrec", 50'000, 1,
                           SampleStorageFormat::Float32_Volts, 50'000,
                           0, CaptureCreation::Exclusive, std::nullopt, policy).has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(0, 4, 1)).has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(1, 4, 1)).has_value());
    const auto path = writer.manifest_path();
    const auto read_checkpoint = [&] {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const auto checkpoint = read_checkpoint();
    ASSERT_FALSE(checkpoint.empty());

    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(handle, INVALID_HANDLE_VALUE);
    const auto closed = writer.close();
    CloseHandle(handle);
    ASSERT_FALSE(closed.has_value());
    EXPECT_EQ(closed.error(), core::DeviceError::IoError);
    EXPECT_FALSE(writer.is_open());
    EXPECT_EQ(read_checkpoint(), checkpoint);

    for (const auto* name : {"locked_part0001.lsrec", "locked_part0002.lsrec"}) {
        CaptureReader reader;
        ASSERT_TRUE(reader.open(directory / name).has_value());
        EXPECT_EQ(reader.audit_integrity().status, CaptureIntegrityStatus::Complete);
    }
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        EXPECT_FALSE(entry.path().filename().string().starts_with(
            ".librescope-output-"));
    }
}
#endif

TEST(CaptureRotationTest, DiskReserveDuringSegmentSwitch) {
    constexpr int SAMPLE_RATE_HZ = 50'000;
    constexpr int MIN_FREE_BYTES = 100;
    constexpr unsigned INITIAL_FREE_BYTES = 200U;
    constexpr unsigned LOW_FREE_BYTES = 50U;
    constexpr int FIRST_LOW_SPACE_CHECK = 4;
    test::TempDirectory temp;
    const auto &directory = temp.path();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.min_disk_free_bytes = MIN_FREE_BYTES;
    RotatingCaptureWriter writer;
    unsigned checks = 0;
    writer.set_disk_space_provider(
        [&](const auto &) { return ++checks < FIRST_LOW_SPACE_CHECK ? INITIAL_FREE_BYTES : LOW_FREE_BYTES; });
    const auto open = [&](const char* name) {
        return writer.open(directory / name, SAMPLE_RATE_HZ, 1, SampleStorageFormat::Float32_Volts, SAMPLE_RATE_HZ,
                           0, CaptureCreation::Exclusive, std::nullopt, policy);
    };
    ASSERT_TRUE(open("reserve.lsrec").has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(0, 4, 1)).has_value());
    const auto stopped = writer.write_batch(make_batch(1, 4, 1));
    ASSERT_FALSE(stopped.has_value());
    EXPECT_EQ(stopped.error(), core::DeviceError::DiskSpaceLow);
    EXPECT_EQ(checks, 4U);
    EXPECT_FALSE(std::filesystem::exists(directory / "reserve_part0002.lsrec"));
    std::ifstream stream(writer.manifest_path(), std::ios::binary);
    const std::string data(std::istreambuf_iterator<char>(stream), {});
    std::string error;
    const auto manifest = json11::Json::parse(data, error);
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(manifest["final"].bool_value());
    EXPECT_EQ(manifest["closure_reason"].string_value(), "DiskSpaceLow");
    EXPECT_EQ(manifest["total_segments"].int_value(), 1);

    policy.min_disk_free_bytes = 0;
    ASSERT_TRUE(open("disabled.lsrec").has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(0, 4, 1)).has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(1, 4, 1)).has_value());
    EXPECT_TRUE(writer.close().has_value());
    EXPECT_EQ(checks, 4U);

    policy.min_disk_free_bytes = MIN_FREE_BYTES;
    bool probe_failed = false;
    writer.set_disk_space_provider(
        [&](const auto &) -> std::optional<uint64_t> {
            if (probe_failed) {
                return std::nullopt;
            }
            return static_cast<int>(INITIAL_FREE_BYTES);
        });
    ASSERT_TRUE(open("probe-failure.lsrec").has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(0, 4, 1)).has_value());
    probe_failed = true;
    const auto failed = writer.write_batch(make_batch(1, 4, 1));
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error(), core::DeviceError::IoError);
    EXPECT_FALSE(writer.is_open());
    ASSERT_EQ(writer.segments().size(), 1U);
    EXPECT_EQ(writer.segments().front().closure_reason, ClosureReason::IoError);
}

TEST(CaptureRotationTest, RotationCountsAcquisitionErrorAsOneGap) {
    test::TempDirectory temp;
    const auto &directory = temp.path();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    RotatingCaptureWriter writer;
    ASSERT_TRUE(writer.open(directory / "rotation-acquisition-gap.lsrec", 50'000, 1,
                            SampleStorageFormat::Float32_Volts, 50'000,
                            0, CaptureCreation::Exclusive, std::nullopt, policy).has_value());
    ASSERT_TRUE(writer.write_batch(make_batch(0, 4, 1), Flag_BufferOverrun).has_value());
    auto marked = make_batch(1, 4, 1);
    marked.has_discontinuity = true;
    ASSERT_TRUE(writer.write_batch(marked, Flag_HardwareError).has_value());
    ASSERT_TRUE(writer.close(ClosureReason::Normal).has_value());
    EXPECT_EQ(writer.telemetry().gap_count(), 2U);
    const auto segments = writer.segments();
    ASSERT_EQ(segments.size(), 2U);
    IndexedCaptureReader indexed;
    ASSERT_TRUE(indexed.open_session(writer.manifest_path()).has_value());
    for (size_t i = 0; i < segments.size(); ++i) {
        EXPECT_EQ(segments[i].gaps, 1U);
        CaptureReader reader;
        ASSERT_TRUE(reader.open(segments[i].file_path).has_value());
        const auto batch = reader.read_next_block();
        ASSERT_TRUE(batch.has_value());
        EXPECT_TRUE(batch->has_gap_before());
        EXPECT_EQ(batch->sample_count(0), 4U);
        const auto indexed_batch = indexed.read_block(i);
        ASSERT_TRUE(indexed_batch.has_value());
        EXPECT_TRUE(indexed_batch->has_gap_before());
        EXPECT_EQ(indexed_batch->channels[0], batch->channels[0]);
        const auto report = reader.audit_integrity();
        EXPECT_EQ(report.status, CaptureIntegrityStatus::RecordedGaps);
        EXPECT_EQ(report.gaps_detected, 1U);
        EXPECT_EQ(report.trailer_overruns, (i == 0 ? 1U : 0U));
    }
}

TEST(CaptureRotationTest, BackgroundSegmentSyncKeepsManifestOrderAndReportsFailure) {
    constexpr int SEGMENT_LIMIT_BYTES = 8 * 1024;
    constexpr int BLOCKS_BEFORE_MOVE = 8;
    constexpr int FIXTURE_BLOCK_COUNT = 15;
    constexpr int MAX_WRITES_AWAITING_FAILURE = 400;
    constexpr auto CHECKPOINT_FAILURE_RETRY_INTERVAL = std::chrono::milliseconds(5);
    constexpr auto SEGMENT_SYNC_FAILURE_RETRY_INTERVAL = std::chrono::milliseconds(2);
    const auto read_manifest = [](const std::filesystem::path& p) {
        std::ifstream is(p);
        std::stringstream ss;
        ss << is.rdbuf();
        std::string err;
        return json11::Json::parse(ss.str(), err);
    };
    RotationPolicy policy;
    policy.max_segment_bytes = SEGMENT_LIMIT_BYTES;
    policy.min_disk_free_bytes = FIXTURE_DISK_RESERVE_BYTES;
    policy.sync_segments = true;

    for (const bool background : {true, false}) {
        test::TempDirectory temp;
        const auto base = temp.path() / "bg_sync.lsrec";
        policy.background_sync = background;
        RotatingCaptureWriter writer;
        ASSERT_TRUE(writer.open(base, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0, 0,
                                CaptureCreation::Exclusive, std::nullopt, policy).has_value());
        for (uint64_t i = 0; i < BLOCKS_BEFORE_MOVE; ++i) {
            ASSERT_TRUE(writer.write_batch(make_batch(i)).has_value());
        }
        // The writer may be moved mid-session; queued syncs do not refer to it.
        RotatingCaptureWriter moved = std::move(writer);
        for (uint64_t i = BLOCKS_BEFORE_MOVE; i < FIXTURE_BLOCK_COUNT; ++i) {
            ASSERT_TRUE(moved.write_batch(make_batch(i)).has_value());
        }
        EXPECT_EQ(moved.max_segment_sync_ns() > 0, background);
        ASSERT_TRUE(moved.close(ClosureReason::Normal).has_value());

        const auto segs = moved.segments();
        ASSERT_GT(segs.size(), 2U);
        const auto manifest = read_manifest(moved.manifest_path());
        EXPECT_TRUE(manifest["final"].bool_value());
        EXPECT_EQ(manifest["total_segments"].int_value(), static_cast<int>(segs.size()));
        EXPECT_EQ(manifest["total_blocks"].string_value(), "15");
        for (const auto& seg : segs) {
            CaptureReader reader;
            ASSERT_TRUE(reader.open(seg.file_path).has_value());
            EXPECT_EQ(reader.audit_integrity().status, CaptureIntegrityStatus::Complete);
        }
    }

    // A checkpoint that cannot be published surfaces on a later write and on close.
    {
        test::TempDirectory temp;
        const auto base = temp.path() / "bg_fail.lsrec";
        policy.background_sync = true;
        RotatingCaptureWriter writer;
        ASSERT_TRUE(writer.open(base, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0, 0,
                                CaptureCreation::Exclusive, std::nullopt, policy).has_value());
        std::filesystem::create_directory(writer.manifest_path()); // Blocks the exclusive publish.
        bool failed = false;
        for (uint64_t i = 0; i < MAX_WRITES_AWAITING_FAILURE && !failed; ++i) {
            failed = !writer.write_batch(make_batch(i)).has_value();
            if (!failed) {
                std::this_thread::sleep_for(CHECKPOINT_FAILURE_RETRY_INTERVAL);
            }
        }
        EXPECT_TRUE(failed);
        EXPECT_FALSE(writer.close(ClosureReason::Normal).has_value());
    }

    // A file that appears at the manifest path after open() is not the session's:
    // the exclusive checkpoint publish fails, and close() must not replace it
    // either, even though a checkpoint had already been queued.
    {
        test::TempDirectory temp;
        const auto base = temp.path() / "bg_fail_on_close.lsrec";
        policy.background_sync = true;
        RotatingCaptureWriter writer;
        ASSERT_TRUE(writer.open(base, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0, 0,
                                CaptureCreation::Exclusive, std::nullopt, policy).has_value());
        std::ofstream(writer.manifest_path()) << "{\"foreign\":true}";
        for (uint64_t i = 0; i < 3; ++i) {
            ASSERT_TRUE(writer.write_batch(make_batch(i)).has_value());
        }
        ASSERT_GE(writer.segments().size(), 1U)
            << "the third batch must have rotated a segment";
        EXPECT_FALSE(writer.close(ClosureReason::Normal).has_value());
        const auto manifest = read_manifest(writer.manifest_path());
        EXPECT_TRUE(manifest["foreign"].bool_value()) << "the foreign file was replaced";
    }

    // A segment sync that fails after an earlier one succeeded: the manifest
    // published on close lists only the confirmed prefix in "segments" and
    // names the rest in "unconfirmed_segments". It replaces the session's own
    // earlier checkpoint, which the worker did publish.
    {
        test::TempDirectory temp;
        const auto base = temp.path() / "bg_partial.lsrec";
        policy.background_sync = true;
        RotatingCaptureWriter writer;
        writer.set_background_sync_function([](const std::filesystem::path& path) {
            return path.filename().string().find("_part0002") == std::string::npos;
        });
        ASSERT_TRUE(writer.open(base, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0, 0,
                                CaptureCreation::Exclusive, std::nullopt, policy).has_value());
        bool failed = false;
        for (uint64_t i = 0; i < MAX_WRITES_AWAITING_FAILURE && !failed; ++i) {
            failed = !writer.write_batch(make_batch(i)).has_value();
            if (!failed) {
                std::this_thread::sleep_for(SEGMENT_SYNC_FAILURE_RETRY_INTERVAL);
            }
        }
        ASSERT_TRUE(failed);
        EXPECT_FALSE(writer.close(ClosureReason::Normal).has_value());
        const auto segs = writer.segments();
        ASSERT_GE(segs.size(), 3U);

        const auto manifest = read_manifest(writer.manifest_path());
        EXPECT_FALSE(manifest["final"].bool_value());
        EXPECT_EQ(manifest["closure_reason"].string_value(), to_string(ClosureReason::IoError));
        const auto& listed = manifest["segments"].array_items();
        ASSERT_EQ(listed.size(), 1U);
        EXPECT_EQ(listed[0]["index"].int_value(), 1);
        EXPECT_EQ(manifest["total_segments"].int_value(), 1);
        EXPECT_EQ(manifest["total_blocks"].string_value(), std::to_string(segs[0].total_blocks));
        const auto& unconfirmed = manifest["unconfirmed_segments"].array_items();
        ASSERT_EQ(unconfirmed.size(), segs.size() - 1);
        EXPECT_EQ(unconfirmed[0]["index"].int_value(), 2);
        EXPECT_EQ(manifest["trailing_omitted_segments"].int_value(), static_cast<int>(segs.size() - 1));

        // The reader accepts it and ends the session at a terminal gap.
        IndexedCaptureReader reader;
        ASSERT_TRUE(reader.open_session(writer.manifest_path()).has_value());
        EXPECT_EQ(reader.total_blocks(), segs[0].total_blocks);
        EXPECT_TRUE(reader.has_terminal_gap_at_end());
    }
}

TEST(CaptureRotationTest, PublishedCheckpointCanBeReplacedAfterDirectorySyncFailure) {
    test::TempDirectory temp;
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.sync_segments = true;
    policy.background_sync = true;
    unsigned directory_syncs = 0;
    RotatingCaptureWriter writer;
    writer.set_manifest_directory_sync_function([&](const std::filesystem::path&) {
        return ++directory_syncs > 1;
    });
    ASSERT_TRUE(writer.open(temp.path() / "directory_sync_failure.lsrec", 50'000.0, 0xFF,
                            SampleStorageFormat::Float32_Volts, 50'000.0, 0,
                            CaptureCreation::Exclusive, std::nullopt, policy));
    ASSERT_TRUE(writer.write_batch(make_batch(0)));
    ASSERT_TRUE(writer.write_batch(make_batch(1)));
    const auto closed = writer.close();
    ASSERT_FALSE(closed);
    EXPECT_EQ(closed.error(), core::DeviceError::IoError);
    EXPECT_EQ(directory_syncs, 2U);

    std::ifstream file(writer.manifest_path());
    ASSERT_TRUE(file);
    std::stringstream bytes;
    bytes << file.rdbuf();
    std::string error;
    const auto manifest = json11::Json::parse(bytes.str(), error);
    ASSERT_TRUE(error.empty()) << error;
    EXPECT_FALSE(manifest["final"].bool_value());
    EXPECT_EQ(manifest["closure_reason"].string_value(), to_string(ClosureReason::IoError));
    EXPECT_EQ(manifest["total_blocks"].string_value(), "1");
    EXPECT_EQ(manifest["segments"].array_items().size(), 1U);
    EXPECT_EQ(manifest["unconfirmed_segments"].array_items().size(), 1U);
}

TEST(CaptureRotationTest, FinalManifestRemainsVisibleAfterDirectorySyncFailure) {
    test::TempDirectory temp;
    RotationPolicy policy;
    policy.sync_segments = true;
    policy.background_sync = false;
    bool manifest_visible_at_sync = false;
    RotatingCaptureWriter writer;
    writer.set_manifest_directory_sync_function([&](const std::filesystem::path& path) {
        manifest_visible_at_sync = std::filesystem::is_regular_file(path);
        return false;
    });
    ASSERT_TRUE(writer.open(temp.path() / "final_sync_failure.lsrec", 50'000.0, 0xFF,
                            SampleStorageFormat::Float32_Volts, 50'000.0, 0,
                            CaptureCreation::Exclusive, std::nullopt, policy));
    ASSERT_TRUE(writer.write_batch(make_batch(0)));
    const auto closed = writer.close();
    ASSERT_FALSE(closed);
    EXPECT_EQ(closed.error(), core::DeviceError::IoError);
    EXPECT_FALSE(writer.is_open());
    EXPECT_TRUE(manifest_visible_at_sync);

    std::ifstream file(writer.manifest_path());
    ASSERT_TRUE(file);
    std::stringstream bytes;
    bytes << file.rdbuf();
    std::string error;
    const auto manifest = json11::Json::parse(bytes.str(), error);
    ASSERT_TRUE(error.empty()) << error;
    EXPECT_TRUE(manifest["final"].bool_value());
    EXPECT_EQ(manifest["closure_reason"].string_value(), to_string(ClosureReason::Normal));
    EXPECT_EQ(manifest["total_blocks"].string_value(), "1");
}

TEST(CaptureRotationTest, FirstBackgroundSyncFailureOpensAsEmptySessionWithTerminalGap) {
    test::TempDirectory temp;
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.sync_segments = true;
    policy.background_sync = true;
    RotatingCaptureWriter writer;
    writer.set_background_sync_function([](const std::filesystem::path&) { return false; });
    ASSERT_TRUE(writer.open(temp.path() / "failed_sync.lsrec", 50'000.0, 0xFF,
                            SampleStorageFormat::Float32_Volts, 50'000.0, 0,
                            CaptureCreation::Exclusive, std::nullopt, policy));
    ASSERT_TRUE(writer.write_batch(make_batch(0)));
    ASSERT_TRUE(writer.write_batch(make_batch(1)));
    const auto closed = writer.close();
    ASSERT_FALSE(closed);
    EXPECT_EQ(closed.error(), core::DeviceError::IoError);
    const auto segments = writer.segments();
    ASSERT_EQ(segments.size(), 2U);

    IndexedCaptureReader reader;
    ASSERT_TRUE(reader.open_session(writer.manifest_path()));
    EXPECT_TRUE(reader.is_open());
    EXPECT_EQ(reader.total_blocks(), 0U);
    EXPECT_EQ(reader.total_samples_per_channel(), 0U);
    EXPECT_TRUE(reader.has_terminal_gap_at_end());
    EXPECT_EQ(reader.terminal_gap_offsets(), (std::vector<uint64_t>{0}));

    IndexedCaptureReader moved(std::move(reader));
    // NOLINTNEXTLINE(bugprone-use-after-move): moving clears the source reader's gap state.
    EXPECT_FALSE(reader.has_terminal_gap_at_end());
    EXPECT_TRUE(moved.has_terminal_gap_at_end());
    reader = std::move(moved);
    // NOLINTNEXTLINE(bugprone-use-after-move): move assignment also clears the source gap state.
    EXPECT_FALSE(moved.has_terminal_gap_at_end());
    EXPECT_TRUE(reader.has_terminal_gap_at_end());

    // The files remain available for separate recovery. Opening one resets the
    // manifest gap state.
    ASSERT_TRUE(reader.open_file(segments.front().file_path));
    EXPECT_EQ(reader.total_blocks(), 1U);
    EXPECT_FALSE(reader.has_terminal_gap_at_end());
    EXPECT_TRUE(reader.terminal_gap_offsets().empty());

    const auto invalid = temp.path() / "invalid.manifest.json";
    std::ofstream(invalid) << R"({"manifest_version":2,"session_uuid":"00000000-0000-0000-0000-000000000000","segments":[],"final":true,"trailing_omitted_segments":2})";
    EXPECT_FALSE(reader.open_session(invalid));
    EXPECT_FALSE(reader.is_open());
}

TEST(CaptureRotationTest, MoveAssignmentClosesOpenDestinationAndContinuesSource) {
    test::TempDirectory temp;
    RotatingCaptureWriter destination;
    RotatingCaptureWriter source;
    ASSERT_TRUE(destination.open(temp.path() / "destination.lsrec", 50'000.0, 0xFF));
    ASSERT_TRUE(source.open(temp.path() / "source.lsrec", 50'000.0, 0xFF));
    const auto destination_manifest = destination.manifest_path();
    const auto source_manifest = source.manifest_path();
    ASSERT_TRUE(destination.write_batch(make_batch(0)));
    ASSERT_TRUE(source.write_batch(make_batch(0)));

    destination = std::move(source);
    // NOLINTNEXTLINE(bugprone-use-after-move): moving leaves the source writer closed.
    EXPECT_FALSE(source.is_open());
    EXPECT_EQ(destination.manifest_path(), source_manifest);
    ASSERT_TRUE(destination.write_batch(make_batch(1)));
    ASSERT_TRUE(destination.close());

    IndexedCaptureReader reader;
    ASSERT_TRUE(reader.open_session(destination_manifest));
    EXPECT_EQ(reader.total_blocks(), 1U);
    ASSERT_TRUE(reader.open_session(source_manifest));
    EXPECT_EQ(reader.total_blocks(), 2U);
}
