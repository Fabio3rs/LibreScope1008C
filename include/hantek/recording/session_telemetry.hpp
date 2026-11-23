#pragma once

#include <cstdint>
#include <atomic>
#include <chrono>
#include <string>

namespace hantek::recording {

/// Telemetria thread-safe em tempo real para sessões de aquisição e gravação headless
class SessionTelemetry {
public:
    SessionTelemetry();
    SessionTelemetry(const SessionTelemetry& other);
    SessionTelemetry& operator=(const SessionTelemetry& other);
    SessionTelemetry(SessionTelemetry&& other) noexcept;
    SessionTelemetry& operator=(SessionTelemetry&& other) noexcept;

    void reset();

    void record_block(uint32_t samples_in_block, uint32_t bytes_written, uint8_t flags, uint8_t tail_words = 0);
    void record_error(bool is_crc = false);

    [[nodiscard]] uint64_t total_blocks() const noexcept { return total_blocks_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t total_samples() const noexcept { return total_samples_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t trailing_adc_words() const noexcept { return trailing_adc_words_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t total_bytes() const noexcept { return total_bytes_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t gap_count() const noexcept { return gap_count_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t overrun_count() const noexcept { return overrun_count_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t error_count() const noexcept { return error_count_.load(std::memory_order_relaxed); }

    [[nodiscard]] double elapsed_seconds() const noexcept;
    [[nodiscard]] double throughput_mb_per_sec() const noexcept;
    [[nodiscard]] double throughput_ksa_per_sec() const noexcept;

    /// Formata linha de status compacta para console headless (CLI)
    [[nodiscard]] std::string format_status_line() const;

private:
    std::chrono::steady_clock::time_point start_time_;
    std::atomic<uint64_t> total_blocks_{0};
    std::atomic<uint64_t> total_samples_{0};
    std::atomic<uint64_t> trailing_adc_words_{0};
    std::atomic<uint64_t> total_bytes_{0};
    std::atomic<uint64_t> gap_count_{0};
    std::atomic<uint64_t> overrun_count_{0};
    std::atomic<uint64_t> error_count_{0};
};

} // namespace hantek::recording
