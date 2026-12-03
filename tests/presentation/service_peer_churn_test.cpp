#include <gtest/gtest.h>
// Stress test for the service's per-connection lifetime: clients connect,
// subscribe, change their subscription and disconnect abruptly while the
// daemon acquires, so the status broadcaster keeps reaching peers whose
// connection is closing. Build with ASan/TSan to catch lifetime regressions.
#include "hantek/presentation/acquisition_client.hpp"
#include "hantek/service/socket_name.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>

#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace api = hantek::service::api;
using hantek::presentation::AcquisitionClient;


namespace {
namespace {

void require(bool value, const char* detail) {
    if (!value) {
        throw std::runtime_error(detail);
    }
}

constexpr int CLIENT_CONNECT_TIMEOUT_MS = 5000;

bool connect_client(AcquisitionClient& client, const QString& endpoint, int ms = CLIENT_CONNECT_TIMEOUT_MS) {
    constexpr int SOCKET_CONNECT_WAIT_MS = 100;
    constexpr int CONNECTION_RETRY_DELAY_MS = 10;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        if (!client.is_connected()) {
            client.connect_to(endpoint);
        }
        if (client.is_connected() || client.wait_connected(SOCKET_CONNECT_WAIT_MS)) {
            return true;
        }
        QThread::msleep(CONNECTION_RETRY_DELAY_MS);
    }
    return false;
}

api::SubscribeRequest shape(bool analysis) {
    constexpr int REQUESTED_PREVIEW_RATE_HZ = 1000;
    api::SubscribeRequest r;
    r.shape.traces = true;
    r.shape.analysis = analysis;
    r.shape.measurements = analysis;
    r.max_rate_hz = REQUESTED_PREVIEW_RATE_HZ;
    return r;
}

} // namespace

} // namespace

TEST(ServicePeerChurnTest, SubscriberChurn) {
    constexpr int DAEMON_STARTUP_TIMEOUT_MS = 5000;
    constexpr int DAEMON_SHUTDOWN_TIMEOUT_MS = 5000;

    
    
    QTemporaryDir dir;
    if (!dir.isValid()) {
        FAIL() << "exit code 2";
    }
#ifndef Q_OS_WIN
    QTemporaryDir runtime("/tmp/ls-runtime-XXXXXX");
    if (!runtime.isValid() || !qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()))) FAIL() << "exit code 2";
#endif
    const auto name = "ls-churn-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto endpoint = hantek::service::socket_name(name);
    const auto output = dir.filePath("sessions");
    if (!QDir().mkpath(output)) {
        FAIL() << "exit code 2";
    }
    QProcess daemon;
    daemon.setProcessChannelMode(QProcess::MergedChannels);
    daemon.start(QString::fromUtf8(LIBRESCOPE_TEST_ACQD_PATH), {"--serve", name, output});
    try {
        require(daemon.waitForStarted(DAEMON_STARTUP_TIMEOUT_MS), "daemon startup failed");
        AcquisitionClient control;
        require(connect_client(control, endpoint), "daemon unavailable");
        api::AcquisitionConfig sim;
        sim.device = api::Device::Sim;
        sim.mode = hantek::core::AcquisitionMode::Triggered;
        sim.rate = 3;
        constexpr int CH1_THROUGH_CH4_MASK = 0x0f;
        sim.channel_mask = CH1_THROUGH_CH4_MASK;
        require(control.call_sync<api::Configure>(sim).has_value(), "configure failed");
        require(control.call_sync<api::Start>({}).has_value(), "start failed");

        // Churn: every round opens a batch of subscribers, lets some frames and
        // status events flow, re-subscribes half of them with another shape and
        // drops all connections without unsubscribing.
        constexpr int rounds = 40;
        constexpr int batch = 12;
        constexpr int AFTER_SUBSCRIBE_WAIT_MS = 5;
        constexpr int AFTER_RESUBSCRIBE_WAIT_MS = 2;
        std::size_t frames = 0;
        for (int round = 0; round < rounds; ++round) {
            std::vector<std::unique_ptr<AcquisitionClient>> clients;
            for (int i = 0; i < batch; ++i) {
                auto client = std::make_unique<AcquisitionClient>();
                client->on_preview = [&frames](api::PreviewFrame&&) { ++frames; };
                require(connect_client(*client, endpoint), "churn client could not connect");
                client->call<api::Subscribe>(shape(i % 2 == 0), [](auto) {});
                clients.push_back(std::move(client));
            }
            for (auto &client : clients) {
                client->wait_for_frames(AFTER_SUBSCRIBE_WAIT_MS);
            }
            for (int i = 0; i < batch; i += 2) {
                clients[i]->call<api::Subscribe>(shape(false), [](auto) {});
            }
            for (auto &client : clients) {
                client->wait_for_frames(AFTER_RESUBSCRIBE_WAIT_MS);
            }
            // Abrupt close: the daemon sees EOF with subscriptions still active.
            for (auto &client : clients) {
                client->abort();
            }
            clients.clear();
            require(daemon.state() == QProcess::Running, "daemon died during churn");
            require(control.call_sync<api::GetStatus>({}).has_value(), "daemon stopped answering during churn");
        }
        require(frames > 0, "no preview frames were streamed during churn");

        // A changed subscription is served even when no new data arrives: a frame
        // encoded for the previous shape must not mark the newest revision as sent.
        require(control.call_sync<api::Stop>({}).has_value(), "stop failed");
        AcquisitionClient viewer;
        constexpr int STOPPED_PREVIEW_TIMEOUT_MS = 3000;
        constexpr int STOPPED_PREVIEW_POLL_MS = 50;
        std::vector<api::PreviewFrame> received;
        viewer.on_preview = [&](api::PreviewFrame&& f) { received.push_back(std::move(f)); };
        require(connect_client(viewer, endpoint), "viewer could not connect");
        require(viewer.call_sync<api::Subscribe>(shape(false)).has_value(), "subscribe failed");
        QElapsedTimer t;
        t.start();
        while (received.empty() && t.elapsed() < STOPPED_PREVIEW_TIMEOUT_MS) {
            viewer.wait_for_frames(STOPPED_PREVIEW_POLL_MS);
        }
        require(!received.empty() && received.back().has_data, "first subscription got no frame");
        require(received.back().channels[0].analysis.empty(), "traces-only frame carried analysis");
        received.clear();
        require(viewer.call_sync<api::Subscribe>(shape(true)).has_value(), "re-subscribe failed");
        t.restart();
        const auto has_analysis = [&] {
            for (const auto &f : received) {
                if (f.has_data && !f.channels[0].analysis.empty()) {
                    return true;
                }
            }
            return false;
        };
        while (!has_analysis() && t.elapsed() < STOPPED_PREVIEW_TIMEOUT_MS) {
            viewer.wait_for_frames(STOPPED_PREVIEW_POLL_MS);
        }
        require(has_analysis(), "re-subscription with a new shape got no frame while stopped");
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n" << daemon.readAll().toStdString();
        daemon.kill();
        daemon.waitForFinished();
        FAIL() << "exit code 1";
    }
    daemon.terminate();
    if (!daemon.waitForFinished(DAEMON_SHUTDOWN_TIMEOUT_MS)) {
        daemon.kill();
        daemon.waitForFinished();
    }
    const auto log = daemon.readAll();
    // Sanitizer reports land in the daemon's output.
    if (log.contains("ERROR: AddressSanitizer") || log.contains("WARNING: ThreadSanitizer")) {
        std::cerr << log.toStdString();
        FAIL() << "exit code 1";
    }
    return;

}
