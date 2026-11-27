#include "hantek/core/block_pool.hpp"
#include "hantek/service/acquisition.hpp"
#include <iostream>
#include <cassert>
#include <thread>
#include <atomic>
#include <vector>

namespace {

void test_sample_batch_pool_basic() {
    hantek::core::SampleBatchPool pool(16, 2000);
    assert(pool.spare_count() == 0);
    assert(pool.recycled_hits() == 0);
    assert(pool.fresh_allocations() == 0);

    // 1. Acquire from empty pool
    auto batch1 = pool.acquire();
    assert(pool.fresh_allocations() == 1);

    // Populate some data with capacity
    batch1.sequence_id = 42;
    batch1.channels[0].reserve(2000);
    batch1.channels[0].assign(1000, 1.23f);
    batch1.raw_channels[0].reserve(2000);
    batch1.raw_channels[0].assign(1000, 2048);

    // 2. Recycle into pool
    pool.recycle(std::move(batch1));
    assert(pool.spare_count() == 1);

    // 3. Acquire again - should reuse recycled instance
    auto batch2 = pool.acquire();
    assert(pool.spare_count() == 0);
    assert(pool.recycled_hits() == 1);
    assert(pool.fresh_allocations() == 1); // No new allocation
    assert(batch2.sequence_id == 0); // Metadata cleared
    assert(batch2.channels[0].empty()); // Samples cleared
    assert(batch2.channels[0].capacity() >= 2000); // Capacity retained

    std::cout << "[PASS] test_sample_batch_pool_basic\n";
}

void test_acquisition_history_budget_and_pool() {
    hantek::service::AcquisitionHistory history;

    // Configure 512 KiB budget for fast rollover testing
    constexpr size_t test_budget = 512 * 1024;
    history.reset(test_budget);

    auto status0 = history.status();
    assert(status0.budget == test_budget);
    assert(status0.bytes == 0);
    assert(status0.blocks == 0);
    assert(status0.evicted == 0);
    assert(status0.missed == 0);
    (void)status0;

    // Create 100 sample batches of 1000 samples across 8 channels
    constexpr size_t num_blocks = 100;
    for (uint64_t seq = 0; seq < num_blocks; ++seq) {
        hantek::core::SampleBatch b;
        b.sequence_id = seq;
        b.sample_rate_hz = 100000.0;
        b.timestamp_seconds = static_cast<double>(seq) * 0.01;
        for (size_t ch = 0; ch < 8; ++ch) {
            b.channels[ch].assign(1000, static_cast<float>(seq + ch));
        }
        history.publish(b);

        auto s = history.status();
        assert(s.bytes <= test_budget);
        assert(s.peak_bytes <= test_budget);
        (void)s;
    }

    auto final_status = history.status();
    assert(final_status.evicted > 0);
    assert(final_status.missed == 0);
    assert(final_status.first.has_value());
    assert(final_status.last.has_value());
    assert(*final_status.last == num_blocks - 1);
    assert(*final_status.first > 0);
    assert(final_status.retained_duration_sec > 0.0);

    // Verify reading range of multiple blocks up to max_query_blocks (64)
    const uint64_t first_available = *final_status.first;
    const size_t available_count = static_cast<size_t>(*final_status.last - first_available + 1);
    const size_t query_count = std::min<size_t>(available_count, 16);

    auto range = history.read_range(final_status.generation, first_available, query_count);
    assert(range.has_value());
    assert(range->size() == query_count);
    for (size_t i = 0; i < query_count; ++i) {
        assert((*range)[i].has_value());
        assert((*range)[i]->sequence_id == first_available + i);
    }

    // Verify continuous channel span query
    bool continuous = false;
    auto span = history.read_continuous_channel_span(final_status.generation, first_available,
                                                    query_count, 0, continuous);
    assert(continuous);
    assert(span.size() == query_count * 1000);

    std::cout << "[PASS] test_acquisition_history_budget_and_pool\n";
}

void test_acquisition_history_concurrency() {
    hantek::service::AcquisitionHistory history;
    constexpr size_t test_budget = 4 * 1024 * 1024; // 4 MiB
    history.reset(test_budget);

    std::atomic_bool stop_flag{false};
    std::atomic<uint64_t> published_count{0};
    std::atomic<uint64_t> read_success_count{0};

    // Producer thread
    std::thread producer([&] {
        for (uint64_t seq = 0; seq < 3000; ++seq) {
            hantek::core::SampleBatch b;
            b.sequence_id = seq;
            b.sample_rate_hz = 200000.0;
            b.timestamp_seconds = static_cast<double>(seq) * 0.005;
            for (size_t ch = 0; ch < 4; ++ch) {
                b.channels[ch].assign(500, static_cast<float>(seq));
            }
            history.publish(b);
            published_count.fetch_add(1, std::memory_order_relaxed);
            if (seq % 100 == 0) {
                std::this_thread::yield();
            }
        }
        stop_flag.store(true);
    });

    // Consumer thread 1: reading ranges
    std::thread consumer1([&] {
        while (!stop_flag.load(std::memory_order_relaxed)) {
            auto s = history.status();
            if (s.first && s.last && *s.last >= *s.first) {
                uint64_t start = *s.first;
                size_t count = std::min<size_t>(static_cast<size_t>(*s.last - start + 1), 8);
                if (count > 0) {
                    auto r = history.read_range(s.generation, start, count);
                    if (r) read_success_count.fetch_add(1, std::memory_order_relaxed);
                }
            }
            std::this_thread::yield();
        }
    });

    // Consumer thread 2: reading continuous spans
    std::thread consumer2([&] {
        while (!stop_flag.load(std::memory_order_relaxed)) {
            auto s = history.status();
            if (s.last && *s.last > 2) {
                bool continuous = false;
                auto data = history.read_continuous_channel_span(s.generation, *s.last - 2, 2, 0, continuous);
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
    assert(final_status.missed == 0); // Must be zero dropped batches under concurrent load!
    assert(published_count.load() == 3000);
    assert(read_success_count.load() > 0);
    (void)final_status;

    std::cout << "[PASS] test_acquisition_history_concurrency (zero missed blocks under load)\n";
}

} // namespace

hantek::core::SampleBatch history_block(uint64_t sequence, size_t channels, size_t points) {
    hantek::core::SampleBatch batch;
    batch.sequence_id = sequence;
    batch.sample_rate_hz = 100'000.0;
    batch.timestamp_seconds = static_cast<double>(sequence) * static_cast<double>(points) / batch.sample_rate_hz;
    for (size_t ch = 0; ch < channels; ++ch) batch.channels[ch].assign(points, static_cast<float>(sequence));
    return batch;
}

// Recycled buffers from a wide configuration must not inflate the accounting
// of later narrow blocks and shrink the retained history.
void test_history_spare_capacity_does_not_inflate_budget() {
    hantek::service::AcquisitionHistory history;
    constexpr size_t budget = 256 * 1024;
    history.reset(budget);
    for (uint64_t seq = 0; seq < 64; ++seq) history.publish(history_block(seq, 8, 4000));
    const auto wide = history.status();
    assert(wide.evicted > 0 && wide.retained_bytes <= budget);
    for (uint64_t seq = 64; seq < 164; ++seq) history.publish(history_block(seq, 1, 1000));
    const auto narrow = history.status();
    const size_t narrow_bytes = sizeof(hantek::core::SampleBatch) + 1 + 1000 * sizeof(float);
    assert(narrow.bytes <= budget);
    assert(narrow.retained_bytes <= budget);
    // At least 90% of the budget is used by narrow blocks at their real size.
    assert(narrow.blocks >= (budget / narrow_bytes) * 9 / 10);
    assert(*narrow.last == 163 && *narrow.last - *narrow.first + 1 == narrow.blocks);
    std::cout << "[PASS] test_history_spare_capacity_does_not_inflate_budget (" << narrow.blocks << " blocks)\n";
}

// A reader that holds a block keeps it intact while the producer evicts and
// reuses other buffers.
void test_history_shared_block_survives_eviction() {
    hantek::service::AcquisitionHistory history;
    history.reset(64 * 1024);
    history.publish(history_block(0, 1, 1000));
    const auto held = history.share_range(history.generation(), 0, 1);
    assert(held && (*held)[0]);
    for (uint64_t seq = 1; seq < 200; ++seq) history.publish(history_block(seq, 1, 1000));
    assert(history.status().first > 0);
    const auto& block = *(*held)[0];
    assert(block.sequence_id == 0 && block.channels[0].size() == 1000 && block.channels[0][999] == 0.0f);
    const auto stale = history.share_range(history.generation() - 1, 0, 1);
    assert(!stale);
    std::cout << "[PASS] test_history_shared_block_survives_eviction\n";
}

void test_history_reader_outlives_history() {
    using hantek::service::AcquisitionHistory;
    auto retained = [] {
        AcquisitionHistory history;
        history.publish(history_block(7, 1, 250'000));
        auto held = history.share_range(history.generation(), 7, 1);
        assert(held && (*held)[0]);
        return std::move((*held)[0]);
    }();
    std::thread reader([block = std::move(retained)]() mutable {
        assert(block->sequence_id == 7);
        assert(block->channels[0].size() == 250'000);
        assert(block->channels[0].front() == 7.0f && block->channels[0].back() == 7.0f);
        block.reset();
    });
    reader.join();
}

void test_history_budget_includes_pinned_blocks() {
    using hantek::service::AcquisitionHistory;
    constexpr size_t budget = 1024 * 1024;
    AcquisitionHistory history(budget);
    for (uint64_t seq = 0; seq < 3; ++seq) {
        history.publish(history_block(seq, 1, 250'000));
        const auto status = history.status();
        assert(status.blocks == 1 && status.last == seq);
        assert(status.retained_bytes == status.bytes + status.spare_bytes && status.retained_bytes <= budget);
    }
    auto held = history.share_range(history.generation(), 2, 1);
    assert(held && (*held)[0]);
    history.reset(budget);
    const auto reset = history.status();
    assert(reset.bytes == 0 && reset.spare_bytes == 0 &&
           reset.retained_bytes == reset.detached_bytes && reset.detached_bytes >= 1'000'000);
    history.publish(history_block(3, 1, 250'000));
    assert(history.status().blocks == 0 && history.status().missed == 1);
    held.reset();
    assert(history.status().retained_bytes == 0 && history.status().detached_bytes == 0);
    history.publish(history_block(4, 1, 250'000));
    assert(history.status().last == 4 && history.status().retained_bytes <= budget);
}

void test_history_rejects_stale_sequences() {
    hantek::service::AcquisitionHistory history;
    history.publish(history_block(10, 1, 10));
    history.publish(history_block(12, 1, 10));
    history.publish(history_block(12, 1, 20));
    history.publish(history_block(11, 1, 20));
    const auto status = history.status();
    assert(status.first == 10 && status.last == 12 && status.blocks == 2 && status.missed == 2);
    const auto range = history.share_range(status.generation, 10, 3);
    assert(range && (*range)[0] && !(*range)[1] && (*range)[2]);
    assert((*range)[2]->channels[0].size() == 10);
    history.reset(status.budget);
    history.publish(history_block(0, 1, 10));
    assert(history.status().last == 0);
}

void test_history_rejected_publish_preserves_existing_window() {
    constexpr size_t budget = 1024 * 1024;
    hantek::service::AcquisitionHistory history(budget);
    history.publish(history_block(0, 1, 150'000));
    auto pinned = history.share_range(history.generation(), 0, 1);
    assert(pinned && (*pinned)[0]);
    history.publish(history_block(1, 1, 50'000));
    const auto before = history.status();
    assert(before.blocks == 2 && before.missed == 0);
    history.publish(history_block(2, 1, 200'000));
    const auto rejected = history.status();
    assert(rejected.missed == 1 && rejected.evicted == before.evicted);
    assert(rejected.first == before.first && rejected.last == before.last && rejected.blocks == before.blocks);
    pinned.reset();
    history.publish(history_block(3, 1, 200'000));
    const auto accepted = history.status();
    assert(accepted.last == 3 && accepted.missed == 1 && accepted.retained_bytes <= budget);
}

void test_history_requires_temporal_continuity() {
    using namespace hantek;
    auto before = history_block(10, 1, 10);
    before.source = core::SignalSource::RecordingReplay;
    before.session_id = "recording-a";
    before.sample_rate_hz = 1000;
    before.timestamp_seconds = 0;
    auto after = before;
    after.sequence_id = 11;
    after.timestamp_seconds = 0.01;
    assert(service::contiguous_sample_batches(before, after, 0));
    auto missing_channel = after;
    missing_channel.channels[0].clear();
    missing_channel.raw_channels[0].clear();
    assert(!service::contiguous_sample_batches(before, missing_channel, 0));
    after.configuration_segment_id = 1;
    assert(!service::contiguous_sample_batches(before, after, 0));
    after.configuration_segment_id = before.configuration_segment_id;
    after.transforms[0].display_v_per_div = 2.0f;
    assert(service::contiguous_sample_batches(before, after, 0));
    after.transforms[0].probe_attenuation = 10.0f;
    assert(!service::contiguous_sample_batches(before, after, 0));
    after.transforms[0].probe_attenuation = before.transforms[0].probe_attenuation;
    for (const auto field : {&core::ChannelTransform::cal_gain, &core::ChannelTransform::cal_zero,
                             &core::ChannelTransform::v_per_lsb, &core::ChannelTransform::cal_offset}) {
        auto changed = after;
        changed.transforms[0].*field = (before.transforms[0].*field) * 2 + 1;
        assert(!service::contiguous_sample_batches(before, changed, 0));
    }
    after.transforms[0].inverted = true;
    assert(!service::contiguous_sample_batches(before, after, 0));
    after.transforms[0].inverted = false;
    after.channel_skew_ns[0] = 125.0;
    assert(!service::contiguous_sample_batches(before, after, 0));
    after.channel_skew_ns[0] = 0;
    after.timestamp_seconds = 5;
    assert(!service::contiguous_sample_batches(before, after, 0));
    after.timestamp_seconds = 0.01;
    after.session_id = "recording-b";
    assert(!service::contiguous_sample_batches(before, after, 0));
    after.session_id = before.session_id;
    before.time_quality = after.time_quality = core::TimeQuality::InterpolatedOrInferred;
    assert(service::contiguous_sample_batches(before, after, 0));
    before.time_quality = after.time_quality = core::TimeQuality::Unknown;
    assert(!service::contiguous_sample_batches(before, after, 0));
    before.time_quality = after.time_quality = core::TimeQuality::InterpolatedOrInferred;
    before.host_timestamp_ns = 1'000'000'000;
    after.host_timestamp_ns = 1'010'000'000;
    assert(!service::contiguous_sample_batches(before, after, 0));
    after.time_quality = core::TimeQuality::HostMonotonic;
    assert(!service::contiguous_sample_batches(before, after, 0));
    before.time_quality = after.time_quality;
    before.source = after.source = core::SignalSource::UsbHardware;
    assert(!service::contiguous_sample_batches(before, after, 0));
}

void test_history_ignores_unused_producer_session_capacity() {
    hantek::service::AcquisitionHistory history;
    history.reset(4096);
    auto batch = history_block(0, 1, 10);
    batch.session_id = "capture";
    batch.session_id.reserve(8192);
    history.publish(batch);
    const auto status = history.status();
    assert(status.blocks == 1 && status.missed == 0);
    assert(status.retained_bytes <= status.budget);
}

void test_history_duration_excludes_time_between_blocks() {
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
    assert(history.status().blocks == 2);
    assert(std::abs(history.status().retained_duration_sec - 0.02) < 1e-9);

    auto raw = first;
    raw.channels[0].clear();
    raw.raw_channels[0].resize(10);
    for (uint64_t seq = 2; seq < 32; ++seq) {
        raw.sequence_id = seq;
        history.publish(raw);
    }
    const auto full = history.status();
    assert(full.evicted > 0 && full.first && *full.first >= 2);
    assert(std::abs(full.retained_duration_sec - 0.01 * full.blocks) < 1e-9);

    raw.sequence_id = 32;
    raw.time_quality = hantek::core::TimeQuality::Unknown;
    history.publish(raw);
    const auto untimed = history.status();
    assert(untimed.last == 32);
    assert(std::abs(untimed.retained_duration_sec - 0.01 * (untimed.blocks - 1)) < 1e-9);
    history.reset(4096);
    assert(history.status().retained_duration_sec == 0.0);
}

void test_history_does_not_return_a_flattened_gap() {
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
    assert(history.read_continuous_channel_span(generation, 10, 2, 0, continuous).size() == 20 && continuous);
    assert(history.read_continuous_channel_span(generation, 10, 3, 0, continuous).empty() && !continuous);
    assert(history.read_continuous_channel_span(generation, 10, 1, 1, continuous).empty() && !continuous);
    assert(history.read_continuous_channel_span(generation, 9, 2, 0, continuous).empty() && !continuous);

    history.reset(hantek::service::AcquisitionHistory::default_budget);
    auto partial = history_block(10, 1, 10);
    partial.channels[0].resize(8);
    partial.raw_channels[0].resize(10);
    history.publish(partial);
    history.publish(history_block(11, 1, 10));
    assert(history.read_continuous_channel_span(history.generation(), 10, 2, 0, continuous).empty() && !continuous);
}

int main() {
    std::cout << "Running test_block_pool (C06)...\n";
    test_history_spare_capacity_does_not_inflate_budget();
    test_history_shared_block_survives_eviction();
    test_history_reader_outlives_history();
    test_history_budget_includes_pinned_blocks();
    test_history_rejects_stale_sequences();
    test_history_rejected_publish_preserves_existing_window();
    test_history_requires_temporal_continuity();
    test_history_ignores_unused_producer_session_capacity();
    test_history_duration_excludes_time_between_blocks();
    test_history_does_not_return_a_flattened_gap();
    test_sample_batch_pool_basic();
    test_acquisition_history_budget_and_pool();
    test_acquisition_history_concurrency();
    std::cout << "All C06 block pool and continuous history tests passed!\n";
    return 0;
}
