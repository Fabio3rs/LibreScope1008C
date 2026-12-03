#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "hantek/service/acquisition.hpp"
#include "support/temp_directory.hpp"

using namespace hantek;
using namespace hantek::recording;

namespace {

constexpr auto SINK_GATE_POLL_INTERVAL = std::chrono::milliseconds(5);

core::SampleBatch make_batch(uint64_t seq, size_t points = 100, uint8_t channel_mask = 0x01) {
    constexpr double BLOCK_INTERVAL_SECONDS = 0.01;
    constexpr auto FIRST_HOST_TIMESTAMP_NS = 1'000'000'000ULL;
    constexpr auto HOST_BLOCK_INTERVAL_NS = 10'000'000ULL;
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * BLOCK_INTERVAL_SECONDS;
    b.host_timestamp_ns = FIRST_HOST_TIMESTAMP_NS + seq * HOST_BLOCK_INTERVAL_NS;
    b.sample_rate_hz = 25'000.0;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HostMonotonic;
    for (size_t ch = 0; ch < b.channels.size(); ++ch) {
        if (channel_mask & (1U << ch)) {
            b.channels[ch].resize(points);
            b.raw_channels[ch].resize(points);
            for (size_t i = 0; i < points; ++i) {
                b.channels[ch][i] = static_cast<float>(std::sin(i * 0.1));
                b.raw_channels[ch][i] = static_cast<core::RawSample>((seq * 100 + i) % 4096);
            }
        }
    }
    return b;
}

void check_failed_queue_wakes_blocked_producer(bool cancel, bool sink_succeeds) {
    using namespace std::chrono_literals;
    std::promise<void> release_sink;
    auto sink_gate = release_sink.get_future();
    RecordingQueue queue(
        [&](const core::SampleBatch &)
            -> std::expected<void, core::DeviceError> {
            if (sink_gate.wait_for(5s) != std::future_status::ready) {
                return std::unexpected(core::DeviceError::Timeout);
            }
            if (!sink_succeeds) {
                return std::unexpected(core::DeviceError::IoError);
            }
            return {};
        },
        {}, QueueOverflowPolicy::BlockProducer, 2);
    queue.set_block_timeout(3s);
    const bool filled = queue.submit(make_batch(0)) && queue.submit(make_batch(1));
    std::promise<void> submitting;
    auto producer_started = submitting.get_future();
    auto producer = std::async(std::launch::async, [&] {
        auto batch = make_batch(2);
        submitting.set_value();
        return queue.submit(batch);
    });
    const bool started = producer_started.wait_for(1s) == std::future_status::ready;
    const bool blocked = producer.wait_for(50ms) == std::future_status::timeout;
    bool woke_promptly;
    if (cancel) {
        auto abort = std::async(std::launch::async, [&] { queue.emergency_abort(); });
        woke_promptly = producer.wait_for(1s) == std::future_status::ready;
        release_sink.set_value();
        abort.get();
    } else {
        release_sink.set_value();
        woke_promptly = producer.wait_for(1s) == std::future_status::ready;
    }
    const bool accepted = producer.get();
    queue.finish();

    EXPECT_TRUE(filled);
    EXPECT_TRUE(started);
    EXPECT_TRUE(blocked);
    EXPECT_TRUE(woke_promptly);
    EXPECT_FALSE(accepted);
    const auto stats = queue.statistics();
    EXPECT_EQ(stats.rejected, 1U);
    EXPECT_EQ(stats.abandoned, (sink_succeeds ? 1U : 2U));
    EXPECT_EQ(stats.occupied_slots, 0U);
    EXPECT_EQ(stats.in_flight_bytes, 0U);
    EXPECT_EQ(queue.error(), (cancel ? core::DeviceError::OperationCancelled : core::DeviceError::IoError));
}

void check_periodic_flush_stall(bool fail_flush) {
    using namespace std::chrono_literals;
    std::promise<void> flush_entered;
    auto entered = flush_entered.get_future();
    std::promise<void> flush_release;
    auto release = flush_release.get_future();
    unsigned flush_count = 0;
    std::vector<uint64_t> received;
    RecordingQueue queue([&](const core::SampleBatch& batch) -> std::expected<void, core::DeviceError> {
        received.push_back(batch.sequence_id);
        return {};
    }, [&]() -> std::expected<void, core::DeviceError> {
        if (++flush_count == 1) {
            flush_entered.set_value();
            if (release.wait_for(2s) != std::future_status::ready) {
                return std::unexpected(core::DeviceError::Timeout);
            }
            if (fail_flush) {
                return std::unexpected(core::DeviceError::IoError);
            }
        }
        return {};
    }, QueueOverflowPolicy::StopOnOverflow, 3);

    ASSERT_TRUE(queue.submit(make_batch(0)));
    ASSERT_EQ(entered.wait_for(2s), std::future_status::ready);
    for (uint64_t sequence = 1; sequence <= 3; ++sequence) {
        EXPECT_TRUE(queue.submit(make_batch(sequence)));
    }
    const auto stalled = queue.statistics();
    flush_release.set_value();
    queue.finish();
    const auto final = queue.statistics();
    EXPECT_EQ(stalled.occupied_slots, 3U);
    EXPECT_EQ(stalled.peak_size, 3U);
    EXPECT_EQ(final.occupied_slots, 0U);
    EXPECT_EQ(final.in_flight_bytes, 0U);
    EXPECT_EQ(final.rejected, 0U);
    EXPECT_GT(final.max_flush_ns, 0U);
    if (fail_flush) {
        EXPECT_EQ(queue.error(), core::DeviceError::IoError);
        EXPECT_EQ(final.abandoned, 3U);
        EXPECT_EQ(received, (std::vector<uint64_t>{0}));
    } else {
        EXPECT_EQ(queue.error(), core::DeviceError::None);
        EXPECT_EQ(final.abandoned, 0U);
        EXPECT_EQ(received, (std::vector<uint64_t>{0, 1, 2, 3}));
    }
}

} // namespace

TEST(RecordingQueueControlTest, PolicyStopOnOverflow) {
    std::atomic<bool> hold_sink{true};
    std::vector<uint64_t> received_seqs;
    std::mutex rec_mutex;

    RecordingQueue queue([&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        while (hold_sink.load()) {
            std::this_thread::sleep_for(SINK_GATE_POLL_INTERVAL);
        }
        std::scoped_lock lock(rec_mutex);
        received_seqs.push_back(b.sequence_id);
        return {};
    }, {}, QueueOverflowPolicy::StopOnOverflow);

    EXPECT_EQ(queue.overflow_policy(), QueueOverflowPolicy::StopOnOverflow);

    for (size_t i = 0; i < queue.capacity(); ++i) {
        EXPECT_TRUE(queue.submit(make_batch(i)));
    }
    EXPECT_EQ(queue.size(), queue.capacity());
    const auto full_stats = queue.statistics();
    EXPECT_EQ(full_stats.occupied_slots, queue.capacity());
    EXPECT_GT(full_stats.in_flight_bytes, 0U);

    EXPECT_FALSE(queue.submit(make_batch(100)));
    EXPECT_EQ(queue.error(), core::DeviceError::BufferOverflow);
    EXPECT_GE(queue.statistics().rejected, 1U);
    EXPECT_FALSE(queue.submit(make_batch(101)));

    hold_sink.store(false);
    queue.finish();

    ASSERT_EQ(received_seqs.size(), queue.capacity());
    for (size_t i = 0; i < queue.capacity(); ++i) {
        EXPECT_EQ(received_seqs[i], i);
    }
}

TEST(RecordingQueueControlTest, PolicyDropAndRecordGapWithCaptureFile) {
    test::TempDirectory temp;
    const std::filesystem::path capture_path = temp.path() / "test_drop_gap.lsrec";

    CaptureWriter writer;
    ASSERT_TRUE(writer.open(capture_path, 25'000.0, 0x01, SampleStorageFormat::Float32_Volts, 25'000.0).has_value());

    std::atomic<bool> hold_sink{true};
    RecordingQueue queue([&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        while (hold_sink.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return writer.write_batch(b);
    }, [&]() {
        return writer.flush();
    }, QueueOverflowPolicy::DropAndRecordGap, 8);

    EXPECT_EQ(queue.overflow_policy(), QueueOverflowPolicy::DropAndRecordGap);

    for (uint64_t i = 0; i < queue.capacity(); ++i) {
        EXPECT_TRUE(queue.submit(make_batch(i)));
    }
    for (uint64_t i = 8; i < 16; ++i) {
        EXPECT_FALSE(queue.submit(make_batch(i)));
    }
    EXPECT_EQ(queue.statistics().rejected, 8U);
    EXPECT_EQ(queue.statistics().gaps_detected, 8U);
    EXPECT_EQ(queue.error(), core::DeviceError::None);

    hold_sink.store(false);
    const auto drain_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!queue.empty() &&
           std::chrono::steady_clock::now() < drain_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT_TRUE(queue.empty());

    for (uint64_t i = 8; i < 12; ++i) {
        EXPECT_TRUE(queue.submit(make_batch(i)));
    }

    queue.finish();
    EXPECT_TRUE(writer.close().has_value());

    CaptureReader reader;
    ASSERT_TRUE(reader.open(capture_path).has_value());
    auto batches_res = reader.read_all_batches();
    ASSERT_TRUE(batches_res.has_value());
    const auto& batches = *batches_res;

    ASSERT_EQ(batches.size(), 12U);
    EXPECT_EQ(reader.gaps_detected(), 1U);
    EXPECT_EQ(batches[8].sequence_id, 8U);
    EXPECT_TRUE(batches[8].has_discontinuity);
    EXPECT_EQ(queue.statistics().rejected, 8U);
    reader.close();
}

TEST(RecordingQueueControlTest, PolicyBlockProducer) {
    using namespace std::chrono_literals;
    std::vector<uint64_t> written_seqs;
    std::promise<void> release_sink;
    auto sink_gate = release_sink.get_future();

    RecordingQueue queue(
        [&](const core::SampleBatch &b)
            -> std::expected<void, core::DeviceError> {
            if (sink_gate.wait_for(5s) != std::future_status::ready) {
                return std::unexpected(core::DeviceError::Timeout);
            }
            written_seqs.push_back(b.sequence_id);
            return {};
        },
        {}, QueueOverflowPolicy::BlockProducer, 3);
    queue.set_block_timeout(3s);

    for (size_t i = 0; i < queue.capacity(); ++i) {
        const bool queued = queue.submit(make_batch(i));
        if (!queued) {
            release_sink.set_value();
        }
        ASSERT_TRUE(queued);
    }
    const bool full = queue.size() == queue.capacity();
    std::promise<void> submitting;
    auto producer_started = submitting.get_future();
    auto producer = std::async(std::launch::async, [&] {
        auto batch = make_batch(queue.capacity());
        submitting.set_value();
        return queue.submit(batch);
    });
    const bool started = producer_started.wait_for(1s) == std::future_status::ready;
    const bool blocked = producer.wait_for(50ms) == std::future_status::timeout;
    release_sink.set_value();
    const bool accepted = producer.get();
    queue.finish();

    EXPECT_TRUE(full);
    EXPECT_TRUE(started);
    EXPECT_TRUE(blocked);
    EXPECT_TRUE(accepted);
    EXPECT_EQ(queue.statistics().rejected, 0U);
    EXPECT_EQ(queue.error(), core::DeviceError::None);
    EXPECT_EQ(written_seqs, (std::vector<uint64_t>{0, 1, 2, 3}));
}

TEST(RecordingQueueControlTest, PolicyBlockProducerTimeout) {
    using namespace std::chrono_literals;
    std::promise<void> release_sink;
    auto sink_gate = release_sink.get_future();

    RecordingQueue queue(
        [&](const core::SampleBatch &)
            -> std::expected<void, core::DeviceError> {
            if (sink_gate.wait_for(5s) != std::future_status::ready) {
                return std::unexpected(core::DeviceError::Timeout);
            }
            return {};
        },
        {}, QueueOverflowPolicy::BlockProducer, 3);

    queue.set_block_timeout(40ms);
    EXPECT_EQ(queue.block_timeout(), 40ms);

    for (size_t i = 0; i < queue.capacity(); ++i) {
        const bool queued = queue.submit(make_batch(i));
        if (!queued) {
            release_sink.set_value();
        }
        ASSERT_TRUE(queued);
    }

    const auto t0 = std::chrono::steady_clock::now();
    bool res = queue.submit(make_batch(999));
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    release_sink.set_value();
    queue.finish();

    EXPECT_FALSE(res);
    EXPECT_GE(elapsed, 35);
    EXPECT_EQ(queue.error(), core::DeviceError::BufferOverflow);
    EXPECT_EQ(queue.statistics().rejected, 1U);
}

TEST(RecordingQueueControlTest, EmergencyAbortWakesBlockedProducer) {
    check_failed_queue_wakes_blocked_producer(true, true);
    check_failed_queue_wakes_blocked_producer(true, false);
}

TEST(RecordingQueueControlTest, SinkFailureWakesBlockedProducer) {
    check_failed_queue_wakes_blocked_producer(false, false);
}

TEST(RecordingQueueControlTest, EmergencyAbortDeterministicTime) {
    std::atomic<bool> sink_started{false};

    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        sink_started.store(true);
        constexpr auto IN_FLIGHT_WRITE_DELAY = std::chrono::milliseconds(10);
        std::this_thread::sleep_for(IN_FLIGHT_WRITE_DELAY);
        return {};
    }, {});

    for (size_t i = 0; i < queue.capacity(); ++i) {
        queue.submit(make_batch(i));
    }

    const auto t0 = std::chrono::steady_clock::now();
    queue.emergency_abort();
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    EXPECT_LT(elapsed_ms, 100);
    EXPECT_EQ(queue.size(), 0U);
    const auto drained_stats = queue.statistics();
    EXPECT_EQ(drained_stats.occupied_slots, 0U);
    EXPECT_EQ(drained_stats.in_flight_bytes, 0U);
    EXPECT_EQ(queue.in_flight_bytes(), 0U);
    EXPECT_GT(queue.statistics().abandoned, 0U);
    EXPECT_EQ(queue.error(), core::DeviceError::OperationCancelled);
    EXPECT_FALSE(queue.submit(make_batch(55)));
}

TEST(RecordingQueueControlTest, MemoryAndInFlightAccounting) {
    constexpr int BACKLOG_BLOCKS = 4;
    constexpr int ACTIVE_CHANNELS = 8;
    constexpr size_t SAMPLES_PER_CHANNEL = 1000;
    constexpr int ALL_CHANNELS_MASK = 0xFF;
    std::atomic<bool> hold{true};

    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        while (hold.load()) {
            std::this_thread::sleep_for(SINK_GATE_POLL_INTERVAL);
        }
        return {};
    }, {});

    const auto empty = queue.statistics();
    for (size_t i = 0; i < BACKLOG_BLOCKS; ++i) {
        queue.submit(make_batch(i, SAMPLES_PER_CHANNEL, ALL_CHANNELS_MASK));
    }

    const auto full = queue.statistics();
    const size_t allocated = queue.allocated_memory_bytes();
    hold.store(false);
    queue.finish();

    constexpr size_t payload = BACKLOG_BLOCKS * ACTIVE_CHANNELS * SAMPLES_PER_CHANNEL *
        (sizeof(core::VoltageSample) + sizeof(core::RawSample));
    EXPECT_EQ(empty.in_flight_bytes, 0U);
    EXPECT_EQ(empty.peak_in_flight_bytes, 0U);
    EXPECT_EQ(full.occupied_slots, 4U);
    EXPECT_GE(full.in_flight_bytes, payload);
    EXPECT_EQ(full.retained_bytes, allocated);
    EXPECT_GE(allocated, empty.retained_bytes + payload);
    const auto drained = queue.statistics();
    EXPECT_EQ(drained.in_flight_bytes, 0U);
    EXPECT_EQ(drained.retained_bytes, allocated);
    EXPECT_EQ(full.peak_in_flight_bytes, full.in_flight_bytes);
    EXPECT_EQ(drained.peak_in_flight_bytes, full.peak_in_flight_bytes);
}

TEST(RecordingQueueControlTest, LargeCapacityRetainsOnlyPeakBacklog) {
    constexpr int ACTIVE_CHANNELS = 8;
    constexpr int ALL_CHANNELS_MASK = 0xFF;
    constexpr int CAPACITY_PASSES = 3;
    constexpr size_t SAMPLES_PER_CHANNEL = 1000;
    constexpr auto SINGLE_BLOCK_DRAIN_TIMEOUT = std::chrono::seconds{2};
    constexpr int RETAINED_BACKLOG_ALLOWANCE_BLOCKS = 2;
    constexpr int EXTRA_RETAINED_BYTES_ALLOWANCE = 4096;
    RecordingQueue queue([](const core::SampleBatch&) -> std::expected<void, core::DeviceError> { return {}; },
                         {}, QueueOverflowPolicy::StopOnOverflow, RecordingQueue::max_capacity_limit);
    const auto empty = queue.statistics().retained_bytes;
    for (size_t i = 0; i < CAPACITY_PASSES * RecordingQueue::max_capacity_limit; ++i) {
        ASSERT_TRUE(queue.submit(make_batch(i, SAMPLES_PER_CHANNEL, ALL_CHANNELS_MASK)));
        const auto deadline = std::chrono::steady_clock::now() + SINGLE_BLOCK_DRAIN_TIMEOUT;
        while (queue.statistics().occupied_slots != 0 &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        ASSERT_EQ(queue.statistics().occupied_slots, 0U);
    }
    const auto stats = queue.statistics();
    queue.finish();
    constexpr size_t block = ACTIVE_CHANNELS * SAMPLES_PER_CHANNEL *
        (sizeof(core::VoltageSample) + sizeof(core::RawSample));
    EXPECT_LE(stats.peak_size, 2U);
    EXPECT_LE(stats.retained_bytes - empty,
              RETAINED_BACKLOG_ALLOWANCE_BLOCKS * block + EXTRA_RETAINED_BYTES_ALLOWANCE);
}

TEST(RecordingQueueControlTest, Raw16PreservationInQueue) {
    core::SampleBatch received_batch;
    std::mutex mtx;

    RecordingQueue queue(
        [&](const core::SampleBatch &b)
            -> std::expected<void, core::DeviceError> {
            std::scoped_lock lock(mtx);
            received_batch = b;
            return {};
        },
        {});

    core::SampleBatch source_batch;
    source_batch.sequence_id = 42;
    source_batch.sample_rate_hz = 50'000.0;
    source_batch.raw_channels[0] = {0x0000, 0x0123, 0x0ABC, 0x0FFF};
    source_batch.raw_channels[7] = {0x0001, 0x07FF, 0x0800, 0x0FFE};

    ASSERT_TRUE(queue.submit(source_batch));
    queue.finish();

    EXPECT_EQ(received_batch.sequence_id, 42U);
    EXPECT_EQ(received_batch.raw_channels[0], (std::vector<core::RawSample>{0x0000, 0x0123, 0x0ABC, 0x0FFF}));
    EXPECT_EQ(received_batch.raw_channels[7], (std::vector<core::RawSample>{0x0001, 0x07FF, 0x0800, 0x0FFE}));
}

TEST(RecordingQueueControlTest, PreviewDecouplingUnderHeavyLoad) {
    constexpr int PREVIEW_WIDTH_POINTS = 512;
    constexpr int PRODUCED_BLOCKS = 30;
    constexpr int SAMPLES_PER_CHANNEL = 500;
    constexpr auto PRODUCER_INTERVAL = std::chrono::milliseconds{2};
    service::Preview preview;
    preview.reset();

    std::jthread slow_ui([&](std::stop_token stop) {
        constexpr auto SLOW_PREVIEW_REFRESH_DELAY = std::chrono::milliseconds(5);
        while (!stop.stop_requested()) {
            auto [rev, snapshot] = preview.read(PREVIEW_WIDTH_POINTS, "");
            std::this_thread::sleep_for(SLOW_PREVIEW_REFRESH_DELAY);
        }
    });

    uint64_t recording_blocks_written = 0;
    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        ++recording_blocks_written;
        return {};
    }, {});

    for (uint64_t i = 0; i < PRODUCED_BLOCKS; ++i) {
        auto batch = make_batch(i, SAMPLES_PER_CHANNEL, 0x03);
        preview.publish(batch);
        EXPECT_TRUE(queue.submit(batch));
        std::this_thread::sleep_for(PRODUCER_INTERVAL);
    }

    slow_ui.request_stop();
    slow_ui.join();
    queue.finish();

    EXPECT_EQ(recording_blocks_written, 30U);
    EXPECT_EQ(queue.statistics().rejected, 0U);
    EXPECT_EQ(queue.error(), core::DeviceError::None);
    EXPECT_GT(preview.preview_drops(), 0U);
}

TEST(RecordingQueueControlTest, RuntimeCapacity) {
    const auto never = [](const core::SampleBatch&) -> std::expected<void, core::DeviceError> { return {}; };
    {
        RecordingQueue tiny(never, {}, QueueOverflowPolicy::StopOnOverflow, 0);
        EXPECT_EQ(tiny.capacity(), RecordingQueue::min_capacity);
        RecordingQueue huge(never, {}, QueueOverflowPolicy::StopOnOverflow, 1'000'000);
        EXPECT_EQ(huge.capacity(), RecordingQueue::max_capacity_limit);
        RecordingQueue standard(never);
        EXPECT_EQ(standard.capacity(), RecordingQueue::default_capacity);
    }
    std::atomic<bool> hold{true};
    std::vector<uint64_t> received;
    RecordingQueue queue(
        [&](const core::SampleBatch &b)
            -> std::expected<void, core::DeviceError> {
            while (hold.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            received.push_back(b.sequence_id);
            return {};
        },
        {}, QueueOverflowPolicy::StopOnOverflow, 3);
    EXPECT_EQ(queue.capacity(), 3U);
    for (uint64_t i = 0; i < 3; ++i) {
        EXPECT_TRUE(queue.submit(make_batch(i)));
    }
    EXPECT_FALSE(queue.submit(make_batch(3)));
    EXPECT_EQ(queue.error(), core::DeviceError::BufferOverflow);
    hold.store(false);
    queue.finish();
    EXPECT_EQ(received, (std::vector<uint64_t>{0, 1, 2}));
}

TEST(RecordingQueueControlTest, QueueAbsorbsPeriodicFlushStall) {
    check_periodic_flush_stall(false);
}

TEST(RecordingQueueControlTest, QueueAccountsForPendingBlocksWhenPeriodicFlushFails) {
    check_periodic_flush_stall(true);
}

TEST(RecordingQueueControlTest, PendingProbeKeepsFlushingWhileSinkHoldsData) {
    using namespace std::chrono_literals;
    for (const bool use_probe : {false, true}) {
        std::atomic<int> flushes{0};
        std::atomic<int> held{1}; // Writer-side data that only a flush can release.
        {
            RecordingQueue queue(
                [](const core::SampleBatch &)
                    -> std::expected<void, core::DeviceError> { return {}; },
                [&]() -> std::expected<void, core::DeviceError> {
                    if (++flushes >= 3) {
                        held = 0;
                    }
                    return {};
                },
                QueueOverflowPolicy::StopOnOverflow, 8, 10ms,
                use_probe ? RecordingQueue::PendingProbe(
                                [&] { return held.load() != 0; })
                          : RecordingQueue::PendingProbe{});
            ASSERT_TRUE(queue.submit(make_batch(0)));
            std::this_thread::sleep_for(300ms);
            // Without the probe one write arms exactly one timed flush, however long the queue idles.
            EXPECT_EQ(flushes.load(), use_probe ? 3 : 1);
            queue.finish();
        }
    }
}

TEST(RecordingQueueControlTest, MemoryBudgetCapsBacklogAndReleasesItAfterDrain) {
    using namespace std::chrono_literals;
    // ~24 KB of samples per block (one channel, 4000 points, volts + raw).
    const auto block = [](uint64_t seq) { return make_batch(seq, 4000); };

    {
        std::promise<void> release;
        auto gate = release.get_future().share();
        RecordingQueue queue([gate](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
            gate.wait();
            return {};
        }, {}, QueueOverflowPolicy::DropAndRecordGap, 256);
        queue.set_memory_budget(64 * 1024);
        EXPECT_TRUE(queue.submit(block(0)));
        EXPECT_TRUE(queue.submit(block(1)));
        EXPECT_FALSE(queue.submit(block(2))); // Slots are free, the budget is not.
        auto stats = queue.statistics();
        EXPECT_EQ(stats.memory_rejections, 1U);
        EXPECT_EQ(stats.rejected, 1U);
        EXPECT_EQ(stats.memory_budget_bytes, 64U * 1024U);
        EXPECT_LE(stats.peak_in_flight_bytes, 64U * 1024U);
        release.set_value();
        queue.finish();
    }
    {
        // A block above the budget still enters an empty queue.
        RecordingQueue queue([](const core::SampleBatch&) -> std::expected<void, core::DeviceError> { return {}; });
        queue.set_memory_budget(1024);
        EXPECT_TRUE(queue.submit(block(0)));
        queue.finish();
        EXPECT_EQ(queue.statistics().rejected, 0U);
    }
    {
        // A 200-block backlog grows 200 slots; once drained, slots past the
        // first 64 are released because they exceed a quarter of the budget.
        std::promise<void> release;
        auto gate = release.get_future().share();
        RecordingQueue queue([gate](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
            gate.wait();
            return {};
        }, {}, QueueOverflowPolicy::StopOnOverflow, 512);
        queue.set_memory_budget(8U << 20);
        for (uint64_t s = 0; s < 200; ++s) {
            ASSERT_TRUE(queue.submit(block(s)));
        }
        const auto grown = queue.allocated_memory_bytes();
        release.set_value();
        for (int i = 0; i < 200 && !queue.empty(); ++i) {
            std::this_thread::sleep_for(5ms);
        }
        ASSERT_TRUE(queue.empty());
        std::this_thread::sleep_for(20ms); // The trim runs when the last write returns.
        const auto stats = queue.statistics();
        EXPECT_GT(stats.trimmed_bytes, 2U << 20);
        EXPECT_LT(queue.allocated_memory_bytes() + stats.trimmed_bytes, grown + 1);
        EXPECT_LE(queue.allocated_memory_bytes(),
                  3U << 20); // 64 warm slots + empty slot array
        queue.finish();
    }
}

namespace {
// A sink that holds every write until opened; reopenable for repeated stalls.
class Valve {
public:
    std::expected<void, core::DeviceError> write(const core::SampleBatch& b) {
        std::unique_lock lock(m_);
        cv_.wait(lock, [this] { return open_; });
        sequences_.push_back(b.sequence_id);
        discontinuities_ += b.has_discontinuity;
        return {};
    }
    void set(bool open) {
        {
            std::scoped_lock lock(m_);
            open_ = open;
        }
        cv_.notify_all();
    }
    std::vector<uint64_t> sequences() {
        std::scoped_lock lock(m_);
        return sequences_;
    }
    size_t discontinuities() {
        std::scoped_lock lock(m_);
        return discontinuities_;
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    bool open_{false};
    std::vector<uint64_t> sequences_;
    size_t discontinuities_{0};
};

bool wait_empty(RecordingQueue& queue, std::chrono::milliseconds limit = std::chrono::seconds(5)) {
    constexpr auto DRAIN_POLL_INTERVAL = std::chrono::milliseconds(2);
    constexpr auto POST_DRAIN_TRIM_WAIT = std::chrono::milliseconds(20);
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!queue.empty() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(DRAIN_POLL_INTERVAL);
    }
    std::this_thread::sleep_for(POST_DRAIN_TRIM_WAIT); // trim runs after the last write returns
    return queue.empty();
}
} // namespace

// Saturating the byte budget, draining and repeating must not ratchet memory
// up, lose accepted blocks or hide the drops: every cycle drops, marks one gap
// on the next accepted block and returns retained memory to the same level.
TEST(RecordingQueueControlTest, RepeatedBudgetSaturationAndDrainCycles) {
    constexpr int SAMPLES_PER_CHANNEL = 4000;
    constexpr int REFUSALS_PER_CYCLE = 10;
    Valve valve;
    RecordingQueue queue([&](const core::SampleBatch& b) { return valve.write(b); }, {},
                         QueueOverflowPolicy::DropAndRecordGap, RecordingQueue::max_capacity_limit);
    constexpr size_t budget = 2U << 20; // ~85 blocks of ~24 KB
    queue.set_memory_budget(budget);
    const auto baseline = queue.allocated_memory_bytes();
    uint64_t seq = 0, accepted = 0, refused = 0;
    std::vector<size_t> retained_after;
    constexpr int cycles = 5;
    for (int c = 0; c < cycles; ++c) {
        valve.set(false);
        size_t refused_this_cycle = 0;
        while (refused_this_cycle < REFUSALS_PER_CYCLE) {
            if (queue.submit(make_batch(seq++, SAMPLES_PER_CHANNEL))) {
                ++accepted;
            } else {
                ++refused;
                ++refused_this_cycle;
            }
        }
        const auto stats = queue.statistics();
        EXPECT_LE(stats.in_flight_bytes, budget + 64 * 1024) << "cycle " << c;
        EXPECT_EQ(stats.occupied_slots < queue.capacity(), true);
        valve.set(true);
        // The backlog still holds the budget until the writer drains it.
        ASSERT_TRUE(wait_empty(queue));
        ASSERT_TRUE(queue.submit(make_batch(seq++, SAMPLES_PER_CHANNEL))); // carries the gap mark
        ++accepted;
        ASSERT_TRUE(wait_empty(queue));
        retained_after.push_back(queue.allocated_memory_bytes());
    }
    queue.finish();
    const auto stats = queue.statistics();
    EXPECT_EQ(queue.error(), core::DeviceError::None);
    EXPECT_EQ(stats.rejected, refused);
    EXPECT_EQ(stats.memory_rejections, refused); // slots never ran out
    EXPECT_EQ(stats.gaps_detected, refused);
    EXPECT_EQ(valve.sequences().size(), accepted);
    EXPECT_EQ(valve.discontinuities(), static_cast<size_t>(cycles));
    EXPECT_GT(stats.trimmed_bytes, 0U);
    // No ratchet: the last cycle retains no more than the first, and stays
    // within a quarter of the budget plus the 64 warm slots and the slot array.
    EXPECT_LE(retained_after.back(), retained_after.front());
    EXPECT_LE(retained_after.back(), baseline + budget / 4 + 64 * 64 * 1024);
}

// Stopping while a backlog is queued writes every accepted block, in order,
// and abandons none.
TEST(RecordingQueueControlTest, FinishDuringBacklogDrainsAcceptedBlocks) {
    Valve valve;
    RecordingQueue queue([&](const core::SampleBatch& b) { return valve.write(b); }, {},
                         QueueOverflowPolicy::StopOnOverflow, 256);
    for (uint64_t s = 0; s < 200; ++s) {
        ASSERT_TRUE(queue.submit(make_batch(s, 500)));
    }
    std::thread opener([&] {
        constexpr auto BACKLOG_RELEASE_DELAY = std::chrono::milliseconds(50);
        std::this_thread::sleep_for(BACKLOG_RELEASE_DELAY);
        valve.set(true);
    });
    queue.finish(); // returns only after the backlog is written
    opener.join();
    const auto written = valve.sequences();
    ASSERT_EQ(written.size(), 200U);
    for (uint64_t s = 0; s < 200; ++s) {
        EXPECT_EQ(written[s], s);
    }
    EXPECT_EQ(queue.statistics().abandoned, 0U);
    EXPECT_EQ(queue.error(), core::DeviceError::None);
    EXPECT_FALSE(queue.submit(make_batch(200, 500))); // closed
}

// Under BlockProducer the byte budget also applies backpressure: the producer
// waits for the writer and then succeeds, with no memory rejection.
TEST(RecordingQueueControlTest, BlockProducerWaitsOnMemoryBudget) {
    Valve valve;
    RecordingQueue queue([&](const core::SampleBatch& b) { return valve.write(b); }, {},
                         QueueOverflowPolicy::BlockProducer, 256);
    queue.set_memory_budget(64 * 1024);
    constexpr auto PRODUCER_BLOCK_TIMEOUT = std::chrono::seconds(5);
    queue.set_block_timeout(PRODUCER_BLOCK_TIMEOUT);
    ASSERT_TRUE(queue.submit(make_batch(0, 4000)));
    ASSERT_TRUE(queue.submit(make_batch(1, 4000)));
    std::thread opener([&] {
        constexpr auto MEMORY_PRESSURE_RELEASE_DELAY = std::chrono::milliseconds(100);
        std::this_thread::sleep_for(MEMORY_PRESSURE_RELEASE_DELAY);
        valve.set(true);
    });
    const auto t0 = std::chrono::steady_clock::now();
    EXPECT_TRUE(queue.submit(make_batch(2, 4000)));
    EXPECT_GE(std::chrono::steady_clock::now() - t0, std::chrono::milliseconds(80));
    opener.join();
    queue.finish();
    EXPECT_EQ(queue.statistics().rejected, 0U);
    EXPECT_EQ(queue.statistics().memory_rejections, 0U);
    EXPECT_EQ(valve.sequences().size(), 3U);
}
