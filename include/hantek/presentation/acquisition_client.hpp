#pragma once
// Qt client for the acquisition service's binary RPC.
//
// Requests are correlated by id, so several may be in flight; the service
// answers them in order. Responses and events arrive through callbacks on the
// owning thread's event loop. call_sync() is for tests and command-line tools.
#include "hantek/rpc/rpc.hpp"
#include "hantek/service/rpc_contracts.hpp"

#include <QAbstractEventDispatcher>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>

#include <chrono>
#include <functional>
#include <map>
#include <optional>

namespace hantek::presentation {

class AcquisitionClient : public QObject {
    Q_OBJECT
    static constexpr int DEFAULT_REPLY_TIMEOUT_MS = 5000;
    static constexpr int READ_BUFFER_BYTES = 64 * 1024;

public:
    explicit AcquisitionClient(QObject* parent = nullptr);

    void connect_to(const QString& endpoint);
    bool wait_connected(int timeout_ms) { return socket_.waitForConnected(timeout_ms); }
    // Processes received frames for up to timeout_ms (tests and tools).
    void wait_for_frames(int timeout_ms) {
        if (socket_.bytesAvailable() > 0 ||
            socket_.waitForReadyRead(timeout_ms)) {
            read_frames();
        }
    }
    // Closes the connection; pending callbacks receive a disconnection error.
    void abort(const QString& reason = {});
    [[nodiscard]] bool is_connected() const { return socket_.state() == QLocalSocket::ConnectedState; }
    [[nodiscard]] std::size_t pending() const { return pending_.size(); }
    // Replies are expected within this time, or the connection is failed: the
    // remote state after a lost reply is unknown.
    void set_timeout(std::chrono::milliseconds timeout) { timeout_ = timeout; }

    template <class M>
    void call(const typename M::request_type& request,
              std::function<void(rpc::Result<typename M::response_type>)> done) {
        send(
            M::id,
            [&](rpc::Bytes &out, std::uint32_t id) {
                rpc::append_request<M>(out, id, request);
            },
            [this, done = std::move(done)](const rpc::FrameView *frame,
                                           const rpc::RpcError *failure) {
                if (failure) {
                    return done(std::unexpected(*failure));
                }
                rpc::Result<typename M::response_type> result =
                    std::unexpected(rpc::RpcError{});
                const auto began = std::chrono::steady_clock::now();
                try {
                    result = rpc::decode_response<M>(*frame);
                } catch (const rpc::WireError &e) {
                    result = std::unexpected(rpc::RpcError{
                        rpc::ErrorCode::MalformedRequest, e.what()});
                }
                last_decode_ = std::chrono::steady_clock::now() - began;
                done(std::move(result));
            });
    }

    // Blocks until the response arrives, processing events meanwhile.
    template <class M>
    rpc::Result<typename M::response_type> call_sync(const typename M::request_type& request,
                                                      int timeout_ms = DEFAULT_REPLY_TIMEOUT_MS) {
        std::optional<rpc::Result<typename M::response_type>> result;
        call<M>(request, [&](auto reply) { result = std::move(reply); });
        QElapsedTimer clock;
        clock.start();
        while (!result && is_connected() && clock.elapsed() < timeout_ms) {
            socket_.waitForReadyRead(static_cast<int>(std::max<qint64>(1, timeout_ms - clock.elapsed())));
            read_frames();
        }
        if (!result) {
            abort(QStringLiteral("no reply from the service"));
            if (!result) {
                result = std::unexpected(rpc::RpcError{
                    rpc::ErrorCode::Internal, "no reply from the service"});
            }
        }
        return std::move(*result);
    }

    // Transfer statistics for benchmarks and diagnostics.
    [[nodiscard]] std::uint64_t bytes_received() const noexcept { return bytes_received_; }
    [[nodiscard]] std::chrono::steady_clock::duration last_decode() const noexcept { return last_decode_; }

    std::function<void(const service::api::ServiceStatus&)> on_status;
    std::function<void(service::api::PreviewFrame&&)> on_preview;

signals:
    void connected();
    void disconnected(const QString& reason);

private:
    using Completion = std::function<void(const rpc::FrameView*, const rpc::RpcError*)>;
    struct Pending {
        std::uint32_t method;
        std::chrono::steady_clock::time_point deadline;
        Completion done;
    };

    template <class Encode> void send(std::uint32_t method, Encode encode, Completion done) {
        if (!is_connected()) {
            const rpc::RpcError error{rpc::ErrorCode::Internal, "service disconnected"};
            done(nullptr, &error);
            return;
        }
        if (next_id_ == 0) {
            next_id_ = 1; // 0 is reserved for events
        }
        const auto id = next_id_++;
        out_.clear();
        encode(out_, id);
        pending_.emplace(id, Pending{method, std::chrono::steady_clock::now() + timeout_, std::move(done)});
        socket_.write(reinterpret_cast<const char*>(out_.data()), static_cast<qint64>(out_.size()));
        // Without an event loop (a plain thread) call_sync enforces the timeout.
        if (!timer_.isActive() && QAbstractEventDispatcher::instance()) {
            timer_.start();
        }
    }
    void read_frames();
    void check_timeouts();
    void fail_pending(const QString& reason);

    QLocalSocket socket_;
    QTimer timer_;
    rpc::FrameAssembler assembler_;
    rpc::Bytes out_;
    std::array<char, READ_BUFFER_BYTES> buffer_{};
    std::map<std::uint32_t, Pending> pending_;
    std::uint32_t next_id_{1};
    std::uint64_t bytes_received_{0};
    std::chrono::steady_clock::duration last_decode_{};
    std::chrono::milliseconds timeout_{DEFAULT_REPLY_TIMEOUT_MS};
};

} // namespace hantek::presentation
