#pragma once

#include <algorithm>
#include <array>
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

    explicit RecordingQueue(Sink sink) : sink_(std::move(sink)), worker_([this] { consume(); }) {}
    ~RecordingQueue() { finish(); }

    bool submit(const core::SampleBatch& batch) {
        std::lock_guard lock(mutex_);
        if (closing_ || error_ != core::DeviceError::None) {
            ++dropped_;
            return false;
        }
        if (size_ == capacity) {
            ++dropped_;
            error_ = core::DeviceError::BufferOverflow;
            return false;
        }
        try {
            slots_[(head_ + size_) % capacity] = batch;
        } catch (const std::bad_alloc&) {
            ++dropped_;
            error_ = core::DeviceError::BufferOverflow;
            return false;
        }
        ++size_;
        peak_size_ = std::max(peak_size_, size_);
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
    [[nodiscard]] size_t peak_size() const {
        std::lock_guard lock(mutex_);
        return peak_size_;
    }
    [[nodiscard]] uint64_t dropped() const {
        std::lock_guard lock(mutex_);
        return dropped_;
    }

private:
    void consume() {
        std::unique_lock lock(mutex_);
        for (;;) {
            available_.wait(lock, [this] { return closing_ || size_ != 0; });
            if (!size_) return;
            const auto& batch = slots_[head_];
            lock.unlock();
            auto result = write(batch);
            lock.lock();
            if (!result) {
                error_ = result.error();
                dropped_ += size_;
                size_ = 0;
                return;
            }
            head_ = (head_ + 1) % capacity;
            --size_;
        }
    }

    std::expected<void, core::DeviceError> write(const core::SampleBatch& batch) {
        try {
            return sink_(batch);
        } catch (const std::bad_alloc&) {
            return std::unexpected(core::DeviceError::BufferOverflow);
        } catch (const std::exception&) {
            return std::unexpected(core::DeviceError::IoError);
        }
    }

    Sink sink_;
    std::array<core::SampleBatch, capacity> slots_{};
    mutable std::mutex mutex_;
    std::condition_variable available_;
    size_t head_{};
    size_t size_{};
    size_t peak_size_{};
    bool closing_{};
    core::DeviceError error_{core::DeviceError::None};
    uint64_t dropped_{};
    std::thread worker_;
};

} // namespace hantek::recording
