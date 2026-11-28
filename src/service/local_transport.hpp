#pragma once
// Byte transport for the local service: one full-duplex stream per client.
//
// The transport knows frames only through FrameAssembler; what a frame means
// is up to the PeerHandler. Each client gets a reader thread (requests) and a
// writer thread (responses, events and stream frames), so a client that stops
// reading cannot block the acquisition, the recording or another client:
//  - responses wait in a bounded Outbox; when it is full the reader stops
//    accepting requests until the client drains it (backpressure, bounded memory);
//  - stream frames are produced by the writer only when it is ready to send,
//    from the newest data, so stale previews are never queued or serialized.
#include "hantek/rpc/frame.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <iostream>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>

namespace hantek::service {

using Clock = std::chrono::steady_clock;

class Outbox {
public:
    // Queued responses above this size make the reader wait for the client.
    static constexpr std::size_t control_limit = rpc::max_payload_size + 64 * 1024;

    // Appends frames and wakes the writer. Blocks while the queue is over its
    // limit. Returns false once the connection closed.
    bool push(rpc::Bytes& frames) {
        std::unique_lock lock(mutex_);
        space_.wait(lock, [&] { return closed_ || control_.size() < control_limit; });
        if (closed_) return false;
        control_.insert(control_.end(), frames.begin(), frames.end());
        frames.clear();
        ready_.notify_all();
        return true;
    }
    // Stream data may be available.
    void wake() {
        std::lock_guard lock(mutex_);
        stream_ = true;
        ready_.notify_all();
    }
    void close() {
        std::lock_guard lock(mutex_);
        closed_ = true;
        ready_.notify_all();
        space_.notify_all();
    }
    [[nodiscard]] bool closed() const {
        std::lock_guard lock(mutex_);
        return closed_;
    }

    // Writer side: waits for responses, a stream wake-up or the deadline.
    // Moves queued responses into `out`. Returns false when closed.
    bool wait(rpc::Bytes& out, bool& stream, std::optional<Clock::time_point> deadline) {
        std::unique_lock lock(mutex_);
        const auto ready = [&] { return closed_ || !control_.empty() || stream_; };
        if (deadline) ready_.wait_until(lock, *deadline, ready);
        else ready_.wait(lock, ready);
        if (closed_) return false;
        out.swap(control_);
        control_.clear();
        stream = std::exchange(stream_, false) || (deadline && Clock::now() >= *deadline);
        space_.notify_all();
        return true;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable ready_, space_;
    rpc::Bytes control_;
    bool stream_{false};
    bool closed_{false};
};

// Protocol side of one connection.
class PeerHandler {
public:
    virtual ~PeerHandler() = default;
    // Reader thread: handle one request frame, appending responses to `out`.
    virtual void on_frame(const rpc::FrameView& frame, rpc::Bytes& out) = 0;
    // Writer thread: append due stream frames to `out`. Returns when the next
    // frame may be due if the handler is rate limited.
    virtual std::optional<Clock::time_point> stream(rpc::Bytes& out) = 0;
    virtual void on_close() {}
};

using PeerFactory = std::function<std::shared_ptr<PeerHandler>(Outbox&)>;

void listen_local(const std::string& name, const std::atomic_bool& running, const PeerFactory& factory);

class LocalPeers {
    struct Peer {
        Outbox outbox;
        std::shared_ptr<PeerHandler> handler;
        std::atomic_int open_threads{2};
        std::jthread reader, writer;
    };
    std::list<Peer> peers_;

public:
    static constexpr std::size_t max_peers = 32;

    template <class Stream> void accept(Stream stream, const PeerFactory& factory) {
        peers_.remove_if([](const Peer& peer) { return peer.open_threads.load() == 0; });
        if (peers_.size() >= max_peers) return;
        auto& peer = peers_.emplace_back();
        peer.handler = factory(peer.outbox);
        auto shared = std::make_shared<Stream>(std::move(stream));
        const auto finish = [&peer, shared] {
            peer.outbox.close();
            shared->interrupt();
            if (peer.open_threads.fetch_sub(1) == 1) peer.handler->on_close();
        };
        peer.writer = std::jthread([&peer, shared, finish](std::stop_token stop) {
            std::stop_callback cancel(stop, [&] { peer.outbox.close(); });
            try {
                rpc::Bytes control, stream_frames;
                std::optional<Clock::time_point> deadline;
                bool stream_due = true;
                while (!stop.stop_requested()) {
                    if (!peer.outbox.wait(control, stream_due, deadline)) break;
                    if (!control.empty() && !shared->write(control)) break;
                    control.clear();
                    if (stream_due) {
                        deadline = peer.handler->stream(stream_frames);
                        if (!stream_frames.empty() && !shared->write(stream_frames)) break;
                        stream_frames.clear();
                    }
                    // Return large one-off buffers instead of keeping their peak.
                    if (control.capacity() > Outbox::control_limit) rpc::Bytes{}.swap(control);
                    if (stream_frames.capacity() > rpc::max_payload_size) rpc::Bytes{}.swap(stream_frames);
                }
            } catch (const std::exception& e) {
                std::cerr << "Local client writer: " << e.what() << '\n';
            }
            finish();
        });
        peer.reader = std::jthread([&peer, shared, finish](std::stop_token stop) {
            std::stop_callback cancel(stop, [&] { shared->interrupt(); });
            try {
                rpc::FrameAssembler assembler;
                std::array<char, 64 * 1024> buffer;
                rpc::Bytes replies;
                while (!stop.stop_requested()) {
                    const auto count = shared->read(buffer.data(), buffer.size());
                    if (count <= 0) break;
                    assembler.feed(buffer.data(), static_cast<std::size_t>(count));
                    while (auto frame = assembler.next()) {
                        if (frame->header.kind != rpc::MessageKind::Request) continue;
                        peer.handler->on_frame(*frame, replies);
                    }
                    if (assembler.failed()) {
                        std::cerr << "Local client: " << assembler.error() << '\n';
                        break;
                    }
                    if (!replies.empty() && !peer.outbox.push(replies)) break;
                }
            } catch (const std::exception& e) {
                std::cerr << "Local client: " << e.what() << '\n';
            }
            finish();
        });
    }

    ~LocalPeers() {
        for (auto& peer : peers_) {
            peer.reader.request_stop();
            peer.writer.request_stop();
        }
        for (auto& peer : peers_) {
            if (peer.reader.joinable()) peer.reader.join();
            if (peer.writer.joinable()) peer.writer.join();
        }
    }
};

} // namespace hantek::service
