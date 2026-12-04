#include <gtest/gtest.h>

#include "hantek/service/rpc_contracts.hpp"
#include "hantek/service/usb_calibration.hpp"
#include "support/process_runner.hpp"
#include "support/rpc_client.hpp"
#include "support/test_sandbox.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

namespace api = hantek::service::api;

struct ManagedDaemon {
    hantek::test::TestSandbox& sandbox;
    std::string name;
    std::filesystem::path log_path;
    hantek::test::ChildProcess proc;

    static std::expected<ManagedDaemon, std::string> launch(
        hantek::test::TestSandbox& sb,
        std::string endpoint_name,
        std::string label = {}) {
        auto log = sb.logs() / ((label.empty() ? endpoint_name : label) + ".log");
        auto started = hantek::test::ChildProcess::start({
            .args = {LIBRESCOPE_TEST_ACQD_PATH, "--serve", endpoint_name, sb.recordings().string()},
            .env = sb.env(),
            .combined_log_file = log,
            .new_process_group = true,
        });
        if (!started) {
            return std::unexpected(started.error());
        }
        return ManagedDaemon{sb, std::move(endpoint_name), std::move(log), std::move(*started)};
    }

    std::expected<hantek::test::RpcClient, std::string> connect(
        std::chrono::milliseconds timeout = hantek::test::RpcClient::DEFAULT_CONNECT_TIMEOUT) {
        return hantek::test::RpcClient::connect(sandbox.ipc(), name, timeout);
    }

    static constexpr auto STOP_TIMEOUT = std::chrono::seconds(8);

    int stop(std::chrono::milliseconds timeout = STOP_TIMEOUT) {
        if (!proc.is_running()) {
            return proc.wait(timeout).exit_code;
        }
        proc.terminate_graceful();
        const auto res = proc.wait(timeout);
        EXPECT_FALSE(res.timed_out) << read_log();
        return res.exit_code;
    }

    std::string read_log() const {
        std::ifstream is(log_path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    }
};

constexpr auto STATUS_TIMEOUT = std::chrono::seconds(8);

template <typename Pred>
api::ServiceStatus wait_status(hantek::test::RpcClient& client,
                                Pred pred,
                                std::chrono::milliseconds timeout = STATUS_TIMEOUT) {
    constexpr auto STATUS_POLL_INTERVAL = std::chrono::milliseconds(30);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        auto res = client.call<api::GetStatus>();
        EXPECT_TRUE(res.has_value());
        if (!res) {
            return {};
        }
        if (pred(*res)) {
            return *res;
        }
        if (res->state == api::State::Error || std::chrono::steady_clock::now() >= deadline) {
            ADD_FAILURE() << "Timed out waiting for daemon status; state="
                          << static_cast<int>(res->state) << " error=" << res->error;
            return *res;
        }
        std::this_thread::sleep_for(STATUS_POLL_INTERVAL);
    }
}

TEST(MultiInstanceTest, UsbCalibrationKeepsTheSelectedSnapshotAndRejectsNonRegularFiles) {
    constexpr float SELECTED_ZERO_COUNTS = 1977.0F;
    constexpr float REPLACEMENT_ZERO_COUNTS = 2110.0F;
    constexpr double PROFILE_SENSITIVE_TRIGGER_LEVEL_V = 21.0;
    hantek::test::TestSandbox box("cal");
    auto daemon = ManagedDaemon::launch(box, box.endpoint("c"));
    ASSERT_TRUE(daemon) << daemon.error();
    auto client = daemon->connect();
    ASSERT_TRUE(client) << client.error() << "\n" << daemon->read_log();
    EXPECT_TRUE(client->call<api::PrepareUsbCalibration>());

    const auto path = box.recordings() / "profile.json";
    hantek::calibration::UsbProfile profile;
    profile.device_id = "serial:test";
    for (auto& range : profile.zero) range.fill(SELECTED_ZERO_COUNTS);
    for (auto& range : profile.gain) range.fill(1.0F);
    profile.curves[0][0].size = 3;
    profile.curves[0][0].points[0] = {-400, -0.1F};
    profile.curves[0][0].points[2] = {400, 0.15F};
    ASSERT_TRUE(hantek::service::write_usb_calibration(path, profile));
    const auto decoded = hantek::service::read_usb_calibration(path);
    ASSERT_TRUE(decoded);
    EXPECT_FLOAT_EQ(decoded->curves[0][0].evaluate(200), 0.075F);
    api::UsbCalibrationRequest invalid_output;
    invalid_output.output = path.string();
    EXPECT_FALSE(client->call<api::MeasureUsbCalibration>(invalid_output));
    const auto status = client->call<api::GetUsbCalibration>();
    ASSERT_TRUE(status);
    EXPECT_FALSE(status->busy);
    ASSERT_TRUE(client->call<api::SetUsbCalibration>(path.string()));
    ASSERT_TRUE(std::filesystem::remove(path));
    for (auto& range : profile.zero) range.fill(REPLACEMENT_ZERO_COUNTS);
    ASSERT_TRUE(hantek::service::write_usb_calibration(path, profile));

#ifndef _WIN32
    const auto fifo = box.recordings() / "not-a-profile";
    ASSERT_EQ(::mkfifo(fifo.c_str(), 0600), 0);
    EXPECT_FALSE(client->call<api::SetUsbCalibration>(fifo.string()));
    EXPECT_TRUE(client->call<api::GetStatus>());
#endif

    api::AcquisitionConfig config;
    config.device = api::Device::Usb;
    config.channel_mask = 1;
    config.trigger = api::TriggerSettings{};
    config.trigger->level_volts = PROFILE_SENSITIVE_TRIGGER_LEVEL_V;
    EXPECT_TRUE(client->call<api::Configure>(config));
    ASSERT_TRUE(client->call<api::SetUsbCalibration>(path.string()));
    EXPECT_FALSE(client->call<api::Configure>(config));
    EXPECT_EQ(daemon->stop(), 0);
}

TEST(MultiInstanceTest, TwoDaemonsCoexistIndependently) {
    constexpr float ROLL_TONE_HZ = 500.0F;
    constexpr float TRIGGERED_TONE_HZ = 2000.0F;
    constexpr int INITIAL_RECORDING_BLOCKS = 8;
    constexpr int CONTINUED_RECORDING_BLOCKS = 16;
    constexpr double FREQUENCY_RELATIVE_TOLERANCE = 0.05;
    constexpr auto PREVIEW_POLL_INTERVAL = std::chrono::milliseconds(50);
    hantek::test::TestSandbox box_a("multi_a");
    hantek::test::TestSandbox box_b("multi_b");
    const std::string name_a = box_a.endpoint("a");
    const std::string name_b = box_b.endpoint("b");

    auto da = ManagedDaemon::launch(box_a, name_a);
    auto db = ManagedDaemon::launch(box_b, name_b);
    ASSERT_TRUE(da.has_value()) << da.error();
    ASSERT_TRUE(db.has_value()) << db.error();

    auto ca = da->connect();
    auto cb = db->connect();
    ASSERT_TRUE(ca.has_value()) << ca.error() << "\n" << da->read_log();
    ASSERT_TRUE(cb.has_value()) << cb.error() << "\n" << db->read_log();

    api::AcquisitionConfig cfg_a;
    cfg_a.device = api::Device::Sim;
    cfg_a.channel_mask = 1;
    cfg_a.rate = 3;
    cfg_a.mode = hantek::core::AcquisitionMode::Roll;
    cfg_a.storage = api::Storage::Volts;
    cfg_a.sim_ch1_hz = ROLL_TONE_HZ;

    api::AcquisitionConfig cfg_b;
    cfg_b.device = api::Device::Sim;
    cfg_b.channel_mask = 3;
    cfg_b.rate = 2;
    cfg_b.mode = hantek::core::AcquisitionMode::Triggered;
    cfg_b.storage = api::Storage::Volts;
    cfg_b.sim_ch1_hz = TRIGGERED_TONE_HZ;

    auto ra = ca->call<api::Configure>(cfg_a);
    auto rb = cb->call<api::Configure>(cfg_b);
    ASSERT_TRUE(ra.has_value());
    ASSERT_TRUE(rb.has_value());
    EXPECT_NE(ra->configured_channel_rate_hz, rb->configured_channel_rate_hz);

    auto sa_start = ca->call<api::Start>();
    auto sb_start = cb->call<api::Start>();
    ASSERT_TRUE(sa_start.has_value());
    ASSERT_TRUE(sb_start.has_value());
    const std::filesystem::path file_a = sa_start->file;
    const std::filesystem::path file_b = sb_start->file;
    EXPECT_NE(file_a, file_b);

    wait_status(*ca, [](const api::ServiceStatus& s) {
        return s.state == api::State::Recording && s.blocks >= INITIAL_RECORDING_BLOCKS;
    });
    wait_status(*cb, [](const api::ServiceStatus& s) {
        return s.state == api::State::Recording && s.blocks >= INITIAL_RECORDING_BLOCKS;
    });

    for (auto* c_ptr : {&*ca, &*cb}) {
        const float expected_hz = (c_ptr == &*ca) ? 500.0F : 2000.0F;
        const uint8_t expected_mask = (c_ptr == &*ca) ? 1 : 3;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        bool matched = false;
        while (std::chrono::steady_clock::now() < deadline) {
            api::PreviewRequest req;
            req.traces = false;
            req.measurements = true;
            auto prev = c_ptr->call<api::GetPreview>(req);
            if (prev && prev->channels[0].measurement.has_value()) {
                const double f = prev->channels[0].measurement->frequency;
                if (std::abs(f - expected_hz) < expected_hz * FREQUENCY_RELATIVE_TOLERANCE) {
                    matched = true;
                    break;
                }
            }
            std::this_thread::sleep_for(PREVIEW_POLL_INTERVAL);
        }
        EXPECT_TRUE(matched);
        auto traces = c_ptr->call<api::GetPreview>();
        ASSERT_TRUE(traces.has_value());
        EXPECT_EQ(!traces->channels[1].display.empty(), (expected_mask & 2) != 0);
    }

    const auto b_before = cb->call<api::GetStatus>()->blocks;
    ca->close();
    EXPECT_EQ(da->stop(), 0) << da->read_log();
    EXPECT_FALSE(hantek::test::RpcClient::endpoint_exists(box_a.ipc(), name_a));
    EXPECT_TRUE(hantek::test::RpcClient::endpoint_exists(box_b.ipc(), name_b));

    wait_status(*cb, [&](const api::ServiceStatus& s) {
        return s.state == api::State::Recording && s.blocks >= b_before + CONTINUED_RECORDING_BLOCKS;
    });

    EXPECT_TRUE(std::filesystem::exists(file_a));
    EXPECT_TRUE(std::filesystem::exists(file_b));

    {
        auto second = db->connect();
        ASSERT_TRUE(second.has_value());
        EXPECT_EQ(second->call<api::GetStatus>()->state, api::State::Recording);
    }

    ASSERT_TRUE(cb->call<api::Stop>().has_value());
    const auto final_b = wait_status(*cb, [](const api::ServiceStatus& s) {
        return s.state == api::State::Finished || s.state == api::State::Idle;
    });
    EXPECT_TRUE(final_b.error.empty());
    const auto b_blocks = cb->call<api::GetRecording>()->status.blocks;

    EXPECT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--verify-file", file_b.string(),
                 "--expect-blocks", std::to_string(b_blocks)},
        .timeout = std::chrono::seconds(20),
    }).ok());
    EXPECT_TRUE(hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--verify-file", file_a.string()},
        .timeout = std::chrono::seconds(20),
    }).ok());

    cb->close();
    EXPECT_EQ(db->stop(), 0) << db->read_log();
}

TEST(MultiInstanceTest, EndpointCollisionAndCrashReclaim) {
    hantek::test::TestSandbox box("collide");
    const std::string name = box.endpoint("c");

    auto owner = ManagedDaemon::launch(box, name, "owner");
    ASSERT_TRUE(owner.has_value()) << owner.error();
    auto client = owner->connect();
    ASSERT_TRUE(client.has_value()) << client.error();

    api::AcquisitionConfig cfg;
    cfg.device = api::Device::Sim;
    cfg.channel_mask = 1;
    cfg.rate = 3;
    cfg.mode = hantek::core::AcquisitionMode::Roll;
    ASSERT_TRUE(client->call<api::Configure>(cfg).has_value());

    auto intruder = ManagedDaemon::launch(box, name, "intruder");
    ASSERT_TRUE(intruder.has_value());
    const auto intruder_res = intruder->proc.wait(std::chrono::seconds(10));
    EXPECT_NE(intruder_res.exit_code, 0);
    EXPECT_TRUE(hantek::test::RpcClient::endpoint_exists(box.ipc(), name));
    EXPECT_EQ(client->call<api::GetStatus>()->config.channel_mask, 1);

    client->close();
    owner->proc.kill();
    const auto crash_res = owner->proc.wait(std::chrono::seconds(5));
    EXPECT_NE(crash_res.exit_code, 0);

    auto restarted = ManagedDaemon::launch(box, name, "restarted");
    ASSERT_TRUE(restarted.has_value());
    auto fresh = restarted->connect();
    ASSERT_TRUE(fresh.has_value()) << fresh.error();
    const auto st = fresh->call<api::GetStatus>();
    ASSERT_TRUE(st.has_value());
    EXPECT_EQ(st->state, api::State::Idle);
    EXPECT_NE(st->config.channel_mask, 1);
    fresh->close();
    EXPECT_EQ(restarted->stop(), 0);
}

TEST(MultiInstanceTest, InvalidServeConfigurationsFailCleanly) {
    hantek::test::TestSandbox box("invalid");
    const std::vector<std::vector<std::string>> cases = {
        {"--serve", "bad/name", box.recordings().string()},
        {"--serve", box.endpoint("x"), (box.root() / "missing").string()},
        {"--serve", box.endpoint("x")},
    };
    for (const auto& args : cases) {
        std::vector<std::string> full{LIBRESCOPE_TEST_ACQD_PATH};
        full.insert(full.end(), args.begin(), args.end());
        const auto res = hantek::test::run_process({
            .args = std::move(full),
            .env = box.env(),
            .timeout = std::chrono::seconds(10),
        });
        EXPECT_EQ(res.exit_code, 1);
    }
    const auto ns = box.ipc() / "librescope-v1";
    if (std::filesystem::exists(ns)) {
        for (const auto& entry : std::filesystem::directory_iterator(ns)) {
            EXPECT_FALSE(std::filesystem::is_socket(entry.path()));
        }
    }
}

} // namespace
