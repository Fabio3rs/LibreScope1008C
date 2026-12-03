#pragma once
#include <stop_token>

#include "hantek/core/device.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/protocol/transport.hpp"
#include "hantek/dsp/decimation.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <deque>
#include <memory>
#include <vector>
#include <new>
#include <type_traits>
#include <utility>
#include <optional>
#include <string>
#include <string_view>
#include <condition_variable>
#include <mutex>
#include <ostream>

namespace hantek::service {

inline double configured_channel_rate_hz(std::string_view device, core::AcquisitionMode mode,
                                         core::SampleRateCode rate, uint8_t channels) {
    if (device == "sim") {
        return core::aggregate_sample_rate_hz(rate);
    }
    if (mode == core::AcquisitionMode::Triggered) {
        return protocol::triggered_channel_rate_hz(rate, channels);
    }
    return protocol::continuous_channel_rate_hz(mode, rate, channels);
}

inline std::filesystem::path argument_path(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

[[nodiscard]] inline bool same_channel_configuration(const core::SampleBatch& before,
                                                     const core::SampleBatch& after, size_t channel) noexcept {
    if (channel >= before.transforms.size()) {
        return false;
    }
    const auto& a = before.transforms[channel];
    const auto& b = after.transforms[channel];
    return before.configuration_segment_id == after.configuration_segment_id &&
           before.sample_rate_hz == after.sample_rate_hz &&
           before.channel_skew_ns[channel] == after.channel_skew_ns[channel] &&
           a.unit == b.unit && a.probe_attenuation == b.probe_attenuation &&
           a.cal_gain == b.cal_gain && a.cal_zero == b.cal_zero &&
           a.v_per_lsb == b.v_per_lsb && a.cal_offset == b.cal_offset && a.inverted == b.inverted;
}

[[nodiscard]] inline bool contiguous_sample_batches(const core::SampleBatch& before, const core::SampleBatch& after,
                               size_t channel) {
    // LSREC playback uses a host stamp as timestamp_seconds. Legacy AMR
    // playback advances on the sample axis and supplies no host stamp here.
    const bool replay_host_timing = after.source == core::SignalSource::RecordingReplay &&
        after.time_quality == core::TimeQuality::InterpolatedOrInferred &&
        (before.host_timestamp_ns || after.host_timestamp_ns);
    if (before.source != after.source || before.session_id != after.session_id ||
        before.utc_anchor_ns != after.utc_anchor_ns || before.time_quality != after.time_quality ||
        after.time_quality == core::TimeQuality::HostMonotonic || replay_host_timing ||
        after.has_gap_before() ||
        before.trigger_sample_index || after.trigger_sample_index ||
        !same_channel_configuration(before, after, channel) || !after.is_sample_rate_valid() ||
        before.sample_count(channel) == 0 || after.sample_count(channel) == 0 ||
        !before.trailing_adc_words.empty()) {
        return false;
    }
    if (after.sequence_id <= before.sequence_id || after.sequence_id - before.sequence_id != 1 ||
        after.timestamp_seconds <= before.timestamp_seconds) {
        return false;
    }
    constexpr double CONTINUITY_TOLERANCE_SAMPLES = 0.25;
    return std::abs((after.timestamp_seconds - before.timestamp_seconds) * after.sample_rate_hz -
                    static_cast<double>(before.sample_count(channel))) < CONTINUITY_TOLERANCE_SAMPLES;
}

struct RecordingDiagnostics {
    size_t peak_queue_blocks{};
    uint64_t rejected_blocks{};
    uint64_t abandoned_blocks{};
    uint64_t sequence_gaps{};
    uint64_t flagged_overruns{};
    size_t unpublished_usb_bytes{};
    uint64_t writer_accepted_blocks{};
    size_t cancelled_window_bytes{};
    uint64_t preview_dropped_frames{};
    size_t in_flight_bytes{};
    size_t queue_capacity{};
    std::string overflow_policy{};
    uint64_t max_write_ns{};
    uint64_t max_flush_ns{};
    uint64_t max_queue_wait_ns{};
    uint64_t max_rotation_ns{};
    size_t occupied_queue_blocks{};
    size_t retained_queue_bytes{};
    size_t peak_in_flight_bytes{};
    unsigned flush_ms{};
};

// Retained blocks are immutable once published and shared by pointer. Readers
// take references under the lock and copy samples after releasing it, so the
// acquisition thread only waits for pointer bookkeeping, never for a reader
// copy. Only blocks never handed out to readers can become spare buffers.
class AcquisitionHistory {
    struct BlockCharge {
        explicit BlockCharge(std::shared_ptr<std::atomic_size_t> total) : total(std::move(total)) {}
        ~BlockCharge() { uncharge(); }

        void uncharge() noexcept {
            total->fetch_sub(std::exchange(bytes, 0), std::memory_order_relaxed);
        }
        void charge(size_t amount) noexcept {
            bytes = amount;
            total->fetch_add(amount, std::memory_order_relaxed);
        }

        std::shared_ptr<std::atomic_size_t> total;
        size_t bytes{};
    };

    struct RetainedBlock {
        explicit RetainedBlock(std::shared_ptr<std::atomic_size_t> total) : accounting(std::move(total)) {}

        // Members are destroyed in reverse order. Keep the charge until the
        // sample buffers have been released, including after a reader detaches.
        BlockCharge accounting;
        core::SampleBatch batch;
        bool shared_with_reader{};
    };

public:
    static constexpr size_t default_budget = 16 * 1024 * 1024;
    static constexpr size_t max_query_blocks = 128;
    static constexpr size_t max_spare_blocks = 8;

    explicit AcquisitionHistory(size_t budget = default_budget) : budget_(budget) {}

    struct Status {
        size_t budget{}, bytes{}, peak_bytes{}, blocks{};
        size_t spare_pool_blocks{}, retained_bytes{};
        uint64_t evicted{}, missed{}, generation{};
        double retained_duration_sec{0.0};
        std::optional<uint64_t> first, last;
        size_t spare_bytes{}, detached_bytes{};
    };

    // A new generation can change channel geometry, so spare buffers sized for
    // the previous session are released instead of being reused. They are
    // destroyed after the lock is released.
    void reset(size_t budget) {
        std::deque<std::shared_ptr<RetainedBlock>> released;
        decltype(spares_) spares;
        std::scoped_lock lock(mutex_);
        released.swap(blocks_);
        spares.swap(spares_);
        spare_count_ = 0;
        bytes_ = peak_bytes_ = evicted_ = 0;
        retained_duration_sec_ = 0;
        last_published_sequence_.reset();
        missed_.store(0, std::memory_order_relaxed);
        budget_ = budget;
        generation_.fetch_add(1, std::memory_order_relaxed);
    }

    [[nodiscard]] uint64_t generation() const noexcept {
        return generation_.load(std::memory_order_relaxed);
    }

    void publish(const core::SampleBatch& batch) {
        const auto required = block_bytes(batch, false);
        std::shared_ptr<RetainedBlock> slot;
        uint64_t publish_generation{};
        {
            std::scoped_lock lock(mutex_);
            if (!budget_) {
                return;
            }
            // A reader can keep a block alive after reset or eviction.
            // Reject before copying if evicting every active block would still be insufficient.
            if ((last_published_sequence_ && batch.sequence_id <= *last_published_sequence_) ||
                required > budget_ || (!spare_count_ && !fits(required, bytes_))) {
                missed_.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            publish_generation = generation();
            if (spare_count_) {
                slot = std::move(spares_[--spare_count_]);
            } else if (!blocks_.empty() && !blocks_.front()->shared_with_reader && !fits(required) &&
                       fits(required, blocks_.front()->accounting.bytes)) {
                slot = std::move(blocks_.front());
                blocks_.pop_front();
                bytes_ -= slot->accounting.bytes;
                retained_duration_sec_ -= block_duration(slot->batch);
                ++evicted_;
            }
            // The producer copies into a single staging block outside the
            // lock. Charge its final capacity when it enters retained history.
            if (slot) {
                slot->accounting.uncharge();
            }
        }
        try {
            if (!slot) {
                slot = std::make_shared<RetainedBlock>(retained_bytes_);
            }
            copy_fitted(slot->batch, batch);
        } catch (const std::bad_alloc&) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const auto used = block_bytes(slot->batch, true);
        std::unique_lock lock(mutex_);
        if (publish_generation != generation()) {
            return;
        }
        if (used > budget_) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        while (spare_count_ && !fits(used)) {
            auto discarded = std::move(spares_[--spare_count_]);
            lock.unlock();
            discarded.reset();
            lock.lock();
            if (publish_generation != generation()) {
                return;
            }
        }
        if ((last_published_sequence_ && batch.sequence_id <= *last_published_sequence_) || !can_admit(used)) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        while (!blocks_.empty() && !fits(used)) {
            evict_front(used);
        }
        try {
            blocks_.push_back(slot);
        } catch (const std::bad_alloc&) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        slot->accounting.charge(used);
        last_published_sequence_ = batch.sequence_id;
        bytes_ += used;
        retained_duration_sec_ += block_duration(slot->batch);
        peak_bytes_ = std::max(peak_bytes_, bytes_);
    }

    [[nodiscard]] Status status() const {
        std::scoped_lock lock(mutex_);
        Status result{budget_, bytes_, peak_bytes_, blocks_.size(), spare_count_, retained_bytes_->load(std::memory_order_relaxed),
                      evicted_, missed_.load(std::memory_order_relaxed), generation(), 0.0, {}, {}};
        for (size_t i = 0; i < spare_count_; ++i) {
            result.spare_bytes += spares_[i]->accounting.bytes;
        }
        result.detached_bytes = result.retained_bytes - bytes_ - result.spare_bytes;
        if (!blocks_.empty()) {
            const auto& front = blocks_.front()->batch;
            const auto& back = blocks_.back()->batch;
            result.first = front.sequence_id;
            result.last = back.sequence_id;
            result.retained_duration_sec = std::max(0.0, retained_duration_sec_);
        }
        return result;
    }

    using BlockRange = std::vector<std::optional<core::SampleBatch>>;
    using SharedBlocks = std::vector<std::shared_ptr<const core::SampleBatch>>;

    // Blocks absent from the history are null. The pointers stay valid after
    // eviction; the history never mutates a block that a reader can see.
    [[nodiscard]] std::optional<SharedBlocks> share_range(uint64_t generation, uint64_t first, size_t count) const {
        if (count == 0 || count > max_query_blocks ||
            count - 1 > UINT64_MAX - first) {
            return std::nullopt;
        }
        SharedBlocks result(count);
        std::scoped_lock lock(mutex_);
        if (generation != this->generation()) {
            return std::nullopt;
        }
        auto it = std::ranges::lower_bound(blocks_, first, {}, sequence_of);
        for (size_t index = 0; index < count && it != blocks_.end(); ++index) {
            if ((*it)->batch.sequence_id == first + index) {
                (*it)->shared_with_reader = true;
                result[index] = std::shared_ptr<const core::SampleBatch>(*it, &(*it)->batch);
                ++it;
            }
        }
        return result;
    }

    [[nodiscard]] std::optional<BlockRange> read_range(uint64_t generation, uint64_t first, size_t count) const {
        auto shared = share_range(generation, first, count);
        if (!shared) {
            return std::nullopt;
        }
        BlockRange result(shared->size());
        for (size_t index = 0; index < shared->size(); ++index) {
            if ((*shared)[index]) {
                result[index] = *(*shared)[index];
            }
        }
        return result;
    }

    [[nodiscard]] std::vector<float> read_continuous_channel_span(uint64_t generation, uint64_t first_seq,
                                                                  size_t count, size_t channel,
                                                                  bool& is_continuous) const {
        is_continuous = false;
        if (channel >= core::SampleBatch::CHANNEL_SLOTS) {
            return {};
        }
        auto shared = share_range(generation, first_seq, count);
        if (!shared) {
            return {};
        }
        size_t points = 0;
        const core::SampleBatch* prev = nullptr;
        for (const auto& block : *shared) {
            if (!block || block->channels[channel].empty() ||
                block->channels[channel].size() !=
                    block->sample_count(channel)) {
                return {};
            }
            // A gap flag on the first block describes data before the span.
            if (prev && !contiguous_sample_batches(*prev, *block, channel)) {
                return {};
            }
            points += block->channels[channel].size();
            prev = block.get();
        }
        std::vector<float> samples;
        samples.reserve(points);
        for (const auto& block : *shared) {
            const auto& data = block->channels[channel];
            samples.insert(samples.end(), data.begin(), data.end());
        }
        is_continuous = true;
        return samples;
    }

private:
    static uint64_t sequence_of(const std::shared_ptr<RetainedBlock>& block) noexcept {
        return block->batch.sequence_id;
    }

    // Reuse spare capacity, but release buffers far larger than the new block
    // so a previous wide configuration cannot inflate the accounted bytes.
    static void copy_fitted(core::SampleBatch& slot, const core::SampleBatch& batch) {
        const auto discard_excess = [](auto &target, size_t incoming) {
            constexpr int CAPACITY_SLACK_DIVISOR = 4;
            constexpr int CAPACITY_SLACK_ELEMENTS = 64;
            if (target.capacity() > incoming + incoming / CAPACITY_SLACK_DIVISOR + CAPACITY_SLACK_ELEMENTS) {
                std::decay_t<decltype(target)>{}.swap(target);
            }
        };
        for (size_t ch = 0; ch < slot.channels.size(); ++ch) {
            discard_excess(slot.channels[ch], batch.channels[ch].size());
            discard_excess(slot.raw_channels[ch], batch.raw_channels[ch].size());
        }
        discard_excess(slot.trailing_adc_words, batch.trailing_adc_words.size());
        discard_excess(slot.session_id, batch.session_id.size());
        slot = batch;
    }

    [[nodiscard]] bool fits(size_t incoming, size_t reclaimable = 0) const noexcept {
        return retained_bytes_->load(std::memory_order_relaxed) - reclaimable <= budget_ - incoming;
    }

    [[nodiscard]] bool can_admit(size_t incoming) const noexcept {
        if (fits(incoming)) {
            return true;
        }
        size_t reclaimable = 0;
        // The mutex prevents new readers from taking references. Existing
        // readers may release references while checking, which only frees space.
        for (const auto& block : blocks_) {
            if (block.use_count() == 1) {
                reclaimable += block->accounting.bytes;
                if (fits(incoming, reclaimable)) {
                    return true;
                }
            }
        }
        return false;
    }

    void evict_front(size_t incoming) {
        auto block = std::move(blocks_.front());
        blocks_.pop_front();
        bytes_ -= block->accounting.bytes;
        retained_duration_sec_ -= block_duration(block->batch);
        ++evicted_;
        if (!block->shared_with_reader && spare_count_ < max_spare_blocks &&
            fits(incoming)) {
            spares_[spare_count_++] = std::move(block);
        }
    }

    static double block_duration(const core::SampleBatch& batch) {
        if (!batch.is_sample_rate_valid()) {
            return 0;
        }
        size_t points = 0;
        for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
            points = std::max(points, batch.sample_count(ch));
        }
        const double duration = static_cast<double>(points) / batch.sample_rate_hz;
        return std::isfinite(duration) ? duration : 0;
    }

    static size_t block_bytes(const core::SampleBatch& batch, bool capacity) {
        auto size = [capacity](const auto& data) {
            return (capacity ? data.capacity() : data.size()) * sizeof(typename std::decay_t<decltype(data)>::value_type);
        };
        size_t total = sizeof(batch) + size(batch.session_id) + 1;
        for (const auto &channel : batch.channels) {
            total += size(channel);
        }
        for (const auto &channel : batch.raw_channels) {
            total += size(channel);
        }
        return total + size(batch.trailing_adc_words);
    }
    mutable std::mutex mutex_;
    std::deque<std::shared_ptr<RetainedBlock>> blocks_;
    std::array<std::shared_ptr<RetainedBlock>, max_spare_blocks> spares_;
    size_t spare_count_{};
    std::optional<uint64_t> last_published_sequence_;
    std::shared_ptr<std::atomic_size_t> retained_bytes_{std::make_shared<std::atomic_size_t>(0)};
    size_t budget_{0}, bytes_{0}, peak_bytes_{0};
    double retained_duration_sec_{0};
    uint64_t evicted_{0};
    std::atomic<uint64_t> generation_{0};
    std::atomic_uint64_t missed_{0};
};

// A display consumer may miss a frame. Recording always receives the full batch.
class Preview {
public:
    AcquisitionHistory history;
    static constexpr size_t display_points = 512;
    static constexpr size_t measurement_points = 65536; // Expanded from 4000 to 65536 for deep DSP (C06/C10)
    void publish(const core::SampleBatch& batch) {
        constexpr auto PREVIEW_PUBLISH_INTERVAL = std::chrono::milliseconds{100};
        const auto now = std::chrono::steady_clock::now();
        if (now < next_.load(std::memory_order_relaxed)) {
            preview_drops_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock || now < next_.load(std::memory_order_relaxed)) {
            preview_drops_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        next_.store(now + PREVIEW_PUBLISH_INTERVAL, std::memory_order_relaxed);
        // A reader may still own any previously published revision.
        auto snapshot = std::make_shared<core::SampleBatch>();
        auto& latest = *snapshot;
        latest.copy_metadata_from(batch);
        if (latest.trigger_sample_index &&
            *latest.trigger_sample_index >= measurement_points) {
            latest.trigger_sample_index.reset();
        }
        for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
            const auto& source = batch.channels[ch];
            if (source.empty() && !batch.raw_channels[ch].empty()) {
                const auto counts = std::span(batch.raw_channels[ch]);
                core::convert_adc_to_physical(counts.first(std::min(counts.size(), measurement_points)),
                                              batch.transforms[ch], latest.channels[ch]);
                continue;
            }
            const auto points = std::min(source.size(), measurement_points);
            latest.channels[ch].assign(source.begin(), source.begin() + points);
        }
        latest_ = std::move(snapshot);
        ++revision_;
        lock.unlock();
        notify_change();
    }

    std::pair<std::string, std::optional<core::SampleBatch>> read(size_t limit, std::string_view known) const {
        auto [revision, snapshot] = share(known);
        if (!snapshot) {
            return {std::move(revision), std::nullopt};
        }
        if (limit == 0) {
            return {std::move(revision), *snapshot};
        }
        return {std::move(revision), dsp::decimate_sample_batch(*snapshot, limit)};
    }

    struct GapStatus;

    std::pair<std::string, std::shared_ptr<const core::SampleBatch>> share(
        std::string_view known, GapStatus* gap_snapshot = nullptr) const {
        std::scoped_lock lock(mutex_);
        if (gap_snapshot) {
            *gap_snapshot = gaps_;
        }
        auto revision = std::to_string(revision_);
        if (revision == known) {
            return {std::move(revision), nullptr};
        }
        return {std::move(revision), latest_};
    }

    // Waits until the preview or its gap state changes after `seen`, or the
    // timeout expires. Returns the current change count; consumers use it in
    // place of polling the revision.
    uint64_t wait_for_change(uint64_t seen, std::chrono::milliseconds timeout) const {
        std::unique_lock lock(change_mutex_);
        change_cv_.wait_for(lock, timeout, [&] { return changes_ != seen; });
        return changes_;
    }
    // Wakes observers for a change outside the preview itself (worker exit).
    void notify_observers() { notify_change(); }
    [[nodiscard]] uint64_t changes() const {
        std::scoped_lock lock(change_mutex_);
        return changes_;
    }

    enum class State {
        Disconnected,
        Ready,
        Configuring,
        Armed,
        Acquiring,
        Stopping,
        Completed,
        Error
    };

    std::atomic<State> state{State::Ready};
    std::atomic_bool is_single{false};
    std::atomic_uint64_t single_acquisitions_completed{0};
    std::atomic_bool record_enabled{true};

    void set_state(State s) { state.store(s); }
    [[nodiscard]] State get_state() const { return state.load(); }

    static constexpr const char* state_to_string(State s) noexcept {
        switch (s) {
            case State::Disconnected: return "disconnected";
            case State::Ready: return "ready";
            case State::Configuring: return "configuring";
            case State::Armed: return "armed";
            case State::Acquiring: return "acquiring";
            case State::Stopping: return "stopping";
            case State::Completed: return "completed";
            case State::Error: return "error";
        }
        return "ready";
    }

    void reset() {
        std::scoped_lock lock(mutex_);
        latest_ = std::make_shared<core::SampleBatch>();
        diagnostics_ = {};
        gaps_ = {};
        recovery_started_.reset();
        next_.store({}, std::memory_order_relaxed);
        preview_drops_.store(0, std::memory_order_relaxed);
        state.store(State::Ready);
        is_single.store(false);
        single_acquisitions_completed.store(0);
        ++revision_;
        notify_change();
    }

    [[nodiscard]] uint64_t preview_drops() const noexcept {
        return preview_drops_.load(std::memory_order_relaxed);
    }

    std::atomic_bool recording{false};
    std::atomic_uint64_t blocks{0};
    struct UsbGapCause {
        core::DeviceError error;
        std::optional<uint8_t> opcode;
        bool inbound{};
    };
    struct GapStatus {
        std::optional<uint64_t> pending;
        std::optional<std::pair<uint64_t, uint64_t>> last;
        std::optional<uint64_t> last_host_recovery_ns;
        std::optional<UsbGapCause> pending_usb_cause;
        std::optional<UsbGapCause> last_usb_cause;
    };

    // The immutable preview batch, its revision and the gap state read together.
    struct Snapshot {
        uint64_t revision{};
        std::shared_ptr<const core::SampleBatch> batch;
        GapStatus gaps;
    };
    [[nodiscard]] Snapshot snapshot() const;

    // Called after joining the producer, before starting a new USB session.
    void begin_usb_recovery(uint64_t expected, std::optional<UsbGapCause> cause = std::nullopt) {
        std::scoped_lock lock(mutex_);
        if (gaps_.pending != expected) {
            recovery_started_ = std::chrono::steady_clock::now();
            gaps_.pending_usb_cause.reset();
        }
        // Retain the first known failure for this gap across unsuccessful rearms.
        if (cause && !gaps_.pending_usb_cause) {
            gaps_.pending_usb_cause = cause;
        }
        gaps_.pending = expected;
        latest_ = std::make_shared<core::SampleBatch>();
        next_.store({}, std::memory_order_relaxed);
        ++revision_;
        notify_change();
    }

    void mark_gap(uint64_t expected, uint64_t resumed) {
        std::scoped_lock lock(mutex_);
        gaps_.last = std::pair{expected, resumed};
        gaps_.last_host_recovery_ns.reset();
        gaps_.last_usb_cause = gaps_.pending == expected ? gaps_.pending_usb_cause : std::nullopt;
        if (gaps_.pending == expected && recovery_started_) {
            const auto elapsed = std::chrono::steady_clock::now() - *recovery_started_;
            gaps_.last_host_recovery_ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
        }
        recovery_started_.reset();
        gaps_.pending.reset();
        gaps_.pending_usb_cause.reset();
        notify_change();
    }
    GapStatus gap_status() const {
        std::scoped_lock lock(mutex_);
        return gaps_;
    }

    void set_recording_diagnostics(RecordingDiagnostics diagnostics) {
        std::scoped_lock lock(mutex_);
        diagnostics_ = diagnostics;
    }

    RecordingDiagnostics recording_diagnostics() const {
        std::scoped_lock lock(mutex_);
        return diagnostics_;
    }

private:
    void notify_change() {
        {
            std::scoped_lock lock(change_mutex_);
            ++changes_;
        }
        change_cv_.notify_all();
    }

    mutable std::mutex mutex_;
    mutable std::mutex change_mutex_;
    mutable std::condition_variable change_cv_;
    uint64_t changes_{};
    RecordingDiagnostics diagnostics_;
    GapStatus gaps_;
    std::optional<std::chrono::steady_clock::time_point> recovery_started_;
    std::shared_ptr<const core::SampleBatch> latest_ = std::make_shared<core::SampleBatch>();
    uint64_t revision_{1}; // 0 is never a valid revision: RPC clients use it for "none known"
    std::atomic<std::chrono::steady_clock::time_point> next_{};
    std::atomic_uint64_t preview_drops_{0};
};

inline Preview::Snapshot Preview::snapshot() const {
    std::scoped_lock lock(mutex_);
    return {revision_, latest_, gaps_};
}

// Verifies the structure, sequence and CRCs of a capture file; prints a report
// and returns a process exit code.
int verify_capture(const std::filesystem::path& capture_path, std::ostream& errors,
                   std::optional<uint64_t> expected_blocks = std::nullopt, uint64_t expected_gaps = 0);

int run_acquisition(int argc, char** argv, std::atomic_bool& running, Preview* preview,
                    std::ostream& errors, std::stop_token stop = {},
                    std::unique_ptr<protocol::ITransport> usb_transport = {});

struct AcquisitionOptions;
// Runs one acquisition with typed options (acquisition_options.hpp). The argv
// overload above parses the headless CLI arguments into them.
int run_acquisition(AcquisitionOptions options, std::atomic_bool& running, Preview* preview,
                    std::ostream& errors, std::stop_token stop = {},
                    std::unique_ptr<protocol::ITransport> usb_transport = {});

} // namespace hantek::service
