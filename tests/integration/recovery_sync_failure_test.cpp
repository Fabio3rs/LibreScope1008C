#include <gtest/gtest.h>

#if defined(__linux__) && defined(LIBRESCOPE_TEST_RECOVERY_FAULT_PATH)

#include "hantek/recording/capture_format.hpp"
#include "support/process_runner.hpp"
#include "support/temp_directory.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> make_single_block_lsrec() {
    hantek::recording::CaptureFileHeader hdr{};
    hdr.magic = {'L', 'S', 'R', 'E', 'C', '0', '3', '\0'};
    hdr.version = 3;
    hdr.header_size = sizeof(hdr);
    hdr.start_timestamp_ns = 1'000'000'000ULL;
    hdr.sample_rate_hz = 100'000.0;
    hdr.active_channels_mask = 1;
    hdr.sample_format = 0;
    hdr.channel_count = 1;
    hdr.reserved_flags = 3;
    hdr.channel_rate_hz = 100'000.0;
    hdr.header_crc32 = hantek::recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&hdr), 60});

    std::vector<float> samples = {0.0f, -1.5f, 2.0f, 0.0f};
    std::vector<uint8_t> payload(samples.size() * sizeof(float));
    std::memcpy(payload.data(), samples.data(), payload.size());

    hantek::recording::BlockHeader blk{};
    blk.sync_marker = hantek::recording::BLOCK_SYNC_MARKER;
    blk.seq_id = 0;
    blk.timestamp_ns = 1'000'000'000ULL;
    blk.points_per_channel = 4;
    blk.payload_bytes = static_cast<uint32_t>(payload.size());
    blk.channel_mask = 1;
    const uint32_t c1 = hantek::recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&blk), 32});
    blk.block_crc32 = hantek::recording::Crc32::calculate(payload, ~c1);

    std::vector<uint8_t> out;
    auto append = [&](const void* ptr, std::size_t n) {
        const auto* p = static_cast<const uint8_t*>(ptr);
        out.insert(out.end(), p, p + n);
    };
    append(&hdr, sizeof(hdr));
    append(&blk, sizeof(blk));
    append(payload.data(), payload.size());
    return out;
}

TEST(RecoverySyncFailureTest, SyncFailureDoesNotCorruptSourceOrLeaveStaging) {
    test::TempDirectory tmp("recovery_sync_fault");
    const auto source = tmp.path() / "source.lsrec";
    const auto contents = make_single_block_lsrec();
    {
        std::ofstream os(source, std::ios::binary);
        os.write(reinterpret_cast<const char*>(contents.data()), static_cast<std::streamsize>(contents.size()));
    }

    for (const std::string mode : {"file", "directory"}) {
        const auto destination = tmp.path() / (mode + ".lsrec");
        hantek::test::ProcessOptions opts;
        opts.args = {LIBRESCOPE_TEST_RECOVERY_PATH, source.string(), destination.string()};
        opts.env = {
            {"LD_PRELOAD", LIBRESCOPE_TEST_RECOVERY_FAULT_PATH},
            {"LIBRESCOPE_TEST_SYNC_FAILURE", mode},
        };
        const auto failed = hantek::test::run_process(opts);
        EXPECT_NE(failed.exit_code, 0) << mode << "\n" << failed.stdout_bytes;
        EXPECT_EQ(std::filesystem::exists(destination), mode == "directory") << mode << "\n" << failed.stderr_bytes;

        std::ifstream is(source, std::ios::binary);
        std::vector<uint8_t> read_back((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
        EXPECT_EQ(read_back, contents);

        for (const auto& entry : std::filesystem::directory_iterator(tmp.path())) {
            const auto name = entry.path().filename().string();
            EXPECT_EQ(name.rfind(".librescope-output-", 0), std::string::npos) << name;
        }

        if (mode == "directory") {
            const auto audited = hantek::test::run_process({
                .args = {LIBRESCOPE_TEST_RECOVERY_PATH, "--audit", destination.string()}
            });
            EXPECT_TRUE(audited.ok());
            EXPECT_NE(audited.stdout_bytes.find("LSEND01"), std::string::npos);
            EXPECT_NE(audited.stdout_bytes.find("Blocos Validados: 1"), std::string::npos);
        } else {
            const auto retry = hantek::test::run_process({
                .args = {LIBRESCOPE_TEST_RECOVERY_PATH, source.string(), destination.string()}
            });
            EXPECT_TRUE(retry.ok()) << retry.stderr_bytes;
            EXPECT_TRUE(std::filesystem::is_regular_file(destination));
        }
    }
}

} // namespace

#endif
