#pragma once

#include <vector>
#include <deque>
#include <span>
#include <string>
#include <sstream>
#include <iomanip>
#include <expected>
#include <algorithm>
#include <chrono>
#include <atomic>
#include "hantek/protocol/transport.hpp"
#include "hantek/core/errors.hpp"

namespace hantek::protocol {

struct ReplayTransaction {
    uint32_t reference_frame{0};
    double timestamp{0.0};
    std::vector<uint8_t> expected_tx;
    std::vector<uint8_t> response_rx;
    std::string description;
    std::chrono::milliseconds response_delay{}; // elapsed trace time before this response
};

/**
 * @brief Transporte USB determinístico para reprodução de traces reais (.pcapng)
 * 
 * Permite testar o driver e a máquina de estados USB de forma estrita ou tolerante,
 * verificando cada byte transmitido (Bulk OUT) e fornecendo as respostas reais (Bulk IN).
 */
class CaptureReplayTransport : public ITransport {
public:
    explicit CaptureReplayTransport(bool strict_mode = true)
        : strict_mode_(strict_mode) {}

    [[nodiscard]] Clock::time_point monotonic_now() const noexcept override {
        return Clock::time_point(std::chrono::milliseconds(elapsed_ms_.load()));
    }

    void add_transaction(ReplayTransaction tx) {
        transactions_.push_back(std::move(tx));
    }

    void add_transaction(uint32_t frame, std::vector<uint8_t> tx, std::vector<uint8_t> rx, std::string desc = "") {
        transactions_.push_back(ReplayTransaction{
            .reference_frame = frame,
            .timestamp = 0.0,
            .expected_tx = std::move(tx),
            .response_rx = std::move(rx),
            .description = std::move(desc)
        });
    }

    std::expected<void, core::DeviceError> write_bulk(
        std::span<const uint8_t> data,
        [[maybe_unused]] uint32_t timeout_ms = DEFAULT_BULK_TIMEOUT_MS
    ) override {
        if (simulate_disconnect_) {
            return std::unexpected(core::DeviceError::DeviceNotFound);
        }
        if (simulate_timeout_) {
            return std::unexpected(core::DeviceError::Timeout);
        }

        if (strict_mode_ && !pending_rx_.empty()) {
            divergence_error_ = "New command before consuming the previous response";
            return std::unexpected(core::DeviceError::CommunicationFailed);
        }
        if (tx_index_ >= transactions_.size()) {
            divergence_error_ = "Comando TX inesperado alem do trace: index=" + std::to_string(tx_index_) +
                                ", opcode=0x" + hex_byte(data.empty() ? 0 : data[0]);
            if (strict_mode_) {
                return std::unexpected(core::DeviceError::CommunicationFailed);
            }
        } else {
            const auto& expected = transactions_[tx_index_];
            if (strict_mode_) {
                if (data.size() != expected.expected_tx.size()) {
                    divergence_error_ = "Tamanho TX divergente no indice " + std::to_string(tx_index_) +
                                        " (frame " + std::to_string(expected.reference_frame) + "): esperado " +
                                        std::to_string(expected.expected_tx.size()) + " bytes, recebido " +
                                        std::to_string(data.size()) + " bytes";
                    return std::unexpected(core::DeviceError::CommunicationFailed);
                }
                for (size_t i = 0; i < data.size(); ++i) {
                    if (data[i] != expected.expected_tx[i]) {
                        divergence_error_ = "Byte TX divergente no indice " + std::to_string(tx_index_) +
                                            " (frame " + std::to_string(expected.reference_frame) + ") offset " +
                                            std::to_string(i) + ": esperado 0x" + hex_byte(expected.expected_tx[i]) +
                                            ", recebido 0x" + hex_byte(data[i]);
                        return std::unexpected(core::DeviceError::CommunicationFailed);
                    }
                }
            }
            // Enfileira resposta para a proxima chamada de read_bulk
            pending_rx_.push_back(tx_index_);
            tx_index_++;
        }

        recorded_tx_writes_.emplace_back(data.begin(), data.end());
        return {};
    }

    std::expected<size_t, core::DeviceError> read_bulk(
        std::span<uint8_t> buffer,
        [[maybe_unused]] uint32_t timeout_ms = DEFAULT_BULK_TIMEOUT_MS
    ) override {
        if (simulate_disconnect_) {
            return std::unexpected(core::DeviceError::DeviceNotFound);
        }
        if (simulate_timeout_) {
            return std::unexpected(core::DeviceError::Timeout);
        }

        if (pending_rx_.empty()) {
            return std::unexpected(core::DeviceError::Timeout);
        }

        const auto& tx = transactions_[pending_rx_.front()];
        const auto& resp = tx.response_rx;
        pending_rx_.pop_front();

        if (tx.response_delay.count() > 0) {
            elapsed_ms_.fetch_add(tx.response_delay.count());
        }
        if (strict_mode_ && resp.size() > buffer.size()) {
            divergence_error_ = "Receive buffer too small for trace response";
            return std::unexpected(core::DeviceError::BufferOverflow);
        }
        size_t copy_bytes = std::min(buffer.size(), resp.size());
        std::copy_n(resp.data(), copy_bytes, buffer.data());
        return copy_bytes;
    }

    void set_simulate_timeout(bool enable) noexcept { simulate_timeout_ = enable; }
    void set_simulate_disconnect(bool enable) noexcept { simulate_disconnect_ = enable; }

    [[nodiscard]] const std::string& last_divergence_error() const noexcept { return divergence_error_; }
    [[nodiscard]] size_t current_tx_index() const noexcept { return tx_index_; }
    [[nodiscard]] size_t total_transactions() const noexcept { return transactions_.size(); }
    [[nodiscard]] const std::vector<std::vector<uint8_t>>& recorded_tx_writes() const noexcept { return recorded_tx_writes_; }

    [[nodiscard]] bool complete() const noexcept {
        return tx_index_ == transactions_.size() && pending_rx_.empty() && divergence_error_.empty();
    }

    void reset() {
        tx_index_ = 0;
        elapsed_ms_ = 0;
        pending_rx_.clear();
        recorded_tx_writes_.clear();
        divergence_error_.clear();
        simulate_timeout_ = false;
        simulate_disconnect_ = false;
    }

private:
    static std::string hex_byte(uint8_t b) {
        std::ostringstream ss;
        ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
        return ss.str();
    }

    std::atomic<std::chrono::milliseconds::rep> elapsed_ms_{0};
    bool strict_mode_{true};
    bool simulate_timeout_{false};
    bool simulate_disconnect_{false};
    size_t tx_index_{0};
    std::string divergence_error_;
    std::vector<ReplayTransaction> transactions_;
    std::deque<size_t> pending_rx_;
    std::vector<std::vector<uint8_t>> recorded_tx_writes_;
};

} // namespace hantek::protocol
