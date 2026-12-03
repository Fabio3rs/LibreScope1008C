#include <gtest/gtest.h>
// Local (synthetic/CSV) history accumulation in OscilloscopeController.
// Regression: the timer compared each batch with latest_batch_ (the same batch it had just
// copied), so every tick restarted the history and only one block was ever retained.
#include <iostream>
#include <stdexcept>
#include <string>
#include <QCoreApplication>
#include <QElapsedTimer>

#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;

namespace {
using presentation::LocalHistoryOrigin;
using presentation::LocalHistoryStep;
using presentation::classify_local_history_step;

static int total_tests = 0;
static int passed_tests = 0;

#define TEST_ASSERT(cond) do { \
    if (!(cond)) throw std::runtime_error("Assertion failed: " #cond " at line " + std::to_string(__LINE__)); \
} while (0)

template <typename Func>
void run_test(const char* name, Func f) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... " << std::flush;
    try {
        f();
        ++passed_tests;
        std::cout << "OK\n";
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    }
}

static core::SampleBatch make_batch(core::SignalSource source, std::string session, uint64_t sequence) {
    core::SampleBatch batch;
    batch.source = source;
    batch.session_id = std::move(session);
    batch.sequence_id = sequence;
    return batch;
}

void test_classification() {
    using core::SignalSource;
    const auto sim = SignalSource::Simulated;
    TEST_ASSERT(classify_local_history_step(std::nullopt, make_batch(sim, "", 0)) == LocalHistoryStep::Restart);
    const std::optional<LocalHistoryOrigin> last = LocalHistoryOrigin{sim, "a", 5};
    TEST_ASSERT(classify_local_history_step(last, make_batch(sim, "a", 5)) == LocalHistoryStep::Repeat);
    TEST_ASSERT(classify_local_history_step(last, make_batch(sim, "a", 6)) == LocalHistoryStep::Append);
    // Batches skipped by the timer still belong to the same run.
    TEST_ASSERT(classify_local_history_step(last, make_batch(sim, "a", 9)) == LocalHistoryStep::Append);
    TEST_ASSERT(classify_local_history_step(last, make_batch(sim, "a", 0)) == LocalHistoryStep::Restart);
    TEST_ASSERT(classify_local_history_step(last, make_batch(sim, "b", 6)) == LocalHistoryStep::Restart);
    TEST_ASSERT(classify_local_history_step(last, make_batch(SignalSource::RecordingReplay, "a", 6)) ==
                LocalHistoryStep::Restart);
}

constexpr int EVENT_PUMP_SLICE_MS = 10;

static int wait_for_blocks(presentation::OscilloscopeController& controller, int minimum, int timeout_ms) {
    QElapsedTimer clock;
    clock.start();
    while (controller.history_blocks_count() < minimum &&
           clock.elapsed() < timeout_ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, EVENT_PUMP_SLICE_MS);
    }
    return controller.history_blocks_count();
}

void test_synthetic_history_accumulates() {
    constexpr int HISTORICAL_BLOCKS_TO_COLLECT = 4;
    constexpr int HISTORY_FILL_TIMEOUT_MS = 5000;
    constexpr int STOPPED_HISTORY_OBSERVATION_MS = 200;
    presentation::OscilloscopeController controller;
    controller.start();
    const int blocks = wait_for_blocks(controller, HISTORICAL_BLOCKS_TO_COLLECT, HISTORY_FILL_TIMEOUT_MS);
    if (blocks < 4) {
        std::cout << "(blocks=" << blocks << ") ";
    }
    TEST_ASSERT(blocks >= 4);
    TEST_ASSERT(controller.history_used_bytes() > 0);
    TEST_ASSERT(controller.history_duration_sec() > 0.0);
    controller.stop();
    // Repeated ticks on the same latest batch must not grow or restart the history.
    const int after_stop = controller.history_blocks_count();
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < STOPPED_HISTORY_OBSERVATION_MS) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, EVENT_PUMP_SLICE_MS);
    }
    TEST_ASSERT(controller.history_blocks_count() == after_stop);
}

} // namespace

TEST(LocalHistoryTest, Classification) {
    test_classification();
}

TEST(LocalHistoryTest, SyntheticHistoryAccumulates) {
    test_synthetic_history_accumulates();
}
