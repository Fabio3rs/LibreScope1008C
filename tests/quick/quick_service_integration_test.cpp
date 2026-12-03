#include <gtest/gtest.h>

#include "hantek/recording/capture_format.hpp"
#include "hantek/service/rpc_contracts.hpp"
#include "support/process_runner.hpp"
#include "support/rpc_client.hpp"
#include "support/test_sandbox.hpp"
#include "vendor/json11/json11.hpp"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace api = hantek::service::api;

constexpr auto STATUS_WAIT_TIMEOUT = std::chrono::seconds{8};
constexpr auto STATUS_POLL_INTERVAL = std::chrono::milliseconds{40};

template <typename Pred>
api::ServiceStatus wait_status(hantek::test::RpcClient& peer,
                                Pred pred,
                                std::chrono::milliseconds timeout = STATUS_WAIT_TIMEOUT) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        auto st = peer.call<api::GetStatus>();
        EXPECT_TRUE(st.has_value());
        if (!st) {
            return {};
        }
        if (pred(*st)) {
            return *st;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            ADD_FAILURE() << "unexpected worker state=" << static_cast<int>(st->state);
            return *st;
        }
        std::this_thread::sleep_for(STATUS_POLL_INTERVAL);
    }
}

std::string read_str(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

TEST(QuickServiceIntegrationTest, ObserveServiceRecordingAndSingleShot) {
    constexpr auto OBSERVER_TIMEOUT = std::chrono::seconds{20};
    constexpr auto RECORDING_WORKFLOW_TIMEOUT = std::chrono::seconds{25};
    constexpr auto RECOVERY_WORKFLOW_TIMEOUT = std::chrono::seconds{20};
    constexpr auto PREVIEW_WORKFLOW_TIMEOUT = std::chrono::seconds{20};
    constexpr auto SINGLE_SHOT_WORKFLOW_TIMEOUT = std::chrono::seconds{20};
    constexpr auto DAEMON_SHUTDOWN_TIMEOUT = std::chrono::seconds{10};
    constexpr int TRUNCATED_HEADER_BYTES = 32;
    hantek::test::TestSandbox sb("quick_srv");
    const std::string name = sb.endpoint("q");
    const std::string self_exe = LIBRESCOPE_TEST_QUICK_TESTS_PATH;
    const auto log_path = sb.logs() / "daemon.log";

    auto daemon = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", name, sb.recordings().string()},
        .env = sb.env(),
        .combined_log_file = log_path,
        .new_process_group = true,
    });
    ASSERT_TRUE(daemon.has_value()) << daemon.error();

    auto peer_res = hantek::test::RpcClient::connect(sb.ipc(), name);
    ASSERT_TRUE(peer_res.has_value()) << peer_res.error() << "\n" << read_str(log_path);
    auto& peer = *peer_res;

    api::AcquisitionConfig sim;
    sim.device = api::Device::Sim;
    sim.channel_mask = 3;
    sim.rate = 3;
    sim.storage = api::Storage::Volts;
    sim.mode = hantek::core::AcquisitionMode::Triggered;
    ASSERT_TRUE(peer.call<api::Configure>(sim).has_value());

    auto started = peer.call<api::Start>();
    ASSERT_TRUE(started.has_value());
    wait_status(peer, [](const api::ServiceStatus& s) {
        return s.state == api::State::Recording && s.blocks > 0;
    });

    auto gui_env = sb.env();
    gui_env.emplace_back("LIBRESCOPE_ENDPOINT", name);
    gui_env.emplace_back("QT_QPA_PLATFORM", "offscreen");
    gui_env.emplace_back("QT_QUICK_BACKEND", "software");

    auto observed = hantek::test::run_process({
        .args = {self_exe, "--observe-service"},
        .env = gui_env,
        .timeout = OBSERVER_TIMEOUT,
    });
    EXPECT_TRUE(observed.ok()) << observed.stdout_bytes << "\n" << observed.stderr_bytes;
    EXPECT_TRUE(daemon->is_running());

    auto after_close = peer.call<api::GetStatus>();
    ASSERT_TRUE(after_close.has_value());
    EXPECT_EQ(after_close->state, api::State::Recording);
    auto continued = wait_status(peer, [&](const api::ServiceStatus& s) {
        return s.state == api::State::Recording && s.blocks > after_close->blocks;
    });
    EXPECT_EQ(continued.file, started->file);

    ASSERT_TRUE(peer.call<api::Stop>().has_value());
    wait_status(peer, [](const api::ServiceStatus& s) { return s.state == api::State::Finished; });

    const auto chosen = sb.recordings() / "Captures with spaces";
    ASSERT_TRUE(std::filesystem::create_directory(chosen));
    api::StartInDirectoryRequest bad_directory{{}, (chosen / "missing").string()};
    ASSERT_FALSE(peer.call<api::StartInDirectory>(bad_directory));
    auto gui_rec = hantek::test::run_process({
        .args = {self_exe, "--exercise-service-recording", "--recording-directory", chosen.string()},
        .env = gui_env,
        .timeout = RECORDING_WORKFLOW_TIMEOUT,
    });
    EXPECT_TRUE(gui_rec.ok()) << gui_rec.stdout_bytes << "\n" << gui_rec.stderr_bytes;

    auto st = peer.call<api::GetStatus>();
    ASSERT_TRUE(st.has_value());
    EXPECT_EQ(st->state, api::State::Finished);
    ASSERT_FALSE(st->manifest.empty());
    EXPECT_EQ(std::filesystem::path(st->manifest).parent_path(), chosen);
    std::string err;
    auto manifest = json11::Json::parse(read_str(st->manifest), err);
    ASSERT_TRUE(err.empty());
    EXPECT_TRUE(manifest["final"].bool_value());
    EXPECT_GE(manifest["segments"].array_items().size(), 2U);

    const auto interrupted = sb.recordings().parent_path() / "interrupted";
    ASSERT_TRUE(std::filesystem::create_directory(interrupted));
    const auto& segments = manifest["segments"].array_items();
    ASSERT_GE(segments.size(), 2U);
    for (const auto& segment : segments) {
        const auto name = std::filesystem::u8path(segment["file_name"].string_value());
        ASSERT_TRUE(std::filesystem::copy_file(chosen / name, interrupted / name));
    }
    const auto first = interrupted / std::filesystem::u8path(segments.front()["file_name"].string_value());
    const auto tail = interrupted / std::filesystem::u8path(segments.back()["file_name"].string_value());
    std::filesystem::resize_file(tail, TRUNCATED_HEADER_BYTES);
    const auto rebuilt = interrupted / "recovered.manifest.json";
    const auto csv = interrupted / "recovered.csv";
    auto recovered = hantek::test::run_process({
        .args = {self_exe, "--exercise-capture-maintenance", first.string(), rebuilt.string(), csv.string(),
                 "--rebuild-session", "--compact-workflow"},
        .env = gui_env,
        .timeout = RECOVERY_WORKFLOW_TIMEOUT,
    });
    ASSERT_TRUE(recovered.ok()) << recovered.stdout_bytes << "\n" << recovered.stderr_bytes;
    EXPECT_EQ(std::filesystem::file_size(tail), 32U);
    EXPECT_NE(read_str(csv).find("TerminalGapAtSampleIndex"), std::string::npos);

    // Visualizar: the GUI observes the signal and stops; nothing is written, and
    // the next recording (Single below) still creates a file.
    const auto capture_files = [&] {
        size_t n = 0;
        for (const auto &e :
             std::filesystem::directory_iterator(sb.recordings())) {
            n += e.path().extension() == ".lsrec" ||
                 e.path().extension() == ".json";
        }
        return n;
    };
    const auto files_before_preview = capture_files();
    auto gui_preview = hantek::test::run_process({
        .args = {self_exe, "--exercise-service-preview"},
        .env = gui_env,
        .timeout = PREVIEW_WORKFLOW_TIMEOUT,
    });
    EXPECT_TRUE(gui_preview.ok()) << gui_preview.stdout_bytes << "\n" << gui_preview.stderr_bytes;
    auto previewed = peer.call<api::GetStatus>();
    ASSERT_TRUE(previewed.has_value());
    EXPECT_FALSE(previewed->recording);
    EXPECT_TRUE(previewed->file.empty());
    EXPECT_EQ(capture_files(), files_before_preview);

    auto gui_single = hantek::test::run_process({
        .args = {self_exe, "--exercise-service-single"},
        .env = gui_env,
        .timeout = SINGLE_SHOT_WORKFLOW_TIMEOUT,
    });
    EXPECT_TRUE(gui_single.ok()) << gui_single.stdout_bytes << "\n" << gui_single.stderr_bytes;
    auto single = peer.call<api::GetStatus>();
    ASSERT_TRUE(single.has_value());
    EXPECT_EQ(single->state, api::State::Finished);
    EXPECT_EQ(single->blocks, 1U);
    EXPECT_NE(single->file, st->file);

    peer.close();
    ASSERT_TRUE(daemon->terminate_graceful());
    EXPECT_EQ(daemon->wait(DAEMON_SHUTDOWN_TIMEOUT).exit_code, 0);
}

TEST(QuickServiceIntegrationTest, GeneratorReadbackFromService) {
    constexpr int PATTERN_POINTS = 1440;
    constexpr int GENERATOR_STEP_US = 1000;
    constexpr auto READBACK_WORKFLOW_TIMEOUT = std::chrono::seconds{20};
    hantek::test::TestSandbox sb("quick_gen");
    const std::string name = sb.endpoint("qg");
    const std::string self_exe = LIBRESCOPE_TEST_QUICK_TESTS_PATH;

    auto daemon = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", name, sb.recordings().string()},
        .env = sb.env(),
        .new_process_group = true,
    });
    ASSERT_TRUE(daemon.has_value()) << daemon.error();
    auto peer_res = hantek::test::RpcClient::connect(sb.ipc(), name);
    ASSERT_TRUE(peer_res.has_value()) << peer_res.error();
    api::AcquisitionConfig sim;
    sim.device = api::Device::Sim;
    sim.channel_mask = 3;
    sim.rate = 3;
    sim.storage = api::Storage::Volts;
    sim.mode = hantek::core::AcquisitionMode::Triggered;
    ASSERT_TRUE(peer_res->call<api::Configure>(sim).has_value());

    api::GeneratorConfig gen_cfg;
    gen_cfg.period_us = GENERATOR_STEP_US;
    gen_cfg.pattern.resize(PATTERN_POINTS);
    for (std::size_t i = 0; i < PATTERN_POINTS; ++i) {
        gen_cfg.pattern[i] = static_cast<uint8_t>((73 * i + 19 * (i / 256)) & 255);
    }
    ASSERT_TRUE(peer_res->call<api::ConfigureGenerator>(gen_cfg).has_value());

    auto gui_env = sb.env();
    gui_env.emplace_back("LIBRESCOPE_ENDPOINT", name);
    gui_env.emplace_back("QT_QPA_PLATFORM", "offscreen");
    gui_env.emplace_back("QT_QUICK_BACKEND", "software");

    auto res = hantek::test::run_process({
        .args = {self_exe, "--exercise-service-generator-readback"},
        .env = gui_env,
        .timeout = READBACK_WORKFLOW_TIMEOUT,
    });
    EXPECT_TRUE(res.ok()) << res.stdout_bytes << "\n" << res.stderr_bytes;

    ASSERT_TRUE(daemon->terminate_graceful());
    daemon->wait(std::chrono::seconds(10));
}

TEST(QuickServiceIntegrationTest, RecoveredReplayTerminalGap) {
    constexpr auto CAPTURE_START_TIMESTAMP_NS = 1'000'000'000ULL;
    constexpr auto BLOCK_INTERVAL_NS = 20'000'000ULL;
    constexpr double SAMPLE_RATE_HZ = 200'000.0;
    constexpr int BLOCK_SAMPLES_PER_CHANNEL = 4000;
    constexpr int FILE_HEADER_CRC_INPUT_BYTES = 60;
    constexpr int BLOCK_HEADER_CRC_INPUT_BYTES = 32;
    constexpr auto MAINTENANCE_WORKFLOW_TIMEOUT = std::chrono::seconds{20};
    test::TempDirectory tmp("quick_rec_replay");
    const auto raw_capture = tmp.path() / "two_blocks.lsrec";
    const auto recovered = tmp.path() / "recovered.lsrec";
    const std::string self_exe = LIBRESCOPE_TEST_QUICK_TESTS_PATH;

    {
        std::ofstream os(raw_capture, std::ios::binary | std::ios::trunc);
        hantek::recording::CaptureFileHeader hdr{};
        hdr.magic = {'L', 'S', 'R', 'E', 'C', '0', '3', '\0'};
        hdr.version = 3;
        hdr.header_size = sizeof(hdr);
        hdr.start_timestamp_ns = CAPTURE_START_TIMESTAMP_NS;
        hdr.sample_rate_hz = SAMPLE_RATE_HZ;
        hdr.active_channels_mask = 1;
        hdr.sample_format = 0;
        hdr.channel_count = 1;
        hdr.reserved_flags = 3;
        hdr.channel_rate_hz = SAMPLE_RATE_HZ;
        hdr.header_crc32 = hantek::recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&hdr), FILE_HEADER_CRC_INPUT_BYTES});
        os.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

        std::vector<float> samples(BLOCK_SAMPLES_PER_CHANNEL, 1.0F);
        std::vector<uint8_t> payload(samples.size() * sizeof(float));
        std::memcpy(payload.data(), samples.data(), payload.size());
        for (uint64_t seq = 0; seq < 2; ++seq) {
            hantek::recording::BlockHeader blk{};
            blk.sync_marker = hantek::recording::BLOCK_SYNC_MARKER;
            blk.seq_id = seq;
            blk.timestamp_ns = CAPTURE_START_TIMESTAMP_NS + seq * BLOCK_INTERVAL_NS;
            blk.points_per_channel = BLOCK_SAMPLES_PER_CHANNEL;
            blk.payload_bytes = static_cast<uint32_t>(payload.size());
            blk.channel_mask = 1;
            const uint32_t c1 = hantek::recording::Crc32::calculate(
                {reinterpret_cast<const uint8_t*>(&blk), BLOCK_HEADER_CRC_INPUT_BYTES});
            blk.block_crc32 = hantek::recording::Crc32::calculate(payload, ~c1);
            os.write(reinterpret_cast<const char*>(&blk), sizeof(blk));
            os.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
        }
        const char bad_tail[] = "truncated";
        os.write(bad_tail, sizeof(bad_tail) - 1);
    }

    auto maintenance = hantek::test::run_process({
        .args = {self_exe, "--exercise-capture-maintenance", raw_capture.string(), recovered.string(),
                 (raw_capture.parent_path() / "recovered.csv").string()},
        .env = {{"QT_QPA_PLATFORM", "offscreen"}, {"QT_QUICK_BACKEND", "software"}},
        .timeout = MAINTENANCE_WORKFLOW_TIMEOUT,
    });
    ASSERT_TRUE(maintenance.ok()) << maintenance.stdout_bytes << "\n" << maintenance.stderr_bytes;
    EXPECT_TRUE(read_str(raw_capture).ends_with("truncated"));

    auto res = hantek::test::run_process({
        .args = {self_exe, "--exercise-recovered-replay", recovered.string()},
        .env = {{"QT_QPA_PLATFORM", "offscreen"}, {"QT_QUICK_BACKEND", "software"}},
        .timeout = std::chrono::seconds(20),
    });
    EXPECT_TRUE(res.ok()) << res.stdout_bytes << "\n" << res.stderr_bytes;
}

} // namespace
