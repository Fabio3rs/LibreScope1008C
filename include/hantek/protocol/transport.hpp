#pragma once

#include <algorithm>

#include <cstdint>
#include <span>
#include <chrono>
#include <vector>
#include <deque>
#include <expected>
#include "hantek/core/errors.hpp"

namespace hantek::protocol {

class ITransport {
public:
    virtual ~ITransport() = default;

    // Live transfers use elapsed wall time for protocol deadlines. A trace
    // can supply its own monotonic clock to reproduce the captured schedule.
    using Clock = std::chrono::steady_clock;
    [[nodiscard]] virtual Clock::time_point monotonic_now() const noexcept { return Clock::now(); }

    virtual std::expected<void, core::DeviceError> write_bulk(
        std::span<const uint8_t> data,
        uint32_t timeout_ms = 1000
    ) = 0;

    virtual std::expected<size_t, core::DeviceError> read_bulk(
        std::span<uint8_t> buffer,
        uint32_t timeout_ms = 1000
    ) = 0;
};

// Mock de Transporte para testes unitários do protocolo sem hardware físico
class MockTransport : public ITransport {
public:
    [[nodiscard]] Clock::time_point monotonic_now() const noexcept override { return {}; }
    std::vector<std::vector<uint8_t>> recorded_writes;
    std::deque<std::vector<uint8_t>> response_queue;

    std::expected<void, core::DeviceError> write_bulk(
        std::span<const uint8_t> data,
        [[maybe_unused]] uint32_t timeout_ms = 1000
    ) override {
        recorded_writes.emplace_back(data.begin(), data.end());
        return {};
    }

    std::expected<size_t, core::DeviceError> read_bulk(
        std::span<uint8_t> buffer,
        [[maybe_unused]] uint32_t timeout_ms = 1000
    ) override {
        if (response_queue.empty()) {
            return std::unexpected(core::DeviceError::Timeout);
        }

        auto resp = std::move(response_queue.front());
        response_queue.pop_front();

        size_t count = std::min(buffer.size(), resp.size());
        std::copy_n(resp.data(), count, buffer.data());
        return count;
    }

    void queue_response(std::vector<uint8_t> bytes) {
        response_queue.push_back(std::move(bytes));
    }

    void reset() {
        recorded_writes.clear();
        response_queue.clear();
    }
};

} // namespace hantek::protocol
