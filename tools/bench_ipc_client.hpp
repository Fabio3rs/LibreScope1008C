#pragma once
// Binary RPC client used by librescope_ipc_bench. It mirrors the request and
// decoding work the Qt client performs per frame. The JSON line client that
// produced the baseline in docs/architecture/ipc-benchmarks.md is in git
// history (commit aa1d1ea8).
#include "hantek/presentation/acquisition_client.hpp"

#include <QElapsedTimer>

#include <optional>
#include <string>
#include <utility>

namespace bench {

namespace api = hantek::service::api;

inline constexpr const char* protocol_name = "binary-v1";

struct Load {
    int channels{api::ANALOG_CHANNEL_SLOTS};
    int rate{3};
    bool analysis{true};
    bool record{false};
    int analysis_points{0};
    std::optional<std::uint64_t> history_bytes;
    std::string device{"sim"};      // "sim" or "usb"
    std::string mode{"triggered"};  // "triggered", "roll" or "scan"
};

struct FrameResult {
    bool fresh{};
    size_t bytes{};
    size_t samples{};
    double decode_ms{};
};

inline api::PreviewRequest shape(const Load& load) {
    api::PreviewRequest request;
    request.positions = true;
    request.analysis = load.analysis;
    request.analysis_points = static_cast<std::uint32_t>(load.analysis_points);
    return request;
}

class Client {
public:
    bool connect(const QString& endpoint) {
        constexpr int CONNECT_TIMEOUT_MS = 200;
        client_.connect_to(endpoint);
        return client_.wait_connected(CONNECT_TIMEOUT_MS);
    }
    bool connected() const { return client_.is_connected(); }
    void close() { client_.abort(); }
    const std::string& last_error() const { return error_; }
    hantek::presentation::AcquisitionClient& rpc() { return client_; }

    bool configure(const Load& load) {
        api::AcquisitionConfig config;
        config.rate = static_cast<std::uint8_t>(load.rate);
        config.channel_mask = static_cast<std::uint8_t>((1 << load.channels) - 1);
        config.record = load.record;
        config.history_bytes = load.history_bytes;
        config.device = load.device == "usb" ? api::Device::Usb : api::Device::Sim;
        config.mode = load.mode == "roll" ? hantek::core::AcquisitionMode::Roll
                    : load.mode == "scan" ? hantek::core::AcquisitionMode::Scan
                                          : hantek::core::AcquisitionMode::Triggered;
        return ok(client_.call_sync<api::Configure>(config));
    }
    bool start(const Load&) { return ok(client_.call_sync<api::Start>({})); }
    bool stop() { return ok(client_.call_sync<api::Stop>({})); }
    bool status() { return ok(client_.call_sync<api::GetStatus>({})); }

    // One request/response preview, as the JSON client polled.
    bool frame(const Load& load, FrameResult& result) {
        auto request = shape(load);
        request.if_revision = revision_;
        bool done = false;
        bool failed = false;
        const auto before = client_.bytes_received();
        client_.call<api::GetPreview>(request, [&](auto reply) {
            done = true;
            if (!reply) { error_ = reply.error().message; failed = true; return; }
            revision_ = reply->revision;
            if (reply->has_data) {
                result.fresh = true;
                for (const auto &channel : reply->channels) {
                    result.samples += channel.analysis.size();
                }
            }
            result.decode_ms = std::chrono::duration<double, std::milli>(client_.last_decode()).count();
        });
        QElapsedTimer clock;
        clock.start();
        constexpr int PREVIEW_REPLY_TIMEOUT_MS = 5000;
        constexpr int PREVIEW_READ_INTERVAL_MS = 5;
        while (!done && client_.is_connected() && clock.elapsed() < PREVIEW_REPLY_TIMEOUT_MS) {
            client_.wait_for_frames(PREVIEW_READ_INTERVAL_MS);
        }
        result.bytes = client_.bytes_received() - before;
        return done && !failed;
    }

    // Subscribes to preview frames; done(result, age_ms) runs per frame.
    template <class Done> bool subscribe(const Load& load, int max_hz, Done done) {
        client_.on_preview = [this, done](api::PreviewFrame&& frame) {
            FrameResult result;
            result.fresh = frame.has_data;
            result.bytes = client_.bytes_received() - received_;
            received_ = client_.bytes_received();
            for (const auto &channel : frame.channels) {
                result.samples += channel.analysis.size();
            }
            result.decode_ms = std::chrono::duration<double, std::milli>(client_.last_decode()).count();
            std::optional<double> age_ms;
            if (frame.has_data && frame.host_arrival_ns) {
                constexpr double NANOSECONDS_PER_MILLISECOND = 1e6;
                const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                if (std::cmp_greater_equal(now, *frame.host_arrival_ns)) {
                    age_ms = static_cast<double>(static_cast<std::uint64_t>(now) - *frame.host_arrival_ns) /
                        NANOSECONDS_PER_MILLISECOND;
                }
            }
            done(result, age_ms);
        };
        received_ = client_.bytes_received();
        api::SubscribeRequest request{shape(load), static_cast<std::uint32_t>(max_hz)};
        return ok(client_.call_sync<api::Subscribe>(request));
    }
    void pump(int timeout_ms) { client_.wait_for_frames(timeout_ms); }

private:
    std::uint64_t received_{0};
    bool ok(const auto& reply) {
        if (reply) {
            return true;
        }
        error_ = reply.error().message;
        return false;
    }

    hantek::presentation::AcquisitionClient client_;
    std::uint64_t revision_{0};
    std::string error_;
};

} // namespace bench
