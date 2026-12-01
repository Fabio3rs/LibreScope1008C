#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <expected>
#include <functional>
#include <mutex>
#include <new>
#include <optional>
#include <thread>
#include <vector>
#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::recording {

/// Politica de overflow quando a escrita em disco nao acompanha o ritmo de amostragem
enum class QueueOverflowPolicy {
    StopOnOverflow = 0,   ///< Rejeita bloco excedente, define erro BufferOverflow e encerra a gravacao
    DropAndRecordGap = 1, ///< Descarta o bloco excedente, contabiliza no host e sinaliza Flag_GapDetected
    BlockProducer = 2     ///< Bloqueia o produtor aguardando espaco na fila ate timeout
};

// One acquisition callback and one disk writer. The consumer owns its slot
// until the sink returns, so producers never wait for file I/O.
// Capacity is chosen per session: it bounds how long the writer may stall
// (capacity x block duration) before the overflow policy applies. Slots are
// allocated once and their sample vectors keep their capacity across reuse.
class RecordingQueue {
public:
    using Sink = std::function<std::expected<void, core::DeviceError>(const core::SampleBatch&)>;
    static constexpr size_t default_capacity = 1024;
    static constexpr size_t min_capacity = 2;
    static constexpr size_t max_capacity_limit = 4096;
    static constexpr auto default_flush_interval = std::chrono::milliseconds(250);
    struct Statistics {
        size_t peak_size{};
        uint64_t rejected{};
        uint64_t abandoned{};
        uint64_t gaps_detected{};
        uint64_t max_write_ns{};
        uint64_t max_flush_ns{};
        uint64_t max_queue_wait_ns{};
        size_t occupied_slots{};
        size_t in_flight_bytes{};
        size_t retained_bytes{};
        size_t peak_in_flight_bytes{};
    };

    using Flush = std::function<std::expected<void, core::DeviceError>()>;
    // Optional. Runs on the writer thread after each timed flush. Returning true
    // means the sink still holds data in memory (for example an open compressed
    // chunk), so the flush timer is re-armed even if no new block arrives.
    // Without it, the flush timer is armed only by a write, and an idle stream
    // never gets another flush.
    using PendingProbe = std::function<bool()>;
    explicit RecordingQueue(Sink sink, Flush flush = {}, QueueOverflowPolicy policy = QueueOverflowPolicy::StopOnOverflow,
                            size_t capacity = default_capacity,
                            std::chrono::milliseconds flush_interval = default_flush_interval,
                            PendingProbe has_pending = {})
        : sink_(std::move(sink)), flush_(std::move(flush)), has_pending_(std::move(has_pending)), policy_(policy),
          flush_interval_(flush_interval),
          slots_(std::clamp(capacity, min_capacity, max_capacity_limit)), worker_([this] { consume(); }) {}
    ~RecordingQueue() { finish(); }

    void set_overflow_policy(QueueOverflowPolicy policy) noexcept {
        std::lock_guard lock(mutex_);
        policy_ = policy;
    }
    [[nodiscard]] QueueOverflowPolicy overflow_policy() const noexcept {
        std::lock_guard lock(mutex_);
        return policy_;
    }

    void set_block_timeout(std::chrono::milliseconds timeout) noexcept {
        std::lock_guard lock(mutex_);
        block_timeout_ = timeout;
    }
    [[nodiscard]] std::chrono::milliseconds block_timeout() const noexcept {
        std::lock_guard lock(mutex_);
        return block_timeout_;
    }

    // A prefix contains complete channel points only. The physical scan tail
    // belongs to the end of the original hardware window.
    bool submit(const core::SampleBatch& batch, std::optional<size_t> prefix_points = {}) {
        std::unique_lock lock(mutex_);
        if (closing_ || emergency_aborted_ || error_ != core::DeviceError::None) {
            ++statistics_.rejected;
            return false;
        }

        if (size_ == slots_.size()) {
            if (policy_ == QueueOverflowPolicy::BlockProducer) {
                const auto wait_ok = space_available_.wait_for(lock, block_timeout_, [this] {
                    return size_ < slots_.size() || closing_ || emergency_aborted_ || error_ != core::DeviceError::None;
                });
                if (!wait_ok || closing_ || emergency_aborted_ || error_ != core::DeviceError::None || size_ == slots_.size()) {
                    ++statistics_.rejected;
                    if (error_ == core::DeviceError::None && !closing_ && !emergency_aborted_) {
                        error_ = core::DeviceError::BufferOverflow;
                    }
                    return false;
                }
            } else if (policy_ == QueueOverflowPolicy::DropAndRecordGap) {
                ++statistics_.rejected;
                ++statistics_.gaps_detected;
                pending_gap_ = true;
                return false;
            } else { // StopOnOverflow
                ++statistics_.rejected;
                error_ = core::DeviceError::BufferOverflow;
                return false;
            }
        }

        auto& entry = slots_[(head_ + size_) % slots_.size()];
        const auto previous_slot_bytes = entry.retained_bytes ? entry.retained_bytes : empty_slot_bytes_;
        try {
            auto& slot = entry.batch;
            if (prefix_points) {
                slot.copy_metadata_from(batch);
                if (slot.trigger_sample_index && *slot.trigger_sample_index >= *prefix_points)
                    slot.trigger_sample_index.reset();
                slot.trailing_adc_words.clear();
                slot.physical_scan_width = 0;
                auto copy_prefix = [limit = *prefix_points](const auto& source, auto& target) {
                    target.assign(source.begin(), source.begin() + std::min(source.size(), limit));
                };
                for (size_t ch = 0; ch < slot.channels.size(); ++ch) {
                    copy_prefix(batch.channels[ch], slot.channels[ch]);
                    copy_prefix(batch.raw_channels[ch], slot.raw_channels[ch]);
                }
            } else {
                slot = batch;
            }
            if (!slot.host_timestamp_ns) {
                slot.host_timestamp_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
            }

            if (pending_gap_) {
                slot.has_discontinuity = true;
                if (slot.sequence_id <= last_accepted_sequence_) {
                    slot.sequence_id = last_accepted_sequence_ + 2;
                }
                pending_gap_ = false;
            }
            last_accepted_sequence_ = slot.sequence_id;
        } catch (const std::bad_alloc&) {
            entry.retained_bytes = retained_slot_bytes(entry);
            retained_bytes_ = retained_bytes_ - previous_slot_bytes + entry.retained_bytes;
            ++statistics_.rejected;
            error_ = core::DeviceError::BufferOverflow;
            return false;
        }
        entry.enqueued_at = std::chrono::steady_clock::now();
        entry.retained_bytes = retained_slot_bytes(entry);
        retained_bytes_ = retained_bytes_ - previous_slot_bytes + entry.retained_bytes;
        in_flight_bytes_ += entry.retained_bytes;
        statistics_.peak_in_flight_bytes = std::max(statistics_.peak_in_flight_bytes, in_flight_bytes_);
        ++size_;
        statistics_.peak_size = std::max(statistics_.peak_size, size_);
        available_.notify_one();
        return true;
    }

    // Called by the owner after stopping the producer. Drain accepted blocks
    // even when a later submission failed due to a full queue.
    void finish() {
        {
            std::lock_guard lock(mutex_);
            closing_ = true;
        }
        available_.notify_one();
        space_available_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    // Aborta imediatamente a fila de gravacao descartando backlog sem aguardar esvaziamento.
    void emergency_abort(std::optional<core::DeviceError> err = std::nullopt) {
        {
            std::lock_guard lock(mutex_);
            emergency_aborted_ = true;
            if (err) {
                error_ = *err;
            } else if (error_ == core::DeviceError::None) {
                error_ = core::DeviceError::OperationCancelled;
            }
        }
        available_.notify_all();
        space_available_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    [[nodiscard]] core::DeviceError error() const {
        std::lock_guard lock(mutex_);
        return error_;
    }
    [[nodiscard]] Statistics statistics() const {
        std::lock_guard lock(mutex_);
        auto snapshot = statistics_;
        snapshot.occupied_slots = size_;
        snapshot.in_flight_bytes = in_flight_bytes_;
        snapshot.retained_bytes = retained_bytes_;
        return snapshot;
    }
    [[nodiscard]] size_t peak_size() const {
        return statistics().peak_size;
    }
    [[nodiscard]] uint64_t dropped() const {
        const auto stats = statistics();
        return stats.rejected + stats.abandoned;
    }
    [[nodiscard]] size_t size() const {
        std::lock_guard lock(mutex_);
        return size_;
    }
    [[nodiscard]] size_t capacity() const noexcept { return slots_.size(); }
    [[nodiscard]] size_t max_capacity() const noexcept { return slots_.size(); }
    [[nodiscard]] bool empty() const {
        std::lock_guard lock(mutex_);
        return size_ == 0;
    }

    [[nodiscard]] size_t in_flight_bytes() const {
        std::lock_guard lock(mutex_);
        return in_flight_bytes_;
    }

    [[nodiscard]] size_t allocated_memory_bytes() const {
        std::lock_guard lock(mutex_);
        return retained_bytes_;
    }

private:
    struct Slot {
        core::SampleBatch batch;
        std::chrono::steady_clock::time_point enqueued_at;
        size_t retained_bytes{}; // Zero until the first copy into this slot.
    };

    static size_t retained_slot_bytes(const Slot& slot) noexcept {
        const auto& batch = slot.batch;
        size_t bytes = sizeof(Slot) + batch.session_id.capacity() + 1 +
            batch.trailing_adc_words.capacity() * sizeof(core::RawSample);
        for (const auto& channel : batch.channels)
            bytes += channel.capacity() * sizeof(core::VoltageSample);
        for (const auto& channel : batch.raw_channels)
            bytes += channel.capacity() * sizeof(core::RawSample);
        return bytes;
    }

    void abandon_pending() noexcept {
        statistics_.abandoned += size_;
        size_ = 0;
        in_flight_bytes_ = 0;
        space_available_.notify_all();
    }

    void consume() {
        using Clock = std::chrono::steady_clock;
        std::optional<Clock::time_point> deadline;
        std::unique_lock lock(mutex_);
        const auto ready = [this] { return closing_ || emergency_aborted_ || size_ != 0; };
        for (;;) {
            if (emergency_aborted_) {
                abandon_pending();
                return;
            }
            if (deadline) {
                available_.wait_until(lock, *deadline, ready);
                if (emergency_aborted_) {
                    abandon_pending();
                    return;
                }
                if (Clock::now() >= *deadline || (closing_ && !size_)) {
                    lock.unlock();
                    const auto started = Clock::now();
                    auto result = invoke(flush_);
                    const auto elapsed = elapsed_ns(started);
                    const bool still_pending = result && has_pending_ && probe_pending();
                    lock.lock();
                    statistics_.max_flush_ns = std::max(statistics_.max_flush_ns, elapsed);
                    if (emergency_aborted_) {
                        abandon_pending();
                        return;
                    }
                    if (!result) {
                        error_ = result.error();
                        abandon_pending();
                        return;
                    }
                    deadline.reset();
                    if (still_pending && !closing_) deadline = Clock::now() + flush_interval_;
                }
            } else {
                available_.wait(lock, ready);
            }
            if (emergency_aborted_) {
                abandon_pending();
                return;
            }
            if (!size_ && !closing_) continue;
            if (!size_) return;
            const auto& slot = slots_[head_];
            lock.unlock();
            const auto started = Clock::now();
            const auto wait_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                started - slot.enqueued_at).count());
            auto result = invoke(sink_, slot.batch);
            const auto elapsed = elapsed_ns(started);
            lock.lock();
            statistics_.max_write_ns = std::max(statistics_.max_write_ns, elapsed);
            statistics_.max_queue_wait_ns = std::max(statistics_.max_queue_wait_ns, wait_ns);
            if (result) {
                in_flight_bytes_ -= slot.retained_bytes;
                head_ = (head_ + 1) % slots_.size();
                // Restart at slot 0 whenever the queue drains, so only the slots
                // needed by the peak backlog ever grow. A large capacity then
                // costs memory only during the stall that uses it.
                if (--size_ == 0) head_ = 0;
            } else if (!emergency_aborted_) {
                error_ = result.error();
            }
            if (emergency_aborted_ || !result) {
                abandon_pending();
                return;
            }
            space_available_.notify_one();
            if (flush_ && !deadline) deadline = Clock::now() + flush_interval_;
        }
    }

    static uint64_t elapsed_ns(std::chrono::steady_clock::time_point started) noexcept {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - started).count());
    }

    bool probe_pending() noexcept {
        try {
            return has_pending_();
        } catch (...) {
            return true; // Keep polling: the next flush reports any real failure.
        }
    }

    template<class Callback, class... Args>
    static std::expected<void, core::DeviceError> invoke(Callback& callback, const Args&... args) {
        try {
            return callback(args...);
        } catch (const std::bad_alloc&) {
            return std::unexpected(core::DeviceError::BufferOverflow);
        } catch (const std::exception&) {
            return std::unexpected(core::DeviceError::IoError);
        }
    }

    Sink sink_;
    Flush flush_;
    PendingProbe has_pending_;
    QueueOverflowPolicy policy_{QueueOverflowPolicy::StopOnOverflow};
    const std::chrono::milliseconds flush_interval_;
    std::chrono::milliseconds block_timeout_{1000};
    std::vector<Slot> slots_;
    const size_t empty_slot_bytes_{retained_slot_bytes(slots_.front())};
    size_t retained_bytes_{sizeof(*this) + slots_.size() * empty_slot_bytes_};
    mutable std::mutex mutex_;
    std::condition_variable available_;
    std::condition_variable space_available_;
    size_t head_{};
    size_t size_{};
    size_t in_flight_bytes_{};
    Statistics statistics_;
    bool closing_{false};
    bool emergency_aborted_{false};
    bool pending_gap_{false};
    uint64_t last_accepted_sequence_{0};
    core::DeviceError error_{core::DeviceError::None};
    std::thread worker_;
};

} // namespace hantek::recording
