#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <condition_variable>
#include <expected>
#include <functional>
#include <mutex>
#include <new>
#include <thread>
#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::recording {

// One acquisition callback and one disk writer. The consumer owns its slot
// until the sink returns, so producers never wait for file I/O.
class RecordingQueue {
public:
    using Sink = std::function<std::expected<void, core::DeviceError>(const core::SampleBatch&)>;
    static constexpr size_t capacity = 8;
    struct Statistics {
        size_t peak_size{};
        uint64_t rejected{};
        uint64_t abandoned{};
    };

    using Flush = std::function<std::expected<void, core::DeviceError>()>;
    explicit RecordingQueue(Sink sink, Flush flush = {})
        : sink_(std::move(sink)), flush_(std::move(flush)), worker_([this] { consume(); }) {}
    ~RecordingQueue() { finish(); }

    // A prefix contains complete channel points only. The physical scan tail
    // belongs to the end of the original hardware window.
    bool submit(const core::SampleBatch& batch, std::optional<size_t> prefix_points = {}) {
        std::lock_guard lock(mutex_);
        if (closing_ || error_ != core::DeviceError::None) {
            ++statistics_.rejected;
            return false;
        }
        if (size_ == capacity) {
            ++statistics_.rejected;
            error_ = core::DeviceError::BufferOverflow;
            return false;
        }
        try {
            auto& slot = slots_[(head_ + size_) % capacity];
            if (prefix_points) {
                slot.sequence_id = batch.sequence_id;
                slot.timestamp_seconds = batch.timestamp_seconds;
                slot.host_timestamp_ns = batch.host_timestamp_ns;
                slot.sample_rate_hz = batch.sample_rate_hz;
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
        } catch (const std::bad_alloc&) {
            ++statistics_.rejected;
            error_ = core::DeviceError::BufferOverflow;
            return false;
        }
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
        if (worker_.joinable()) worker_.join();
    }

    [[nodiscard]] core::DeviceError error() const {
        std::lock_guard lock(mutex_);
        return error_;
    }
    [[nodiscard]] Statistics statistics() const {
        std::lock_guard lock(mutex_);
        return statistics_;
    }
    [[nodiscard]] size_t peak_size() const {
        return statistics().peak_size;
    }
    [[nodiscard]] uint64_t dropped() const {
        const auto stats = statistics();
        return stats.rejected + stats.abandoned;
    }

private:
    void consume() {
        using Clock = std::chrono::steady_clock;
        std::optional<Clock::time_point> deadline;
        std::unique_lock lock(mutex_);
        const auto ready = [this] { return closing_ || size_ != 0; };
        for (;;) {
            if (deadline) {
                available_.wait_until(lock, *deadline, ready);
                if (Clock::now() >= *deadline || (closing_ && !size_)) {
                    lock.unlock();
                    auto result = invoke(flush_);
                    lock.lock();
                    if (!result) {
                        error_ = result.error();
                        statistics_.abandoned += size_;
                        size_ = 0;
                        return;
                    }
                    deadline.reset();
                }
            } else {
                available_.wait(lock, ready);
            }
            if (!size_ && !closing_) continue;
            if (!size_) return;
            const auto& batch = slots_[head_];
            lock.unlock();
            auto result = invoke(sink_, batch);
            lock.lock();
            if (!result) {
                error_ = result.error();
                statistics_.abandoned += size_;
                size_ = 0;
                return;
            }
            head_ = (head_ + 1) % capacity;
            --size_;
            if (flush_ && !deadline) deadline = Clock::now() + std::chrono::milliseconds(250);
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
    std::array<core::SampleBatch, capacity> slots_{};
    mutable std::mutex mutex_;
    std::condition_variable available_;
    size_t head_{};
    size_t size_{};
    Statistics statistics_;
    bool closing_{};
    core::DeviceError error_{core::DeviceError::None};
    std::thread worker_;
};

} // namespace hantek::recording
