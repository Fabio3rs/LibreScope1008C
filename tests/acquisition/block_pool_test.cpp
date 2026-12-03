#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <thread>
#include <vector>

#include "hantek/core/block_pool.hpp"
#include "hantek/service/acquisition.hpp"

namespace {

hantek::core::SampleBatch history_block(uint64_t sequence, size_t channels, size_t points) {
    hantek::core::SampleBatch batch;
    batch.sequence_id = sequence;
    batch.sample_rate_hz = 100'000.0;
    batch.timestamp_seconds = static_cast<double>(sequence) * static_cast<double>(points) / batch.sample_rate_hz;
    for (size_t ch = 0; ch < channels; ++ch) {
        batch.channels[ch].assign(points, static_cast<float>(sequence));
    }
    return batch;
}

} // namespace

TEST(BlockPoolTest, SampleBatchPoolBasic) {
    constexpr auto RESERVED_CHANNEL_SAMPLES = 2000U;
    constexpr int POPULATED_CHANNEL_SAMPLES = 1000;
    hantek::core::SampleBatchPool pool(16, RESERVED_CHANNEL_SAMPLES);
    EXPECT_EQ(pool.spare_count(), 0U);
    EXPECT_EQ(pool.recycled_hits(), 0U);
    EXPECT_EQ(pool.fresh_allocations(), 0U);

    auto batch1 = pool.acquire();
    EXPECT_EQ(pool.fresh_allocations(), 1U);

    batch1.sequence_id = 42;
    batch1.channels[0].reserve(RESERVED_CHANNEL_SAMPLES);
    batch1.channels[0].assign(POPULATED_CHANNEL_SAMPLES, 1.23F);
    batch1.raw_channels[0].reserve(RESERVED_CHANNEL_SAMPLES);
    batch1.raw_channels[0].assign(POPULATED_CHANNEL_SAMPLES, 2048);

    pool.recycle(std::move(batch1));
    EXPECT_EQ(pool.spare_count(), 1U);

    auto batch2 = pool.acquire();
    EXPECT_EQ(pool.spare_count(), 0U);
    EXPECT_EQ(pool.recycled_hits(), 1U);
    EXPECT_EQ(pool.fresh_allocations(), 1U);
    EXPECT_EQ(batch2.sequence_id, 0U);
    EXPECT_TRUE(batch2.channels[0].empty());
    EXPECT_GE(batch2.channels[0].capacity(), RESERVED_CHANNEL_SAMPLES);
}

TEST(BlockPoolTest, AcquisitionHistoryBudgetAndPool) {
    hantek::service::AcquisitionHistory history;

    constexpr double FIXTURE_SAMPLE_RATE_HZ = 100000.0;
    constexpr double FIXTURE_BLOCK_PERIOD_S = 0.01;
    constexpr int FIXTURE_CHANNEL_COUNT = 8;
    constexpr int FIXTURE_SAMPLES_PER_CHANNEL = 1000;
    constexpr int MAX_QUERY_BLOCKS = 16;
    constexpr size_t test_budget = 512 * 1024;
    history.reset(test_budget);

    auto status0 = history.status();
    EXPECT_EQ(status0.budget, test_budget);
    EXPECT_EQ(status0.bytes, 0U);
    EXPECT_EQ(status0.blocks, 0U);
    EXPECT_EQ(status0.evicted, 0U);
    EXPECT_EQ(status0.missed, 0U);

    constexpr size_t num_blocks = 100;
    for (uint64_t seq = 0; seq < num_blocks; ++seq) {
        hantek::core::SampleBatch b;
        b.sequence_id = seq;
        b.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
        b.timestamp_seconds = static_cast<double>(seq) * FIXTURE_BLOCK_PERIOD_S;
        for (size_t ch = 0; ch < FIXTURE_CHANNEL_COUNT; ++ch) {
            b.channels[ch].assign(FIXTURE_SAMPLES_PER_CHANNEL, static_cast<float>(seq + ch));
        }
        history.publish(b);

        auto s = history.status();
        EXPECT_LE(s.bytes, test_budget);
        EXPECT_LE(s.peak_bytes, test_budget);
    }

    auto final_status = history.status();
    EXPECT_GT(final_status.evicted, 0U);
    EXPECT_EQ(final_status.missed, 0U);
    ASSERT_TRUE(final_status.first.has_value());
    ASSERT_TRUE(final_status.last.has_value());
    EXPECT_EQ(*final_status.last, num_blocks - 1);
    EXPECT_GT(*final_status.first, 0U);
    EXPECT_GT(final_status.retained_duration_sec, 0.0);

    const uint64_t first_available = *final_status.first;
    const size_t available_count = static_cast<size_t>(*final_status.last - first_available + 1);
    const size_t query_count = std::min<size_t>(available_count, MAX_QUERY_BLOCKS);

    auto range = history.read_range(final_status.generation, first_available, query_count);
    ASSERT_TRUE(range.has_value());
    ASSERT_EQ(range->size(), query_count);
    for (size_t i = 0; i < query_count; ++i) {
        ASSERT_TRUE((*range)[i].has_value());
        EXPECT_EQ((*range)[i]->sequence_id, first_available + i);
    }

    bool continuous = false;
    auto span = history.read_continuous_channel_span(final_status.generation, first_available,
                                                     query_count, 0, continuous);
    EXPECT_TRUE(continuous);
    EXPECT_EQ(span.size(), query_count * FIXTURE_SAMPLES_PER_CHANNEL);
}

TEST(BlockPoolTest, AcquisitionHistoryConcurrency) {
    hantek::service::AcquisitionHistory history;
    constexpr int PUBLISHED_BLOCKS = 3000;
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 200000.0;
    constexpr double FIXTURE_BLOCK_SPACING_S = 0.005;
    constexpr int FIXTURE_CHANNEL_COUNT = 4;
    constexpr int FIXTURE_SAMPLES_PER_CHANNEL = 500;
    constexpr int PRODUCER_YIELD_INTERVAL_BLOCKS = 100;
    constexpr int MAX_RANGE_READ_BLOCKS = 8;
    constexpr int CONTIGUOUS_READ_BLOCKS = 2;
    constexpr size_t test_budget = 4 * 1024 * 1024;
    history.reset(test_budget);

    std::atomic_bool stop_flag{false};
    std::atomic<uint64_t> published_count{0};
    std::atomic<uint64_t> read_success_count{0};

    std::thread producer([&] {
        for (uint64_t seq = 0; seq < PUBLISHED_BLOCKS; ++seq) {
            hantek::core::SampleBatch b;
            b.sequence_id = seq;
            b.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
            b.timestamp_seconds = static_cast<double>(seq) * FIXTURE_BLOCK_SPACING_S;
            for (size_t ch = 0; ch < FIXTURE_CHANNEL_COUNT; ++ch) {
                b.channels[ch].assign(FIXTURE_SAMPLES_PER_CHANNEL, static_cast<float>(seq));
            }
            history.publish(b);
            published_count.fetch_add(1, std::memory_order_relaxed);
            if (seq % PRODUCER_YIELD_INTERVAL_BLOCKS == 0) {
                std::this_thread::yield();
            }
        }
        stop_flag.store(true);
    });

    std::thread consumer1([&] {
        while (!stop_flag.load(std::memory_order_relaxed)) {
            auto s = history.status();
            if (s.first && s.last && *s.last >= *s.first) {
                uint64_t start = *s.first;
                size_t count = std::min<size_t>(static_cast<size_t>(*s.last - start + 1), MAX_RANGE_READ_BLOCKS);
                if (count > 0) {
                    auto r = history.read_range(s.generation, start, count);
                    if (r) {
                        read_success_count.fetch_add(1,
                                                     std::memory_order_relaxed);
                    }
                }
            }
            std::this_thread::yield();
        }
    });

    std::thread consumer2([&] {
        while (!stop_flag.load(std::memory_order_relaxed)) {
            auto s = history.status();
            if (s.last && *s.last > CONTIGUOUS_READ_BLOCKS) {
                bool continuous = false;
                auto data = history.read_continuous_channel_span(
                    s.generation, *s.last - CONTIGUOUS_READ_BLOCKS, CONTIGUOUS_READ_BLOCKS, 0, continuous);
                if (!data.empty()) {
                    read_success_count.fetch_add(1, std::memory_order_relaxed);
                }
            }
            std::this_thread::yield();
        }
    });

    producer.join();
    consumer1.join();
    consumer2.join();

    auto final_status = history.status();
    EXPECT_EQ(final_status.missed, 0U);
    EXPECT_EQ(published_count.load(), 3000U);
    EXPECT_GT(read_success_count.load(), 0U);
}

TEST(BlockPoolTest, HistorySpareCapacityDoesNotInflateBudget) {
    hantek::service::AcquisitionHistory history;
    constexpr int WIDE_PHASE_BLOCKS = 64;
    constexpr int END_SEQUENCE_EXCLUSIVE = 164;
    constexpr int WIDE_CHANNELS = 8;
    constexpr int WIDE_SAMPLES_PER_CHANNEL = 4000;
    constexpr int NARROW_SAMPLES_PER_CHANNEL = 1000;
    constexpr size_t budget = 256 * 1024;
    history.reset(budget);
    for (uint64_t seq = 0; seq < WIDE_PHASE_BLOCKS; ++seq) {
        history.publish(history_block(seq, WIDE_CHANNELS, WIDE_SAMPLES_PER_CHANNEL));
    }
    const auto wide = history.status();
    EXPECT_GT(wide.evicted, 0U);
    EXPECT_LE(wide.retained_bytes, budget);

    for (uint64_t seq = WIDE_PHASE_BLOCKS; seq < END_SEQUENCE_EXCLUSIVE; ++seq) {
        history.publish(history_block(seq, 1, NARROW_SAMPLES_PER_CHANNEL));
    }
    const auto narrow = history.status();
    const size_t narrow_bytes =
        sizeof(hantek::core::SampleBatch) + 1 + NARROW_SAMPLES_PER_CHANNEL * sizeof(float);
    EXPECT_LE(narrow.bytes, budget);
    EXPECT_LE(narrow.retained_bytes, budget);
    EXPECT_GE(narrow.blocks, (budget / narrow_bytes) * 9 / 10);
    ASSERT_TRUE(narrow.last.has_value());
    ASSERT_TRUE(narrow.first.has_value());
    EXPECT_EQ(*narrow.last, 163U);
    EXPECT_EQ(*narrow.last - *narrow.first + 1, narrow.blocks);
}

TEST(BlockPoolTest, HistorySharedBlockSurvivesEviction) {
    hantek::service::AcquisitionHistory history;
    history.reset(64 * 1024);
    history.publish(history_block(0, 1, 1000));
    const auto held = history.share_range(history.generation(), 0, 1);
    ASSERT_TRUE(held.has_value());
    ASSERT_TRUE((*held)[0] != nullptr);
    for (uint64_t seq = 1; seq < 200; ++seq) {
        history.publish(history_block(seq, 1, 1000));
    }
    EXPECT_GT(history.status().first, 0U);
    const auto& block = *(*held)[0];
    EXPECT_EQ(block.sequence_id, 0U);
    ASSERT_EQ(block.channels[0].size(), 1000U);
    EXPECT_EQ(block.channels[0][999], 0.0F);
    const auto stale = history.share_range(history.generation() - 1, 0, 1);
    EXPECT_FALSE(stale.has_value());
}

TEST(BlockPoolTest, HistoryReaderOutlivesHistory) {
    using hantek::service::AcquisitionHistory;
    auto retained = [] {
        AcquisitionHistory history;
        history.publish(history_block(7, 1, 250'000));
        auto held = history.share_range(history.generation(), 7, 1);
        EXPECT_TRUE(held.has_value() && (*held)[0]);
        return std::move((*held)[0]);
    }();
    std::thread reader([block = std::move(retained)]() mutable {
        EXPECT_EQ(block->sequence_id, 7U);
        ASSERT_EQ(block->channels[0].size(), 250'000U);
        EXPECT_EQ(block->channels[0].front(), 7.0F);
        EXPECT_EQ(block->channels[0].back(), 7.0F);
        block.reset();
    });
    reader.join();
}

TEST(BlockPoolTest, HistoryBudgetIncludesPinnedBlocks) {
    using hantek::service::AcquisitionHistory;
    constexpr size_t HISTORY_BUDGET_BYTES = 1024 * 1024;
    constexpr int SAMPLES_PER_BLOCK = 250'000;
    AcquisitionHistory history(HISTORY_BUDGET_BYTES);
    for (uint64_t seq = 0; seq < 3; ++seq) {
        history.publish(history_block(seq, 1, SAMPLES_PER_BLOCK));
        const auto status = history.status();
        EXPECT_EQ(status.blocks, 1U);
        EXPECT_EQ(status.last, seq);
        EXPECT_EQ(status.retained_bytes, status.bytes + status.spare_bytes);
        EXPECT_LE(status.retained_bytes, HISTORY_BUDGET_BYTES);
    }
    auto held = history.share_range(history.generation(), 2, 1);
    ASSERT_TRUE(held.has_value());
    ASSERT_TRUE((*held)[0] != nullptr);
    history.reset(HISTORY_BUDGET_BYTES);
    const auto reset = history.status();
    EXPECT_EQ(reset.bytes, 0U);
    EXPECT_EQ(reset.spare_bytes, 0U);
    EXPECT_EQ(reset.retained_bytes, reset.detached_bytes);
    EXPECT_GE(reset.detached_bytes, 1'000'000U);
    history.publish(history_block(3, 1, SAMPLES_PER_BLOCK));
    EXPECT_EQ(history.status().blocks, 0U);
    EXPECT_EQ(history.status().missed, 1U);
    held.reset();
    EXPECT_EQ(history.status().retained_bytes, 0U);
    EXPECT_EQ(history.status().detached_bytes, 0U);
    history.publish(history_block(4, 1, SAMPLES_PER_BLOCK));
    EXPECT_EQ(history.status().last, 4U);
    EXPECT_LE(history.status().retained_bytes, HISTORY_BUDGET_BYTES);
}

TEST(BlockPoolTest, HistoryRejectsStaleSequences) {
    hantek::service::AcquisitionHistory history;
    history.publish(history_block(10, 1, 10));
    history.publish(history_block(12, 1, 10));
    history.publish(history_block(12, 1, 20));
    history.publish(history_block(11, 1, 20));
    const auto status = history.status();
    EXPECT_EQ(status.first, 10U);
    EXPECT_EQ(status.last, 12U);
    EXPECT_EQ(status.blocks, 2U);
    EXPECT_EQ(status.missed, 2U);
    const auto range = history.share_range(status.generation, 10, 3);
    ASSERT_TRUE(range.has_value());
    EXPECT_TRUE((*range)[0] != nullptr);
    EXPECT_TRUE((*range)[1] == nullptr);
    ASSERT_TRUE((*range)[2] != nullptr);
    EXPECT_EQ((*range)[2]->channels[0].size(), 10U);
    history.reset(status.budget);
    history.publish(history_block(0, 1, 10));
    EXPECT_EQ(history.status().last, 0U);
}

TEST(BlockPoolTest, HistoryRejectedPublishPreservesExistingWindow) {
    constexpr size_t HISTORY_BUDGET_BYTES = 1024 * 1024;
    constexpr int PINNED_BLOCK_SAMPLES = 150'000;
    constexpr int FOLLOWING_BLOCK_SAMPLES = 50'000;
    constexpr int CANDIDATE_BLOCK_SAMPLES = 200'000;
    hantek::service::AcquisitionHistory history(HISTORY_BUDGET_BYTES);
    history.publish(history_block(0, 1, PINNED_BLOCK_SAMPLES));
    auto pinned = history.share_range(history.generation(), 0, 1);
    ASSERT_TRUE(pinned.has_value() && (*pinned)[0]);
    history.publish(history_block(1, 1, FOLLOWING_BLOCK_SAMPLES));
    const auto before = history.status();
    EXPECT_EQ(before.blocks, 2U);
    EXPECT_EQ(before.missed, 0U);
    history.publish(history_block(2, 1, CANDIDATE_BLOCK_SAMPLES));
    const auto rejected = history.status();
    EXPECT_EQ(rejected.missed, 1U);
    EXPECT_EQ(rejected.evicted, before.evicted);
    EXPECT_EQ(rejected.first, before.first);
    EXPECT_EQ(rejected.last, before.last);
    EXPECT_EQ(rejected.blocks, before.blocks);
    pinned.reset();
    history.publish(history_block(3, 1, CANDIDATE_BLOCK_SAMPLES));
    const auto accepted = history.status();
    EXPECT_EQ(accepted.last, 3U);
    EXPECT_EQ(accepted.missed, 1U);
    EXPECT_LE(accepted.retained_bytes, HISTORY_BUDGET_BYTES);
}

TEST(BlockPoolTest, HistoryRequiresTemporalContinuity) {
    using namespace hantek;
    auto before = history_block(10, 1, 10);
    before.source = core::SignalSource::RecordingReplay;
    before.session_id = "recording-a";
    before.sample_rate_hz = 1000;
    before.timestamp_seconds = 0;
    auto after = before;
    after.sequence_id = 11;
    after.timestamp_seconds = 0.01;
    EXPECT_TRUE(service::contiguous_sample_batches(before, after, 0));
    auto missing_channel = after;
    missing_channel.channels[0].clear();
    missing_channel.raw_channels[0].clear();
    EXPECT_FALSE(service::contiguous_sample_batches(before, missing_channel, 0));
    after.configuration_segment_id = 1;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    after.configuration_segment_id = before.configuration_segment_id;
    after.transforms[0].display_v_per_div = 2.0F;
    EXPECT_TRUE(service::contiguous_sample_batches(before, after, 0));
    after.transforms[0].probe_attenuation = 10.0F;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    after.transforms[0].probe_attenuation = before.transforms[0].probe_attenuation;
    for (const auto field : {&core::ChannelTransform::cal_gain, &core::ChannelTransform::cal_zero,
                             &core::ChannelTransform::v_per_lsb, &core::ChannelTransform::cal_offset}) {
        auto changed = after;
        changed.transforms[0].*field = (before.transforms[0].*field) * 2 + 1;
        EXPECT_FALSE(service::contiguous_sample_batches(before, changed, 0));
    }
    after.transforms[0].inverted = true;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    after.transforms[0].inverted = false;
    after.channel_skew_ns[0] = 125.0;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    after.channel_skew_ns[0] = 0;
    after.timestamp_seconds = 5;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    after.timestamp_seconds = 0.01;
    after.session_id = "recording-b";
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    after.session_id = before.session_id;
    before.time_quality = after.time_quality = core::TimeQuality::InterpolatedOrInferred;
    EXPECT_TRUE(service::contiguous_sample_batches(before, after, 0));
    before.time_quality = after.time_quality = core::TimeQuality::Unknown;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    before.time_quality = after.time_quality = core::TimeQuality::InterpolatedOrInferred;
    before.host_timestamp_ns = 1'000'000'000;
    after.host_timestamp_ns = 1'010'000'000;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    after.time_quality = core::TimeQuality::HostMonotonic;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
    before.time_quality = after.time_quality;
    before.source = after.source = core::SignalSource::UsbHardware;
    EXPECT_FALSE(service::contiguous_sample_batches(before, after, 0));
}

TEST(BlockPoolTest, HistoryIgnoresUnusedProducerSessionCapacity) {
    hantek::service::AcquisitionHistory history;
    history.reset(4096);
    auto batch = history_block(0, 1, 10);
    batch.session_id = "capture";
    batch.session_id.reserve(8192);
    history.publish(batch);
    const auto status = history.status();
    EXPECT_EQ(status.blocks, 1U);
    EXPECT_EQ(status.missed, 0U);
    EXPECT_LE(status.retained_bytes, status.budget);
}

TEST(BlockPoolTest, HistoryDurationExcludesTimeBetweenBlocks) {
    hantek::service::AcquisitionHistory history;
    history.reset(4096);
    auto first = history_block(0, 1, 10);
    first.sample_rate_hz = 1000;
    history.publish(first);
    auto second = first;
    second.sequence_id = 1;
    second.timestamp_seconds = first.timestamp_seconds + 30;
    second.has_discontinuity = true;
    history.publish(second);
    EXPECT_EQ(history.status().blocks, 2U);
    EXPECT_LT(std::abs(history.status().retained_duration_sec - 0.02), 1e-9);

    auto raw = first;
    raw.channels[0].clear();
    raw.raw_channels[0].resize(10);
    for (uint64_t seq = 2; seq < 32; ++seq) {
        raw.sequence_id = seq;
        history.publish(raw);
    }
    const auto full = history.status();
    EXPECT_GT(full.evicted, 0U);
    ASSERT_TRUE(full.first.has_value());
    EXPECT_GE(*full.first, 2U);
    EXPECT_LT(std::abs(full.retained_duration_sec - 0.01 * full.blocks), 1e-9);

    raw.sequence_id = 32;
    raw.time_quality = hantek::core::TimeQuality::Unknown;
    history.publish(raw);
    const auto untimed = history.status();
    EXPECT_EQ(untimed.last, 32U);
    EXPECT_LT(std::abs(untimed.retained_duration_sec - 0.01 * (untimed.blocks - 1)), 1e-9);
    history.reset(4096);
    EXPECT_EQ(history.status().retained_duration_sec, 0.0);
}

TEST(BlockPoolTest, HistoryDoesNotReturnFlattenedGap) {
    hantek::service::AcquisitionHistory history;
    auto first = history_block(10, 1, 10);
    first.has_discontinuity = true;
    auto second = history_block(11, 1, 10);
    auto third = history_block(12, 1, 10);
    third.timestamp_seconds += 5.0;
    history.publish(first);
    history.publish(second);
    history.publish(third);
    bool continuous = false;
    const auto generation = history.generation();
    EXPECT_EQ(
        history.read_continuous_channel_span(generation, 10, 2, 0, continuous)
            .size(),
        20U);
    EXPECT_TRUE(continuous);
    EXPECT_TRUE(history.read_continuous_channel_span(generation, 10, 3, 0, continuous).empty());
    EXPECT_FALSE(continuous);
    EXPECT_TRUE(history.read_continuous_channel_span(generation, 10, 1, 1, continuous).empty());
    EXPECT_FALSE(continuous);
    EXPECT_TRUE(history.read_continuous_channel_span(generation, 9, 2, 0, continuous).empty());
    EXPECT_FALSE(continuous);

    history.reset(hantek::service::AcquisitionHistory::default_budget);
    auto partial = history_block(10, 1, 10);
    partial.channels[0].resize(8);
    partial.raw_channels[0].resize(10);
    history.publish(partial);
    history.publish(history_block(11, 1, 10));
    EXPECT_TRUE(history.read_continuous_channel_span(history.generation(), 10, 2, 0, continuous).empty());
    EXPECT_FALSE(continuous);
}
