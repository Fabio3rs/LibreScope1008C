#pragma once

#include "hantek/service/ipc_limits.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <iostream>
#include <list>
#include <memory>
#include <string>
#include <thread>

namespace hantek::service {

using RequestHandler = std::function<void(const std::string&, std::string&)>;
void listen_local(const std::string& name, const std::atomic_bool& running, const RequestHandler& handle);

// Each peer owns its stream. A stalled reader cannot delay the acquisition
// worker or another client. Destruction requests stop and joins every peer.
class LocalPeers {
    struct Peer {
        std::atomic_bool done{};
        std::jthread thread;
    };
    std::list<Peer> peers_;
public:
    template<class Stream>
    void accept(Stream stream, const RequestHandler& handle) {
        peers_.remove_if([](const Peer& peer) { return peer.done.load(); });
        if (peers_.size() >= 32) return;
        auto& peer = peers_.emplace_back();
        peer.thread = std::jthread([stream = std::move(stream), &handle, &peer](std::stop_token stop) mutable {
            std::stop_callback cancel(stop, [&] { stream.interrupt(); });
            try {
                std::array<char, 4096> buffer;
                std::string line;
                std::string reply;
                while (!stop.stop_requested()) {
                    auto count = stream.read(buffer.data(), buffer.size());
                    if (count <= 0) break;
                    for (int i = 0; i < count; ++i) {
                        if (buffer[i] == '\n') {
                            reply.clear();
                            handle(line, reply);
                            if (!stream.write(reply)) { peer.done = true; return; }
                            if (reply.capacity() > max_reply_bytes) std::string{}.swap(reply);
                            line.clear();
                        } else {
                            line += buffer[i];
                            if (line.size() >= 4096) { peer.done = true; return; }
                        }
                    }
                }
            } catch (const std::exception& e) {
                std::cerr << "Local client: " << e.what() << '\n';
            }
            peer.done = true;
        });
    }
    ~LocalPeers() {
        for (auto& peer : peers_) peer.thread.request_stop();
    }
};
}
