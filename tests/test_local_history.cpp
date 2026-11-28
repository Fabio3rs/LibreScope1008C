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

static int wait_for_blocks(presentation::OscilloscopeController& controller, int minimum, int timeout_ms) {
    QElapsedTimer clock;
    clock.start();
    while (controller.history_blocks_count() < minimum && clock.elapsed() < timeout_ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return controller.history_blocks_count();
}

void test_synthetic_history_accumulates() {
    presentation::OscilloscopeController controller;
    controller.start();
    const int blocks = wait_for_blocks(controller, 4, 5000);
    if (blocks < 4) std::cout << "(blocks=" << blocks << ") ";
    TEST_ASSERT(blocks >= 4);
    TEST_ASSERT(controller.history_used_bytes() > 0);
    TEST_ASSERT(controller.history_duration_sec() > 0.0);
    controller.stop();
    // Repeated ticks on the same latest batch must not grow or restart the history.
    const int after_stop = controller.history_blocks_count();
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 200) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    TEST_ASSERT(controller.history_blocks_count() == after_stop);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    std::cout << "=== TestLocalHistory ===\n";
    run_test("Origin classification: repeat, append and restart", test_classification);
    run_test("Synthetic acquisition accumulates several history blocks", test_synthetic_history_accumulates);
    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    return passed_tests == total_tests ? 0 : 1;
}
