#include "temp_directory.hpp"
#include <iostream>
#include <vector>
#include <filesystem>
#include <future>
#include <chrono>
#include <thread>
#include <cassert>
#include <atomic>
#include <mutex>
#include <cmath>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/service/acquisition.hpp"

using namespace hantek;
using namespace hantek::recording;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... ";
    try {
        test_func();
        std::cout << "OK\n";
        ++passed_tests;
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    } catch (...) {
        std::cout << "FAILED: unknown exception\n";
    }
}

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            throw std::runtime_error(std::string("Assertion failed: ") + #cond + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

void safe_remove(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

core::SampleBatch make_batch(uint64_t seq, size_t points = 100, uint8_t channel_mask = 0x01) {
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * 0.01;
    b.host_timestamp_ns = 1'000'000'000ULL + seq * 10'000'000ULL;
    b.sample_rate_hz = 25'000.0;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HostMonotonic;
    for (size_t ch = 0; ch < 8; ++ch) {
        if (channel_mask & (1u << ch)) {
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

// 1. Politica StopOnOverflow sob sink lento (15 ms de atraso artificial)
void test_policy_stop_on_overflow() {
    std::atomic<bool> hold_sink{true};
    std::vector<uint64_t> received_seqs;
    std::mutex rec_mutex;

    RecordingQueue queue([&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        while (hold_sink.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        std::lock_guard lock(rec_mutex);
        received_seqs.push_back(b.sequence_id);
        return {};
    }, {}, QueueOverflowPolicy::StopOnOverflow);

    TEST_ASSERT(queue.overflow_policy() == QueueOverflowPolicy::StopOnOverflow);

    // Preenche a capacidade exata (8 blocos)
    for (size_t i = 0; i < queue.capacity(); ++i) {
        bool ok = queue.submit(make_batch(i));
        TEST_ASSERT(ok);
    }
    TEST_ASSERT(queue.size() == queue.capacity());
    const auto full_stats = queue.statistics();
    TEST_ASSERT(full_stats.occupied_slots == queue.capacity() && full_stats.in_flight_bytes > 0);

    // O 9º bloco deve ser rejeitado e definir erro BufferOverflow
    bool overflow_ok = queue.submit(make_batch(100));
    TEST_ASSERT(!overflow_ok);
    TEST_ASSERT(queue.error() == core::DeviceError::BufferOverflow);
    TEST_ASSERT(queue.statistics().rejected >= 1);

    // Submissoes subsequentes continuam falhando
    TEST_ASSERT(!queue.submit(make_batch(101)));

    // Libera o consumidor para drenar os 8 blocos aceitos
    hold_sink.store(false);
    queue.finish();

    TEST_ASSERT(received_seqs.size() == queue.capacity());
    for (size_t i = 0; i < queue.capacity(); ++i) {
        TEST_ASSERT(received_seqs[i] == i);
    }
}

// 2. Politica DropAndRecordGap sob sink lento registrando Flag_GapDetected em arquivo
void test_policy_drop_and_record_gap_with_capture_file() {
    const std::filesystem::path capture_path = test::temp_directory() / "test_drop_gap.lsrec";
    safe_remove(capture_path);

    CaptureWriter writer;
    auto wr_open = writer.open(capture_path, 25'000.0, 0x01, SampleStorageFormat::Float32_Volts, 25'000.0);
    TEST_ASSERT(wr_open.has_value());

    std::atomic<bool> hold_sink{true};

    RecordingQueue queue([&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        while (hold_sink.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return writer.write_batch(b);
    }, [&]() {
        return writer.flush();
    }, QueueOverflowPolicy::DropAndRecordGap, 8);

    TEST_ASSERT(queue.overflow_policy() == QueueOverflowPolicy::DropAndRecordGap);

    // 1. Enche a fila de 8 blocos (0..7) enquanto o sink esta pausado
    for (uint64_t i = 0; i < queue.capacity(); ++i) {
        TEST_ASSERT(queue.submit(make_batch(i)));
    }

    // 2. Tenta submeter blocos excedentes (8..15) que serao descartados (DropAndRecordGap)
    for (uint64_t i = 8; i < 16; ++i) {
        bool ok = queue.submit(make_batch(i));
        TEST_ASSERT(!ok);
    }
    TEST_ASSERT(queue.statistics().rejected == 8);
    TEST_ASSERT(queue.statistics().gaps_detected == 8);
    TEST_ASSERT(queue.error() == core::DeviceError::None);

    // 3. Libera o sink para drenar os blocos iniciais
    hold_sink.store(false);
    const auto drain_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!queue.empty() && std::chrono::steady_clock::now() < drain_deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    TEST_ASSERT(queue.empty());

    // The source numbers only accepted blocks. The queue still knows it lost samples.
    for (uint64_t i = 8; i < 12; ++i) {
        TEST_ASSERT(queue.submit(make_batch(i)));
    }

    queue.finish();
    TEST_ASSERT(writer.close());

    // 5. Inspeciona o arquivo com CaptureReader para verificar deteccao da lacuna
    CaptureReader reader;
    auto rd_open = reader.open(capture_path);
    TEST_ASSERT(rd_open.has_value());

    auto batches_res = reader.read_all_batches();
    TEST_ASSERT(batches_res.has_value());
    const auto& batches = *batches_res;

    // Total de blocos escritos no arquivo: 8 iniciais + 4 finais = 12 blocos
    TEST_ASSERT(batches.size() == 12);
    TEST_ASSERT(reader.gaps_detected() == 1);
    TEST_ASSERT(batches[8].sequence_id == 8 && batches[8].has_discontinuity);
    TEST_ASSERT(queue.statistics().rejected == 8);

    reader.close();
    safe_remove(capture_path);
}

// 3. Politica BlockProducer aguardando espaco sem perdas sob backpressure
void test_policy_block_producer() {
    using namespace std::chrono_literals;
    std::vector<uint64_t> written_seqs;
    std::promise<void> release_sink;
    auto sink_gate = release_sink.get_future();

    RecordingQueue queue([&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        if (sink_gate.wait_for(5s) != std::future_status::ready)
            return std::unexpected(core::DeviceError::Timeout);
        written_seqs.push_back(b.sequence_id);
        return {};
    }, {}, QueueOverflowPolicy::BlockProducer, 3);
    queue.set_block_timeout(3s);

    for (size_t i = 0; i < queue.capacity(); ++i) {
        const bool queued = queue.submit(make_batch(i));
        if (!queued) release_sink.set_value();
        TEST_ASSERT(queued);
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

    TEST_ASSERT(full && started && blocked && accepted);
    TEST_ASSERT(queue.statistics().rejected == 0);
    TEST_ASSERT(queue.error() == core::DeviceError::None);
    TEST_ASSERT((written_seqs == std::vector<uint64_t>{0, 1, 2, 3}));
}

// 4. Politica BlockProducer com timeout configurado
void test_policy_block_producer_timeout() {
    using namespace std::chrono_literals;
    std::promise<void> release_sink;
    auto sink_gate = release_sink.get_future();

    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        if (sink_gate.wait_for(5s) != std::future_status::ready)
            return std::unexpected(core::DeviceError::Timeout);
        return {};
    }, {}, QueueOverflowPolicy::BlockProducer, 3);

    queue.set_block_timeout(40ms);
    TEST_ASSERT(queue.block_timeout() == 40ms);

    // Preenche capacidade
    for (size_t i = 0; i < queue.capacity(); ++i) {
        const bool queued = queue.submit(make_batch(i));
        if (!queued) release_sink.set_value();
        TEST_ASSERT(queued);
    }

    // Proximo submit deve bloquear por ~40ms e entao retornar timeout/BufferOverflow
    const auto t0 = std::chrono::steady_clock::now();
    bool res = queue.submit(make_batch(999));
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    release_sink.set_value();
    queue.finish();

    TEST_ASSERT(!res);
    TEST_ASSERT(elapsed >= 35);
    TEST_ASSERT(queue.error() == core::DeviceError::BufferOverflow);
    TEST_ASSERT(queue.statistics().rejected == 1);

}

void test_failed_queue_wakes_blocked_producer(bool cancel, bool sink_succeeds) {
    using namespace std::chrono_literals;
    std::promise<void> release_sink;
    auto sink_gate = release_sink.get_future();
    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        if (sink_gate.wait_for(5s) != std::future_status::ready)
            return std::unexpected(core::DeviceError::Timeout);
        if (!sink_succeeds) return std::unexpected(core::DeviceError::IoError);
        return {};
    }, {}, QueueOverflowPolicy::BlockProducer, 2);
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

    TEST_ASSERT(filled && started && blocked && woke_promptly && !accepted);
    const auto stats = queue.statistics();
    TEST_ASSERT(stats.rejected == 1 && stats.abandoned == (sink_succeeds ? 1u : 2u));
    TEST_ASSERT(stats.occupied_slots == 0 && stats.in_flight_bytes == 0);
    TEST_ASSERT(queue.error() == (cancel ? core::DeviceError::OperationCancelled : core::DeviceError::IoError));
}

// 5. Abort de emergencia fecha em tempo deterministico (< 100 ms) mesmo sob backlog
void test_emergency_abort_deterministic_time() {
    std::atomic<bool> sink_started{false};

    // Sink lento
    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        sink_started.store(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return {};
    }, {});

    // Enche toda a capacidade
    for (size_t i = 0; i < queue.capacity(); ++i) {
        queue.submit(make_batch(i));
    }

    const auto t0 = std::chrono::steady_clock::now();
    queue.emergency_abort();
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    // Critério: tempo determinístico < 100 ms
    std::cout << "[TEMPO ABORT: " << elapsed_ms << " ms] ";
    TEST_ASSERT(elapsed_ms < 100);
    TEST_ASSERT(queue.size() == 0);
    const auto drained_stats = queue.statistics();
    TEST_ASSERT(drained_stats.occupied_slots == 0 && drained_stats.in_flight_bytes == 0);
    TEST_ASSERT(queue.in_flight_bytes() == 0);
    TEST_ASSERT(queue.statistics().abandoned > 0);
    TEST_ASSERT(queue.error() == core::DeviceError::OperationCancelled);

    // Futuras chamadas a submit falham de imediato
    TEST_ASSERT(!queue.submit(make_batch(55)));
}

// 6. Contabilidade de bytes em transito e da reserva reutilizavel
void test_memory_and_in_flight_accounting() {
    std::atomic<bool> hold{true};

    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        while (hold.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return {};
    }, {});

    const auto empty = queue.statistics();
    constexpr size_t pts = 1000;
    for (size_t i = 0; i < 4; ++i) {
        queue.submit(make_batch(i, pts, 0xFF));
    }

    const auto full = queue.statistics();
    const size_t allocated = queue.allocated_memory_bytes();
    hold.store(false);
    queue.finish();

    constexpr size_t payload = 4 * 8 * pts * (sizeof(core::VoltageSample) + sizeof(core::RawSample));
    TEST_ASSERT(empty.in_flight_bytes == 0 && empty.peak_in_flight_bytes == 0);
    TEST_ASSERT(full.occupied_slots == 4 && full.in_flight_bytes >= payload);
    TEST_ASSERT(full.retained_bytes == allocated && allocated >= empty.retained_bytes + payload);
    const auto drained = queue.statistics();
    TEST_ASSERT(drained.in_flight_bytes == 0 && drained.retained_bytes == allocated);
    TEST_ASSERT(full.peak_in_flight_bytes == full.in_flight_bytes &&
                drained.peak_in_flight_bytes == full.peak_in_flight_bytes);
}

// A large queue must cost memory only for the backlog it actually held.
// Before the queue rewound on drain, every submit advanced through the ring and
// grew each slot in turn, retaining capacity x block size (321 MB at 4096
// simulator blocks on the Pi) even when it never held more than one block.
void test_large_capacity_retains_only_peak_backlog() {
    RecordingQueue queue([](const core::SampleBatch&) -> std::expected<void, core::DeviceError> { return {}; },
                         {}, QueueOverflowPolicy::StopOnOverflow, RecordingQueue::max_capacity_limit);
    constexpr size_t pts = 1000;
    const auto empty = queue.statistics().retained_bytes;
    for (size_t i = 0; i < 3 * RecordingQueue::max_capacity_limit; ++i) {
        TEST_ASSERT(queue.submit(make_batch(i, pts, 0xFF)));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (queue.statistics().occupied_slots != 0 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        TEST_ASSERT(queue.statistics().occupied_slots == 0);
    }
    const auto stats = queue.statistics();
    queue.finish();
    constexpr size_t block = 8 * pts * (sizeof(core::VoltageSample) + sizeof(core::RawSample));
    TEST_ASSERT(stats.peak_size <= 2);
    TEST_ASSERT(stats.retained_bytes - empty <= 2 * block + 4096);
}

// 7. Preservacao de amostras brutas raw16 na fila sem recalculolos repetidos
void test_raw16_preservation_in_queue() {
    core::SampleBatch received_batch;
    std::mutex mtx;

    RecordingQueue queue([&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        std::lock_guard lock(mtx);
        received_batch = b;
        return {};
    }, {});

    core::SampleBatch source_batch;
    source_batch.sequence_id = 42;
    source_batch.sample_rate_hz = 50'000.0;
    // Canal 0: valores conhecidos de ADC
    source_batch.raw_channels[0] = {0x0000, 0x0123, 0x0ABC, 0x0FFF};
    // Canal 7: outros valores
    source_batch.raw_channels[7] = {0x0001, 0x07FF, 0x0800, 0x0FFE};

    bool ok = queue.submit(source_batch);
    TEST_ASSERT(ok);

    queue.finish();

    TEST_ASSERT(received_batch.sequence_id == 42);
    TEST_ASSERT(received_batch.raw_channels[0].size() == 4);
    TEST_ASSERT(received_batch.raw_channels[0][0] == 0x0000);
    TEST_ASSERT(received_batch.raw_channels[0][1] == 0x0123);
    TEST_ASSERT(received_batch.raw_channels[0][2] == 0x0ABC);
    TEST_ASSERT(received_batch.raw_channels[0][3] == 0x0FFF);

    TEST_ASSERT(received_batch.raw_channels[7].size() == 4);
    TEST_ASSERT(received_batch.raw_channels[7][0] == 0x0001);
    TEST_ASSERT(received_batch.raw_channels[7][1] == 0x07FF);
    TEST_ASSERT(received_batch.raw_channels[7][2] == 0x0800);
    TEST_ASSERT(received_batch.raw_channels[7][3] == 0x0FFE);
}

// 8. Desacoplamento do Preview: lentidao de renderizacao/UI nao afeta gravacao
void test_preview_decoupling_under_heavy_load() {
    service::Preview preview;
    preview.reset();

    // Thread de UI lenta que consulta preview segurando ou lendo periodicamente
    std::jthread slow_ui([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            auto [rev, snapshot] = preview.read(512, "");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });

    uint64_t recording_blocks_written = 0;
    RecordingQueue queue([&](const core::SampleBatch&) -> std::expected<void, core::DeviceError> {
        ++recording_blocks_written;
        return {};
    }, {});

    // Produtor rapido de aquisicao disparando 30 blocos
    for (uint64_t i = 0; i < 30; ++i) {
        auto batch = make_batch(i, 500, 0x03);
        preview.publish(batch);
        TEST_ASSERT(queue.submit(batch));
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    slow_ui.request_stop();
    slow_ui.join();
    queue.finish();

    // A gravacao recebeu 100% dos blocos sem nenhuma perda
    TEST_ASSERT(recording_blocks_written == 30);
    TEST_ASSERT(queue.statistics().rejected == 0);
    TEST_ASSERT(queue.error() == core::DeviceError::None);

    // O preview descartou frames que excederam a taxa de amostragem de tela (10 Hz)
    TEST_ASSERT(preview.preview_drops() > 0);
}

} // namespace


// 9. Capacidade escolhida por sessao: limites aplicados e ocupacao exata
void test_runtime_capacity() {
    const auto never = [](const core::SampleBatch&) -> std::expected<void, core::DeviceError> { return {}; };
    {
        RecordingQueue tiny(never, {}, QueueOverflowPolicy::StopOnOverflow, 0);
        TEST_ASSERT(tiny.capacity() == RecordingQueue::min_capacity);
        RecordingQueue huge(never, {}, QueueOverflowPolicy::StopOnOverflow, 1'000'000);
        TEST_ASSERT(huge.capacity() == RecordingQueue::max_capacity_limit);
        RecordingQueue standard(never);
        TEST_ASSERT(standard.capacity() == RecordingQueue::default_capacity);
    }
    std::atomic<bool> hold{true};
    std::vector<uint64_t> received;
    RecordingQueue queue([&](const core::SampleBatch& b) -> std::expected<void, core::DeviceError> {
        while (hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        received.push_back(b.sequence_id);
        return {};
    }, {}, QueueOverflowPolicy::StopOnOverflow, 3);
    TEST_ASSERT(queue.capacity() == 3);
    // The consumer may already hold the first slot; the queue still counts it.
    for (uint64_t i = 0; i < 3; ++i) TEST_ASSERT(queue.submit(make_batch(i)));
    TEST_ASSERT(!queue.submit(make_batch(3)));
    TEST_ASSERT(queue.error() == core::DeviceError::BufferOverflow);
    hold.store(false);
    queue.finish();
    TEST_ASSERT((received == std::vector<uint64_t>{0, 1, 2}));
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
            if (release.wait_for(2s) != std::future_status::ready)
                return std::unexpected(core::DeviceError::Timeout);
            if (fail_flush) return std::unexpected(core::DeviceError::IoError);
        }
        return {};
    }, QueueOverflowPolicy::StopOnOverflow, 3);

    TEST_ASSERT(queue.submit(make_batch(0)));
    TEST_ASSERT(entered.wait_for(2s) == std::future_status::ready);
    for (uint64_t sequence = 1; sequence <= 3; ++sequence)
        TEST_ASSERT(queue.submit(make_batch(sequence)));
    const auto stalled = queue.statistics();
    flush_release.set_value();
    queue.finish();
    const auto final = queue.statistics();
    TEST_ASSERT(stalled.occupied_slots == 3 && stalled.peak_size == 3);
    TEST_ASSERT(final.occupied_slots == 0 && final.in_flight_bytes == 0 && final.rejected == 0);
    TEST_ASSERT(final.max_flush_ns > 0);
    if (fail_flush) {
        TEST_ASSERT(queue.error() == core::DeviceError::IoError && final.abandoned == 3);
        TEST_ASSERT(received == std::vector<uint64_t>{0});
    } else {
        TEST_ASSERT(queue.error() == core::DeviceError::None && final.abandoned == 0);
        TEST_ASSERT((received == std::vector<uint64_t>{0, 1, 2, 3}));
    }
}

int main() {
    std::cout << "=== TestRecordingQueueControl (G15) ===\n";
    run_test("test_policy_stop_on_overflow", test_policy_stop_on_overflow);
    run_test("test_policy_drop_and_record_gap_with_capture_file", test_policy_drop_and_record_gap_with_capture_file);
    run_test("test_policy_block_producer", test_policy_block_producer);
    run_test("test_policy_block_producer_timeout", test_policy_block_producer_timeout);
    run_test("test_emergency_abort_wakes_blocked_producer", [] {
        test_failed_queue_wakes_blocked_producer(true, true);
        test_failed_queue_wakes_blocked_producer(true, false);
    });
    run_test("test_sink_failure_wakes_blocked_producer", [] {
        test_failed_queue_wakes_blocked_producer(false, false);
    });
    run_test("test_emergency_abort_deterministic_time", test_emergency_abort_deterministic_time);
    run_test("test_memory_and_in_flight_accounting", test_memory_and_in_flight_accounting);
    run_test("test_raw16_preservation_in_queue", test_raw16_preservation_in_queue);
    run_test("test_preview_decoupling_under_heavy_load", test_preview_decoupling_under_heavy_load);
    run_test("test_runtime_capacity", test_runtime_capacity);
    run_test("large capacity retains only the peak backlog", test_large_capacity_retains_only_peak_backlog);
    run_test("queue absorbs a periodic flush stall", [] { check_periodic_flush_stall(false); });
    run_test("queue accounts for pending blocks when periodic flush fails",
             [] { check_periodic_flush_stall(true); });

    std::cout << "\nResultado: " << passed_tests << "/" << total_tests << " testes passaram com sucesso.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
