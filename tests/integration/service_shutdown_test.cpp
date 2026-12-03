#include <gtest/gtest.h>

#include "hantek/service/rpc_contracts.hpp"
#include "support/process_runner.hpp"
#include "support/rpc_client.hpp"
#include "support/test_sandbox.hpp"
#include "vendor/json11/json11.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/resource.h>
#endif
#endif

namespace {

namespace api = hantek::service::api;
namespace rpc = hantek::rpc;

std::string read_str(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

constexpr auto STATUS_TIMEOUT = std::chrono::seconds(6);

template <typename Pred>
api::ServiceStatus wait_status(hantek::test::RpcClient& peer,
                                Pred pred,
                                std::chrono::milliseconds timeout = STATUS_TIMEOUT) {
    constexpr auto STATUS_POLL_INTERVAL = std::chrono::milliseconds(40);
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
            ADD_FAILURE() << "unexpected worker state=" << static_cast<int>(st->state)
                          << " error=" << st->error;
            return *st;
        }
        std::this_thread::sleep_for(STATUS_POLL_INTERVAL);
    }
}

void run_daemon_shutdown_case(bool fail) {
    hantek::test::TestSandbox sb(fail ? "shutdown_fail" : "shutdown_ok");
    const std::string name = sb.endpoint("signal");
    const auto output = sb.root() / std::filesystem::path(u8"signal-\u03a9");
    std::filesystem::create_directories(output);
    const auto log_path = sb.logs() / "daemon.log";

    auto daemon = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", name, output.string()},
        .env = sb.env(),
        .combined_log_file = log_path,
        .new_process_group = true,
    });
    ASSERT_TRUE(daemon.has_value()) << daemon.error();

    auto peer_res = hantek::test::RpcClient::connect(sb.ipc(), name);
    ASSERT_TRUE(peer_res.has_value()) << peer_res.error() << "\n" << read_str(log_path);
    auto& peer = *peer_res;

    auto st0 = peer.call<api::GetStatus>();
    ASSERT_TRUE(st0.has_value());
    EXPECT_EQ(st0->state, api::State::Idle);

    api::PreviewRequest meas_req;
    meas_req.measurements = true;
    auto empty = peer.call<api::GetPreview>(meas_req);
    ASSERT_TRUE(empty.has_value());
    const uint64_t rev = empty->revision;
    EXPECT_TRUE(empty->has_data);

    meas_req.if_revision = rev;
    auto unchanged = peer.call<api::GetPreview>(meas_req);
    ASSERT_TRUE(unchanged.has_value());
    EXPECT_EQ(unchanged->revision, rev);
    EXPECT_FALSE(unchanged->has_data);

    api::AcquisitionConfig usb;
    usb.device = api::Device::Usb;
    usb.channel_mask = 1;
    usb.rate = 1;
    usb.storage = api::Storage::Raw;
    usb.mode = hantek::core::AcquisitionMode::Triggered;
    constexpr int PRE_TRIGGER_PERCENT = 50;
    usb.trigger = api::TriggerSettings{
        api::TriggerMode::Normal, api::TriggerEdge::Falling, 0, 0.0, PRE_TRIGGER_PERCENT};
    auto configured = peer.call<api::Configure>(usb);
    ASSERT_TRUE(configured.has_value());
    EXPECT_EQ(configured->config.trigger->mode, api::TriggerMode::Normal);
    EXPECT_EQ(configured->config.trigger->edge, api::TriggerEdge::Falling);

    for (uint8_t bad_ch : {uint8_t{2}, uint8_t{9}}) {
        auto bad = usb;
        bad.trigger->channel = bad_ch;
        EXPECT_FALSE(peer.call<api::Configure>(bad).has_value());
    }

    api::AcquisitionConfig sim;
    sim.device = api::Device::Sim;
    sim.channel_mask = 3;
    sim.rate = 3;
    sim.storage = api::Storage::Volts;
    sim.mode = hantek::core::AcquisitionMode::Triggered;
    auto settings = peer.call<api::Configure>(sim);
    ASSERT_TRUE(settings.has_value());
    EXPECT_EQ(settings->config.channel_mask, 3);
    EXPECT_FALSE(settings->config.trigger.has_value());
    EXPECT_DOUBLE_EQ(settings->configured_channel_rate_hz, 200000.0);

    std::filesystem::remove(output);
    auto failed_start = peer.call<api::Start>();
    ASSERT_TRUE(failed_start.has_value());
    const std::filesystem::path failed_file = failed_start->file;
    auto err_status = wait_status(peer, [](const api::ServiceStatus& s) {
        return s.state == api::State::Error;
    });
    EXPECT_FALSE(err_status.error.empty());
    EXPECT_FALSE(std::filesystem::exists(failed_file));
    EXPECT_EQ(err_status.blocks, 0U);

    std::filesystem::path recorded;
    if (!fail) {
        std::filesystem::create_directories(output);
        auto started = peer.call<api::Start>();
        ASSERT_TRUE(started.has_value());
        recorded = started->file;
        EXPECT_NE(recorded, failed_file);
        EXPECT_TRUE(started->error.empty());

        constexpr int REQUESTED_HISTORY_BLOCKS = 128;
        constexpr int HISTORY_PAGE_POINTS = 4000;
        auto rec_st = wait_status(peer, [](const api::ServiceStatus& s) {
            return s.state == api::State::Recording && s.history.blocks >= REQUESTED_HISTORY_BLOCKS;
        });
        EXPECT_EQ(rec_st.history.retained_bytes,
                  rec_st.history.bytes + rec_st.history.spare_bytes + rec_st.history.detached_bytes);

        auto hist = peer.call<api::GetHistory>();
        ASSERT_TRUE(hist.has_value());
        ASSERT_TRUE(hist->first_sequence.has_value());
        auto blk = peer.call<api::GetHistoryBlock>(
            api::HistoryBlockRequest{hist->generation, *hist->first_sequence, 1, 0});
        ASSERT_TRUE(blk.has_value());
        EXPECT_GT(blk->voltage_points, 0U);

        auto region = peer.call<api::GetHistoryRange>(
            api::HistoryRangeRequest{hist->generation, *hist->first_sequence, 1,
                                     REQUESTED_HISTORY_BLOCKS, HISTORY_PAGE_POINTS});
        ASSERT_TRUE(region.has_value());
        EXPECT_EQ(region->spans.size(), 128U);

        auto stalled = hantek::test::RpcClient::connect(sb.ipc(), name);
        ASSERT_TRUE(stalled.has_value());
        rpc::Bytes pipeline;
        api::PreviewRequest analysis_req;
        analysis_req.analysis = true;
        constexpr int STALLED_PREVIEW_REQUESTS = 96;
        constexpr int FIRST_PREVIEW_REQUEST_ID = 1000;
        for (int i = 0; i < STALLED_PREVIEW_REQUESTS; ++i) {
            rpc::append_message(pipeline, rpc::MessageKind::Request, api::GetPreview::id,
                                static_cast<uint32_t>(FIRST_PREVIEW_REQUEST_ID + i), analysis_req);
        }
        EXPECT_TRUE(stalled->write_raw(pipeline));

        ASSERT_TRUE(peer.call<api::Stop>().has_value());
        auto finished = wait_status(peer, [](const api::ServiceStatus& s) {
            return s.state == api::State::Finished;
        });
        auto diag = peer.call<api::GetRecording>();
        ASSERT_TRUE(diag.has_value());
        EXPECT_EQ(diag->in_flight_bytes, 0U);
        EXPECT_GT(diag->peak_in_flight_bytes, 0U);
        EXPECT_LE(diag->peak_in_flight_bytes, diag->last_retained_queue_bytes);

        EXPECT_TRUE(hantek::test::run_process({
            .args = {LIBRESCOPE_TEST_ACQD_PATH, "--verify-file", recorded.string(),
                     "--expect-blocks", std::to_string(finished.blocks)},
            .timeout = std::chrono::seconds(10),
        }).ok());

        auto restarted = peer.call<api::Start>();
        ASSERT_TRUE(restarted.has_value());
        recorded = restarted->file;
        wait_status(peer, [](const api::ServiceStatus& s) {
            return s.state == api::State::Recording && s.blocks > 0;
        });
        stalled->close();
    }

    peer.close();
    ASSERT_TRUE(daemon->terminate_graceful());
    const auto res = daemon->wait(std::chrono::seconds(10));
    EXPECT_FALSE(res.timed_out);
    EXPECT_EQ(res.exit_code, fail ? 1 : 0) << read_str(log_path);

    const std::string log_text = read_str(log_path);
    if (fail) {
        EXPECT_NE(log_text.find(err_status.error), std::string::npos);
    } else {
        EXPECT_GT(std::filesystem::file_size(recorded), 64U);
        EXPECT_NE(log_text.find("[VALIDACAO OK]"), std::string::npos);
        EXPECT_TRUE(hantek::test::run_process({
            .args = {LIBRESCOPE_TEST_ACQD_PATH, "--verify-file", recorded.string()},
            .timeout = std::chrono::seconds(10),
        }).ok());
    }
}

TEST(ServiceShutdownTest, GracefulShutdownSavesVerifiedRecording) {
    run_daemon_shutdown_case(false);
}

TEST(ServiceShutdownTest, GracefulShutdownPreservesErrorExitCode) {
    run_daemon_shutdown_case(true);
}

#ifndef _WIN32
TEST(ServiceShutdownTest, PrivateSocketPermissionsAndStaleSocketReclaim) {
    hantek::test::TestSandbox sb("priv_sock");
    const auto ns = sb.ipc() / "librescope-v1";
    std::filesystem::create_directories(ns);
    ::chmod(ns.c_str(), 0755);

    auto res = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", "private", sb.recordings().string()},
        .env = sb.env(),
        .timeout = std::chrono::seconds(5),
    });
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_NE(res.stderr_bytes.find("Private local socket"), std::string::npos);

    ::chmod(ns.c_str(), 0700);
    const auto sock_path = ns / "private";
    {
        std::ofstream os(sock_path);
        os << "keep";
    }
    res = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", "private", sb.recordings().string()},
        .env = sb.env(),
        .timeout = std::chrono::seconds(5),
    });
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_EQ(read_str(sock_path), "keep");
    std::filesystem::remove(sock_path);

    const int listener = ::socket(AF_UNIX, SOCK_STREAM, 0);
    ASSERT_GE(listener, 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    const std::string p = sock_path.string();
    ASSERT_LT(p.size(), sizeof(addr.sun_path));
    std::copy(p.begin(), p.end(), addr.sun_path);
    ASSERT_EQ(::bind(listener, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)), 0);
    ASSERT_EQ(::listen(listener, 1), 0);
    res = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", "private", sb.recordings().string()},
        .env = sb.env(),
        .timeout = std::chrono::seconds(5),
    });
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_TRUE(std::filesystem::is_socket(sock_path));
    ::close(listener);

    EXPECT_TRUE(std::filesystem::is_socket(sock_path));
    auto daemon = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", "private", sb.recordings().string()},
        .env = sb.env(),
    });
    ASSERT_TRUE(daemon.has_value());
    auto peer = hantek::test::RpcClient::connect(sb.ipc(), "private", std::chrono::seconds(4));
    ASSERT_TRUE(peer.has_value()) << peer.error();
    peer->close();
    ASSERT_TRUE(daemon->terminate_graceful());
    EXPECT_EQ(daemon->wait(std::chrono::seconds(5)).exit_code, 0);
}
#endif

#ifdef __linux__
TEST(ServiceShutdownTest, DaemonRecoversFromFileSizeLimitIntoRotatedCapture) {
    hantek::test::TestSandbox sb("restart_fsize");
    const std::string name = sb.endpoint("wf");
    auto daemon = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", name, sb.recordings().string()},
        .env = sb.env(),
        .capture_output = false,
        .posix_pre_exec = []() {
            ::signal(SIGXFSZ, SIG_IGN);
            constexpr int MAX_CAPTURE_FILE_BYTES = 40000;
            struct rlimit rl{MAX_CAPTURE_FILE_BYTES, MAX_CAPTURE_FILE_BYTES};
            ::setrlimit(RLIMIT_FSIZE, &rl);
        },
    });
    ASSERT_TRUE(daemon.has_value());
    auto peer_res = hantek::test::RpcClient::connect(sb.ipc(), name, std::chrono::seconds(5));
    ASSERT_TRUE(peer_res.has_value()) << peer_res.error();
    auto& peer = *peer_res;

    api::AcquisitionConfig sim;
    sim.device = api::Device::Sim;
    sim.channel_mask = 3;
    sim.rate = 3;
    sim.storage = api::Storage::Volts;
    sim.mode = hantek::core::AcquisitionMode::Triggered;
    ASSERT_TRUE(peer.call<api::Configure>(sim).has_value());

    const std::filesystem::path failed = peer.call<api::Start>()->file;
    auto err_st = wait_status(peer, [](const api::ServiceStatus& s) {
        return s.state == api::State::Error;
    }, std::chrono::seconds(5));
    EXPECT_NE(err_st.error.find("I/O error"), std::string::npos);
    EXPECT_EQ(std::filesystem::file_size(failed), 40000u);

    api::StartRequest rot_req;
    rot_req.recording.rotate_bytes = 1;
    auto started = peer.call<api::Start>(rot_req);
    ASSERT_TRUE(started.has_value());
    EXPECT_NE(std::filesystem::path(started->file), failed);
    EXPECT_TRUE(started->error.empty());
    wait_status(peer, [](const api::ServiceStatus& s) {
        return s.state == api::State::Recording && s.blocks >= 2;
    }, std::chrono::seconds(5));
    ASSERT_TRUE(peer.call<api::Stop>().has_value());
    auto finished = wait_status(peer, [](const api::ServiceStatus& s) {
        return s.state == api::State::Finished || s.state == api::State::Error;
    }, std::chrono::seconds(5));
    EXPECT_EQ(finished.state, api::State::Finished);
    peer.close();
    daemon->terminate_graceful();
    daemon->wait(std::chrono::seconds(5));
}
#endif

} // namespace
