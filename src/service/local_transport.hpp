#pragma once
// Byte transport for the local service: one full-duplex stream per client.
//
// The transport knows frames only through FrameAssembler; what a frame means
// is up to the PeerHandler. Each client gets two threads, so a client that
// stops reading cannot block the acquisition, the recording or another client:
//  - the reader thread decodes requests and writes their responses itself, so
//    a reply leaves without a thread hand-off. When the client stops reading,
//    that write blocks and no further requests are read (backpressure; memory
//    stays bounded by one batch of replies);
//  - the writer thread sends events and stream frames. It produces them only
//    when it is about to send, from the newest data, so stale previews are
//    never queued or serialized.
// Both threads write under one mutex, so frames never interleave.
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

// Wakes a connection's writer thread when stream data may be available.
class Outbox {
public:
    void wake() {
        std::scoped_lock lock(mutex_);
        stream_ = true;
        ready_.notify_all();
    }
    void close() {
        std::scoped_lock lock(mutex_);
        closed_ = true;
        ready_.notify_all();
    }
    [[nodiscard]] bool closed() const {
        std::scoped_lock lock(mutex_);
        return closed_;
    }
    // Writer side: waits for a wake-up or the deadline. Returns false when closed.
    bool wait(std::optional<Clock::time_point> deadline) {
        std::unique_lock lock(mutex_);
        const auto ready = [&] { return closed_ || stream_; };
        if (deadline) {
            ready_.wait_until(lock, *deadline, ready);
        } else {
            ready_.wait(lock, ready);
        }
        stream_ = false;
        return !closed_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    bool stream_{false};
    bool closed_{false};
};

// Protocol side of one connection.
class PeerHandler {
public:
    virtual ~PeerHandler() = default;
    // Reader thread: handle one request frame, appending responses to `out`.
    virtual void on_frame(const rpc::FrameView& frame, rpc::Bytes& out) = 0;
    // Writer thread: append due events and stream frames to `out`. Returns when
    // the next frame may be due if the handler is rate limited.
    virtual std::optional<Clock::time_point> stream(rpc::Bytes& out) = 0;
    virtual void on_close() {}
};

using PeerFactory = std::function<std::shared_ptr<PeerHandler>(Outbox&)>;

void listen_local(const std::string& name, const std::atomic_bool& running, const PeerFactory& factory);

class LocalPeers {
    struct Peer {
        Outbox outbox;
        std::mutex write_mutex;
        std::shared_ptr<PeerHandler> handler;
        std::atomic_int open_threads{2};
        std::jthread reader, writer;
    };
    std::list<Peer> peers_;

public:
    static constexpr std::size_t max_peers = 32;

    template <class Stream> void accept(Stream stream, const PeerFactory& factory) {
        peers_.remove_if([](const Peer& peer) { return peer.open_threads.load() == 0; });
        if (peers_.size() >= max_peers) {
            return;
        }
        auto& peer = peers_.emplace_back();
        peer.handler = factory(peer.outbox);
        auto shared = std::make_shared<Stream>(std::move(stream));
        const auto finish = [&peer, shared] {
            peer.outbox.close();
            shared->interrupt();
            if (peer.open_threads.fetch_sub(1) == 1) {
                peer.handler->on_close();
            }
        };
        const auto send = [&peer, shared](rpc::Bytes &bytes) {
            std::scoped_lock lock(peer.write_mutex);
            const bool sent = shared->write(bytes);
            bytes.clear();
            // Return large one-off buffers instead of keeping their peak.
            if (bytes.capacity() > rpc::max_payload_size) {
                rpc::Bytes{}.swap(bytes);
            }
            return sent;
        };
        peer.writer = std::jthread([&peer, send, finish](std::stop_token stop) {
            std::stop_callback cancel(stop, [&] { peer.outbox.close(); });
            try {
                rpc::Bytes frames;
                std::optional<Clock::time_point> deadline;
                // A new subscription or the first change is sent at once.
                while (!stop.stop_requested() && peer.outbox.wait(deadline)) {
                    deadline = peer.handler->stream(frames);
                    if (!frames.empty() && !send(frames)) {
                        break;
                    }
                }
            } catch (const std::exception& e) {
                std::cerr << "Local client writer: " << e.what() << '\n';
            }
            finish();
        });
        peer.reader = std::jthread([&peer, shared, send, finish](std::stop_token stop) {
            std::stop_callback cancel(stop, [&] { shared->interrupt(); });
            try {
                rpc::FrameAssembler assembler;
                constexpr int PEER_READ_BUFFER_BYTES = 64 * 1024;
                std::array<char, PEER_READ_BUFFER_BYTES> buffer;
                rpc::Bytes replies;
                bool open = true;
                while (open && !stop.stop_requested()) {
                    const auto count = shared->read(buffer.data(), buffer.size());
                    if (count <= 0) {
                        break;
                    }
                    assembler.feed(buffer.data(), static_cast<std::size_t>(count));
                    while (open) {
                        auto frame = assembler.next();
                        if (!frame) {
                            break;
                        }
                        if (frame->header.kind != rpc::MessageKind::Request) {
                            continue;
                        }
                        peer.handler->on_frame(*frame, replies);
                        // Answer large batches as they grow instead of buffering them all.
                        if (replies.size() >= rpc::max_payload_size) {
                            open = send(replies);
                        }
                    }
                    if (assembler.failed()) {
                        std::cerr << "Local client: " << assembler.error() << '\n';
                        break;
                    }
                    if (open && !replies.empty()) {
                        open = send(replies);
                    }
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
            if (peer.reader.joinable()) {
                peer.reader.join();
            }
            if (peer.writer.joinable()) {
                peer.writer.join();
            }
        }
    }
};

} // namespace hantek::service
