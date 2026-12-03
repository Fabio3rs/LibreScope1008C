#include <gtest/gtest.h>

#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_format.hpp"
#include "support/process_runner.hpp"
#include "support/temp_directory.hpp"
#include "vendor/json11/json11.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

std::vector<uint8_t> read_bytes(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

std::string read_str(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

void write_bytes(const std::filesystem::path& p, const std::vector<uint8_t>& data) {
    std::ofstream os(p, std::ios::binary | std::ios::trunc);
    os.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

void write_str(const std::filesystem::path& p, std::string_view data) {
    std::ofstream os(p, std::ios::binary | std::ios::trunc);
    os.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::vector<std::string> split_lines(std::string_view s) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= s.size()) {
        const auto pos = s.find('\n', start);
        std::string_view line = (pos == std::string_view::npos) ? s.substr(start) : s.substr(start, pos - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        lines.emplace_back(line);
        if (pos == std::string_view::npos) {
            break;
        }
        start = pos + 1;
    }
    return lines;
}

json11::Json parse_json(const std::string& s) {
    std::string err;
    auto j = json11::Json::parse(s, err);
    EXPECT_TRUE(err.empty()) << err << "\n" << s;
    return j;
}

std::chrono::seconds recovery_timeout() {
    constexpr int DEFAULT_RECOVERY_TIMEOUT_S = 12;
    if (const char* env = std::getenv("LIBRESCOPE_RECOVERY_TEST_TIMEOUT")) {
        const int v = std::atoi(env);
        if (v > 0) {
            return std::chrono::seconds(v);
        }
    }
    return std::chrono::seconds(DEFAULT_RECOVERY_TIMEOUT_S);
}

TEST(RecoveryInterruptionTest, StagingKillAndSafeRetry) {
    test::TempDirectory tmp("rec_int_stage");
    const auto& dir = tmp.path();
    const auto source = dir / std::filesystem::path(u8"origem-\u6ce2.lsrec");
    const auto destination = dir / std::filesystem::path(u8"sa\u00edda-\u5f62.lsrec");

    {
        constexpr unsigned long long CAPTURE_START_NS = 1'000'000'000ULL;
        constexpr unsigned long long BLOCK_TIMESTAMP_STEP_NS = 700'000'000ULL;
        constexpr double CAPTURE_SAMPLE_RATE_HZ = 100'000.0;
        constexpr int FILE_HEADER_CRC_PREFIX_BYTES = 60;
        constexpr unsigned int BLOCK_PAYLOAD_KIB = 256U;
        constexpr unsigned int BYTES_PER_KIB = 1024U;
        constexpr int BLOCK_COUNT = 256;
        std::ofstream os(source, std::ios::binary | std::ios::trunc);
        hantek::recording::CaptureFileHeader hdr{};
        hdr.magic = {'L', 'S', 'R', 'E', 'C', '0', '3', '\0'};
        hdr.version = 3;
        hdr.header_size = sizeof(hdr);
        hdr.start_timestamp_ns = CAPTURE_START_NS;
        hdr.sample_rate_hz = CAPTURE_SAMPLE_RATE_HZ;
        hdr.active_channels_mask = 1;
        hdr.sample_format = 0;
        hdr.channel_count = 1;
        hdr.reserved_flags = 3;
        hdr.channel_rate_hz = CAPTURE_SAMPLE_RATE_HZ;
        hdr.header_crc32 = hantek::recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&hdr), FILE_HEADER_CRC_PREFIX_BYTES});
        os.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

        std::vector<uint8_t> payload(BLOCK_PAYLOAD_KIB * BYTES_PER_KIB, 0);
        for (uint64_t seq = 0; seq < BLOCK_COUNT; ++seq) {
            hantek::recording::BlockHeader blk{};
            blk.sync_marker = hantek::recording::BLOCK_SYNC_MARKER;
            blk.seq_id = seq;
            blk.timestamp_ns = CAPTURE_START_NS + seq * BLOCK_TIMESTAMP_STEP_NS;
            blk.points_per_channel = static_cast<uint32_t>(payload.size() / 4);
            blk.payload_bytes = static_cast<uint32_t>(payload.size());
            blk.channel_mask = 1;
            const uint32_t c1 = hantek::recording::Crc32::calculate(
                {reinterpret_cast<const uint8_t*>(&blk), 32});
            blk.block_crc32 = hantek::recording::Crc32::calculate(payload, ~c1);
            os.write(reinterpret_cast<const char*>(&blk), sizeof(blk));
            os.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
        }
    }
    const auto original_bytes = read_bytes(source);
    const auto timeout = recovery_timeout();

    auto child = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_RECOVERY_PATH, source.string(), destination.string()},
        .capture_output = false,
    });
    ASSERT_TRUE(child.has_value()) << child.error();

    std::filesystem::path staged;
    constexpr int LEGACY_FILE_HEADER_BYTES = 64;
    constexpr int STAGING_POLL_INTERVAL_MS = 5;
    bool killed_during_staging = false;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (child->is_running() && std::chrono::steady_clock::now() < deadline) {
        for (const auto& entry : std::filesystem::directory_iterator(dir)) {
            if (entry.is_directory() && entry.path().filename().string().rfind(".librescope-output-", 0) == 0) {
                const auto candidate = entry.path() / "payload";
                std::error_code ec;
                const auto sz = std::filesystem::file_size(candidate, ec);
                if (!ec && sz > LEGACY_FILE_HEADER_BYTES) {
                    staged = candidate;
                    break;
                }
            }
        }
        if (!staged.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(STAGING_POLL_INTERVAL_MS));
    }
    if (child->is_running()) {
        child->kill();
        killed_during_staging = !staged.empty();
    }
    const auto kill_res = child->wait(std::chrono::seconds(5));
    ASSERT_TRUE(killed_during_staging);
#ifdef _WIN32
    EXPECT_EQ(kill_res.exit_code, 1);
#else
    EXPECT_EQ(kill_res.signal, 9);
#endif
    EXPECT_FALSE(std::filesystem::exists(destination));
    EXPECT_GT(std::filesystem::file_size(staged), 64U);
    EXPECT_EQ(read_bytes(source), original_bytes);

    const auto retry = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_RECOVERY_PATH, source.string(), destination.string()},
        .timeout = timeout,
    });
    ASSERT_TRUE(retry.ok()) << retry.stderr_bytes;

    const auto verify = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--verify-file", destination.string(), "--expect-blocks", "256"},
        .timeout = timeout,
    });
    ASSERT_TRUE(verify.ok()) << verify.stderr_bytes;
    EXPECT_EQ(read_bytes(source), original_bytes);

    int staged_count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_directory() && entry.path().filename().string().rfind(".librescope-output-", 0) == 0) {
            if (std::filesystem::exists(entry.path() / "payload")) {
                EXPECT_EQ(entry.path() / "payload", staged);
                ++staged_count;
            }
        }
    }
    EXPECT_EQ(staged_count, 1);
}

TEST(RecoveryInterruptionTest, ManifestRebuildRelocationAndSkipDamaged) {
    constexpr int MANIFEST_COMMAND_TIMEOUT_S = 10;
    constexpr int TRUNCATED_SEGMENT_TAIL_BYTES = 64;
    test::TempDirectory tmp("rec_int_manifest");
    const auto& dir = tmp.path();
    const auto timeout = recovery_timeout();

    const auto base = dir / std::filesystem::path(u8"rota\u00e7\u00e3o-\u6ce2\u5f62.lsrec");
    ASSERT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--device", "sim", "--channels", "8", "--samples", "8001",
                 "--rotate-bytes", "1", "--output", base.string()},
        .timeout = std::chrono::seconds(MANIFEST_COMMAND_TIMEOUT_S),
    }).ok());

    const auto manifest = dir / std::filesystem::path(u8"rota\u00e7\u00e3o-\u6ce2\u5f62.lsrec.manifest.json");
    const auto original_manifest = parse_json(read_str(manifest));
    const auto relocated = dir / std::filesystem::path(u8"copia-\u6ce2");
    std::filesystem::create_directories(relocated);
    std::filesystem::copy_file(manifest, relocated / manifest.filename());
    for (const auto& seg : original_manifest["segments"].array_items()) {
        const auto name = std::filesystem::path(reinterpret_cast<const char8_t*>(
            seg["file_name"].string_value().c_str()));
        std::filesystem::copy_file(dir / name, relocated / name);
    }
    write_str(manifest, "{corrupt");

    const auto first = dir / std::filesystem::path(u8"rota\u00e7\u00e3o-\u6ce2\u5f62_part0001.lsrec");
    const auto second = dir / std::filesystem::path(u8"rota\u00e7\u00e3o-\u6ce2\u5f62_part0002.lsrec");
    const auto third = dir / std::filesystem::path(u8"rota\u00e7\u00e3o-\u6ce2\u5f62_part0003.lsrec");
    const auto first_orig = read_bytes(first);
    std::filesystem::rename(second, dir / "unrelated_part0002.lsrec");
    auto third_bytes = read_bytes(third);
    third_bytes.resize(third_bytes.size() - TRUNCATED_SEGMENT_TAIL_BYTES);
    write_bytes(third, third_bytes);

    auto rebuild_res = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_RECOVERY_PATH, "--rebuild-manifest", base.string()},
        .timeout = std::chrono::seconds(MANIFEST_COMMAND_TIMEOUT_S),
    });
    ASSERT_TRUE(rebuild_res.ok()) << rebuild_res.stderr_bytes;
    auto rebuilt = parse_json(rebuild_res.stdout_bytes);
    EXPECT_TRUE(rebuilt["reconstructed"].bool_value());
    EXPECT_FALSE(rebuilt["final"].bool_value());
    EXPECT_EQ(rebuilt["total_blocks"].string_value(), "2");
    EXPECT_EQ(rebuilt["total_samples_per_channel"].string_value(), "4001");
    ASSERT_EQ(rebuilt["segments"].array_items().size(), 2U);
    EXPECT_EQ(rebuilt["segments"][0]["index"].int_value(), 1);
    EXPECT_EQ(rebuilt["segments"][1]["index"].int_value(), 3);
    EXPECT_EQ(rebuilt["segments"][0]["integrity"].string_value(), "Complete");
    EXPECT_EQ(rebuilt["segments"][1]["integrity"].string_value(), "InterruptedRecoverable");
    EXPECT_EQ(rebuilt["segments"][1]["missing_segments_before"].int_value(), 1);
    EXPECT_GT(std::filesystem::file_size(first), 64U * 1024U);

    const auto reconstructed = dir / std::filesystem::path(u8"sess\u00e3o reconstru\u00edda \u6ce2.JsOn");
    write_str(reconstructed, rebuild_res.stdout_bytes);
    const auto exported = dir / std::filesystem::path(u8"janela-\u5f62.csv");
    ASSERT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_EXPORT_PATH, reconstructed.filename().string(), "--start", "3998",
                 "--count", "3", "--channels", "1,8", "--time-ref", "sample", "-o", exported.filename().string()},
        .working_dir = dir,
        .timeout = std::chrono::seconds(MANIFEST_COMMAND_TIMEOUT_S),
    }).ok());
    const auto exp_lines = split_lines(read_str(exported));
    auto it = std::ranges::find(exp_lines, "SampleIndex,CH1_V,CH8_V,Gap");
    ASSERT_NE(it, exp_lines.end());
    ASSERT_GE(std::distance(it, exp_lines.end()), 4);
    EXPECT_TRUE(it[1].rfind("3998,", 0) == 0 && it[1].ends_with(",0"));
    EXPECT_TRUE(it[2].rfind("3999,", 0) == 0 && it[2].ends_with(",0"));
    EXPECT_TRUE(it[3].rfind("4000,", 0) == 0 && it[3].ends_with(",1"));
    EXPECT_EQ(read_str(manifest), "{corrupt");
    EXPECT_EQ(read_bytes(first), first_orig);
    EXPECT_EQ(read_bytes(third), third_bytes);

    write_str(second, "stale file at the original path");
    const auto relocated_csv = relocated / "sessao.csv";
    ASSERT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_EXPORT_PATH, (relocated / manifest.filename()).string(), "--start", "3999",
                 "--count", "3", "--channels", "8", "--time-ref", "sample", "-o", relocated_csv.string()},
        .timeout = std::chrono::seconds(10),
    }).ok());

    const auto changed = relocated / third.filename();
    const auto original_third = read_bytes(changed);
    auto truncated_third = original_third;
    truncated_third.resize(truncated_third.size() - TRUNCATED_SEGMENT_TAIL_BYTES);
    write_bytes(changed, truncated_third);
    const auto rejected = relocated / "rejeitado.csv";
    auto rej_res = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_EXPORT_PATH, (relocated / manifest.filename()).string(), "-o", rejected.string()},
        .timeout = std::chrono::seconds(MANIFEST_COMMAND_TIMEOUT_S),
    });
    EXPECT_EQ(rej_res.exit_code, 2);
    EXPECT_FALSE(std::filesystem::exists(rejected));
    EXPECT_NE(rej_res.stderr_bytes.find("--rebuild-manifest"), std::string::npos);
    write_bytes(changed, original_third);

    const auto restored = relocated / second.filename();
    const auto original_second = read_bytes(restored);
    auto corrupted_second = original_second;
    corrupted_second[corrupted_second.size() / 2] ^= 1;
    write_bytes(restored, corrupted_second);

    auto rebuild_playable = [&]() {
        return hantek::test::run_process({
            .args = {LIBRESCOPE_TEST_RECOVERY_PATH, "--rebuild-manifest",
                     (relocated / base.filename()).string(), "--skip-damaged"},
            .timeout = timeout,
        });
    };
    const auto playable = relocated / "playable.json";
    auto pb = rebuild_playable();
    ASSERT_TRUE(pb.ok()) << pb.stderr_bytes;
    write_str(playable, pb.stdout_bytes);
    auto pb_json = parse_json(pb.stdout_bytes);
    ASSERT_EQ(pb_json["segments"].array_items().size(), 2U);
    ASSERT_EQ(pb_json["omitted_segments"].array_items().size(), 1U);
    EXPECT_EQ(pb_json["omitted_segments"][0]["index"].int_value(), 2);
    EXPECT_EQ(pb_json["omitted_segments"][0]["integrity"].string_value(), "Corrupted");
    EXPECT_EQ(pb_json["total_samples_per_channel"].string_value(), "4001");

    const auto csv_path = relocated / "playable.csv";
    ASSERT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_EXPORT_PATH, playable.string(), "--start", "3999", "--count", "2", "-o", csv_path.string()},
        .timeout = timeout,
    }).ok());
    EXPECT_EQ(read_bytes(restored), corrupted_second);

    auto lsgap = truncated_third;
    const char gap_magic[8] = {'L', 'S', 'G', 'A', 'P', '0', '1', '\0'};
    lsgap.insert(lsgap.end(), gap_magic, gap_magic + 8);
    write_bytes(changed, lsgap);
    pb = rebuild_playable();
    ASSERT_TRUE(pb.ok());
    write_str(playable, pb.stdout_bytes);
    const auto marked_csv = relocated / "marked-terminal.csv";
    ASSERT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_EXPORT_PATH, playable.string(), "--start", "4000", "-o", marked_csv.string()},
        .timeout = timeout,
    }).ok());
    EXPECT_NE(read_str(marked_csv).find("# TerminalGapAtSampleIndex: 4001"), std::string::npos);

    auto bad_tail = truncated_third;
    const std::string bad_str = "invalid trailer";
    bad_tail.insert(bad_tail.end(), bad_str.begin(), bad_str.end());
    write_bytes(changed, bad_tail);
    const auto salvaged_tail = relocated / "salvaged-tail.lsrec";
    auto salv = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_RECOVERY_PATH, changed.string(), salvaged_tail.string()},
        .timeout = timeout,
    });
    ASSERT_TRUE(salv.ok());
    EXPECT_NE(salv.stdout_bytes.find("Duracao das lacunas: desconhecida"), std::string::npos);

    const auto daemon_out = relocated / "salvaged-tail-daemon.lsrec";
    auto drec = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--recover", changed.string(), "--recover-out", daemon_out.string()},
        .timeout = timeout,
    });
    ASSERT_TRUE(drec.ok());
    auto dj = parse_json(drec.stdout_bytes);
    EXPECT_TRUE(dj["success"].bool_value());
    EXPECT_EQ(dj["gaps_detected"].string_value(), "1");
    EXPECT_TRUE(dj["gap_duration_ns"].is_null());

    const auto relocated_first = relocated / first.filename();
    write_str(relocated_first, "unreadable initial segment");
    write_bytes(changed, original_third);
    pb = rebuild_playable();
    ASSERT_TRUE(pb.ok()) << pb.stderr_bytes;
    write_str(playable, pb.stdout_bytes);
    pb_json = parse_json(pb.stdout_bytes);
    EXPECT_EQ(pb_json["omitted_segments"].array_items().size(), 2U);
    ASSERT_EQ(pb_json["segments"].array_items().size(), 1U);
    EXPECT_EQ(pb_json["segments"][0]["index"].int_value(), 3);
    EXPECT_EQ(pb_json["segments"][0]["missing_segments_before"].int_value(), 2);
    EXPECT_EQ(pb_json["trailing_omitted_segments"].int_value(), 0);

    const auto leading_csv = relocated / "leading.csv";
    ASSERT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_EXPORT_PATH, playable.string(), "--time-ref", "sample", "-o", leading_csv.string()},
        .timeout = timeout,
    }).ok());
    const auto leading_lines = split_lines(read_str(leading_csv));
    std::vector<std::string> leading_rows;
    for (const auto& l : leading_lines) {
        if (!l.empty() && l[0] != '#') {
            leading_rows.push_back(l);
        }
    }
    ASSERT_EQ(leading_rows.size(), 2U);
    EXPECT_TRUE(leading_rows[1].rfind("0,", 0) == 0 && leading_rows[1].ends_with(",1"));

    write_str(changed, "unreadable terminal segment");
    EXPECT_EQ(rebuild_playable().exit_code, 1);
}

} // namespace
