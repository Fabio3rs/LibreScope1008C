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

template <typename Pred>
api::ServiceStatus wait_status(hantek::test::RpcClient& peer,
                                Pred pred,
                                std::chrono::milliseconds timeout = std::chrono::seconds(8)) {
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
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
}

std::string read_str(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

TEST(QuickServiceIntegrationTest, ObserveServiceRecordingAndSingleShot) {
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
        .timeout = std::chrono::seconds(20),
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
        .timeout = std::chrono::seconds(25),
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
    std::filesystem::resize_file(tail, 32);
    const auto rebuilt = interrupted / "recovered.manifest.json";
    const auto csv = interrupted / "recovered.csv";
    auto recovered = hantek::test::run_process({
        .args = {self_exe, "--exercise-capture-maintenance", first.string(), rebuilt.string(), csv.string(),
                 "--rebuild-session", "--compact-workflow"},
        .env = gui_env,
        .timeout = std::chrono::seconds(20),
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
        .timeout = std::chrono::seconds(20),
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
        .timeout = std::chrono::seconds(20),
    });
    EXPECT_TRUE(gui_single.ok()) << gui_single.stdout_bytes << "\n" << gui_single.stderr_bytes;
    auto single = peer.call<api::GetStatus>();
    ASSERT_TRUE(single.has_value());
    EXPECT_EQ(single->state, api::State::Finished);
    EXPECT_EQ(single->blocks, 1U);
    EXPECT_NE(single->file, st->file);

    peer.close();
    ASSERT_TRUE(daemon->terminate_graceful());
    EXPECT_EQ(daemon->wait(std::chrono::seconds(10)).exit_code, 0);
}

TEST(QuickServiceIntegrationTest, GeneratorReadbackFromService) {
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
    gen_cfg.period_us = 1000;
    gen_cfg.pattern.resize(1440);
    for (std::size_t i = 0; i < 1440; ++i) {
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
        .timeout = std::chrono::seconds(20),
    });
    EXPECT_TRUE(res.ok()) << res.stdout_bytes << "\n" << res.stderr_bytes;

    ASSERT_TRUE(daemon->terminate_graceful());
    daemon->wait(std::chrono::seconds(10));
}

TEST(QuickServiceIntegrationTest, RecoveredReplayTerminalGap) {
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
        hdr.start_timestamp_ns = 1'000'000'000ULL;
        hdr.sample_rate_hz = 200'000.0;
        hdr.active_channels_mask = 1;
        hdr.sample_format = 0;
        hdr.channel_count = 1;
        hdr.reserved_flags = 3;
        hdr.channel_rate_hz = 200'000.0;
        hdr.header_crc32 = hantek::recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&hdr), 60});
        os.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

        std::vector<float> samples(4000, 1.0F);
        std::vector<uint8_t> payload(samples.size() * sizeof(float));
        std::memcpy(payload.data(), samples.data(), payload.size());
        for (uint64_t seq = 0; seq < 2; ++seq) {
            hantek::recording::BlockHeader blk{};
            blk.sync_marker = hantek::recording::BLOCK_SYNC_MARKER;
            blk.seq_id = seq;
            blk.timestamp_ns = 1'000'000'000ULL + seq * 20'000'000ULL;
            blk.points_per_channel = 4000;
            blk.payload_bytes = static_cast<uint32_t>(payload.size());
            blk.channel_mask = 1;
            const uint32_t c1 = hantek::recording::Crc32::calculate(
                {reinterpret_cast<const uint8_t*>(&blk), 32});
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
        .timeout = std::chrono::seconds(20),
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
