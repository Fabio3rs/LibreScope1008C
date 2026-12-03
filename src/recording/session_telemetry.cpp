#include "hantek/recording/session_telemetry.hpp"
#include "hantek/recording/capture_format.hpp"
#include <sstream>
#include <iomanip>

namespace hantek::recording {
namespace {

constexpr double MIN_RATE_ELAPSED_SECONDS = 0.001;
constexpr double BYTES_PER_MIB = 1024.0 * 1024.0;
constexpr double SAMPLES_PER_KILOSAMPLE = 1000.0;

} // namespace

SessionTelemetry::SessionTelemetry() {
    reset();
}

SessionTelemetry::SessionTelemetry(const SessionTelemetry& other) {
    start_time_ = other.start_time_;
    total_blocks_.store(other.total_blocks_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    total_samples_.store(other.total_samples_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    trailing_adc_words_.store(other.trailing_adc_words(), std::memory_order_relaxed);
    total_bytes_.store(other.total_bytes_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    gap_count_.store(other.gap_count_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    overrun_count_.store(other.overrun_count_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    error_count_.store(other.error_count_.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

SessionTelemetry& SessionTelemetry::operator=(const SessionTelemetry& other) {
    if (this != &other) {
        start_time_ = other.start_time_;
        total_blocks_.store(other.total_blocks_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        total_samples_.store(other.total_samples_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        trailing_adc_words_.store(other.trailing_adc_words(), std::memory_order_relaxed);
        total_bytes_.store(other.total_bytes_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        gap_count_.store(other.gap_count_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        overrun_count_.store(other.overrun_count_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        error_count_.store(other.error_count_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    return *this;
}

SessionTelemetry::SessionTelemetry(SessionTelemetry&& other) noexcept 
    : SessionTelemetry(other) {
}

SessionTelemetry& SessionTelemetry::operator=(SessionTelemetry&& other) noexcept {
    return *this = other;
}

void SessionTelemetry::reset() {
    start_time_ = std::chrono::steady_clock::now();
    total_blocks_.store(0, std::memory_order_relaxed);
    total_samples_.store(0, std::memory_order_relaxed);
    trailing_adc_words_.store(0, std::memory_order_relaxed);
    total_bytes_.store(0, std::memory_order_relaxed);
    gap_count_.store(0, std::memory_order_relaxed);
    overrun_count_.store(0, std::memory_order_relaxed);
    error_count_.store(0, std::memory_order_relaxed);
}

void SessionTelemetry::record_block(uint32_t samples_in_block, uint32_t bytes_written, uint8_t flags, uint8_t tail_words) {
    total_blocks_.fetch_add(1, std::memory_order_relaxed);
    total_samples_.fetch_add(samples_in_block, std::memory_order_relaxed);
    trailing_adc_words_.fetch_add(tail_words, std::memory_order_relaxed);
    total_bytes_.fetch_add(bytes_written, std::memory_order_relaxed);

    if (flags & (Flag_GapDetected | Flag_BufferOverrun | Flag_Truncated | Flag_HardwareError)) {
        gap_count_.fetch_add(1, std::memory_order_relaxed);
    }
    if (flags & Flag_BufferOverrun) {
        overrun_count_.fetch_add(1, std::memory_order_relaxed);
    }
}

void SessionTelemetry::record_error([[maybe_unused]] bool is_crc) {
    error_count_.fetch_add(1, std::memory_order_relaxed);
}

double SessionTelemetry::elapsed_seconds() const noexcept {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(now - start_time_).count();
}

double SessionTelemetry::throughput_mb_per_sec() const noexcept {
    double sec = elapsed_seconds();
    if (sec <= MIN_RATE_ELAPSED_SECONDS) {
        return 0.0;
    }
    double bytes = static_cast<double>(total_bytes_.load(std::memory_order_relaxed));
    return (bytes / BYTES_PER_MIB) / sec;
}

double SessionTelemetry::throughput_ksa_per_sec() const noexcept {
    double sec = elapsed_seconds();
    if (sec <= MIN_RATE_ELAPSED_SECONDS) {
        return 0.0;
    }
    double samples = static_cast<double>(total_samples_.load(std::memory_order_relaxed));
    return (samples / SAMPLES_PER_KILOSAMPLE) / sec;
}

std::string SessionTelemetry::format_status_line() const {
    std::ostringstream ss;
    double sec = elapsed_seconds();
    double mb = static_cast<double>(total_bytes_.load(std::memory_order_relaxed)) / BYTES_PER_MIB;

    ss << "[" << std::fixed << std::setprecision(1) << sec << "s] "
       << "Blocks: " << total_blocks_.load(std::memory_order_relaxed) << " | "
       << "Samples: " << total_samples_.load(std::memory_order_relaxed) << " | "
       << "Size: " << std::fixed << std::setprecision(2) << mb << " MB ("
       << std::setprecision(2) << throughput_mb_per_sec() << " MB/s, "
       << std::setprecision(1) << throughput_ksa_per_sec() << " kSa/s) | "
       << "Gaps: " << gap_count_.load(std::memory_order_relaxed) << " | "
       << "Overruns: " << overrun_count_.load(std::memory_order_relaxed) << " | "
       << "Errors: " << error_count_.load(std::memory_order_relaxed);

    return ss.str();
}

} // namespace hantek::recording
