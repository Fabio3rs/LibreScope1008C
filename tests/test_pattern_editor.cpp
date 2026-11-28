// PatternEditor: validated edits, presets, upload data and concurrent readers.
#include "hantek/generator/pattern_editor.hpp"

#include <atomic>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using hantek::generator::DigitalPatternModel;
using hantek::generator::PatternEditor;

static int total_tests = 0;
static int passed_tests = 0;

#define TEST_ASSERT(cond) do { \
    if (!(cond)) throw std::runtime_error("Assertion failed: " #cond " at line " + std::to_string(__LINE__)); \
} while (0)

template <class F> void run_test(const char* name, F f) {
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

void test_edits_and_validation() {
    PatternEditor editor;
    TEST_ASSERT(editor.set_point_count(8));
    TEST_ASSERT(!editor.set_point_count(0) && !editor.set_point_count(1441));
    TEST_ASSERT(editor.read([](const auto& p) { return p.point_count(); }) == 8);
    TEST_ASSERT(editor.set_bit(2, 3, true) && editor.snapshot().get_point_mask(2) == (1u << 3));
    TEST_ASSERT(!editor.set_bit(-1, 0, true) && !editor.set_bit(0, -1, true));
    TEST_ASSERT(editor.toggle_bit(2, 3) && editor.snapshot().get_point_mask(2) == 0);
    TEST_ASSERT(editor.set_range(1, 4, 0, true));
    TEST_ASSERT(!editor.set_range(4, 1, 0, true) && !editor.set_range(0, 8, 0, true));
    for (int point = 1; point <= 4; ++point) TEST_ASSERT(editor.snapshot().get_point_mask(point) & 1u);
    editor.invert_track(0);
    TEST_ASSERT(!(editor.snapshot().get_point_mask(1) & 1u) && (editor.snapshot().get_point_mask(0) & 1u));
    editor.clear();
    for (int point = 0; point < 8; ++point) TEST_ASSERT(editor.snapshot().get_point_mask(point) == 0);
}

void test_presets_and_upload() {
    PatternEditor editor;
    TEST_ASSERT(!editor.apply_preset("unknown"));
    TEST_ASSERT(editor.apply_preset("CKP_60_2"));
    const auto ckp = editor.snapshot();
    TEST_ASSERT(ckp.point_count() > 0 && ckp.is_valid());
    TEST_ASSERT(editor.apply_preset("OndaQuadrada") && editor.snapshot().point_count() == 40);
    TEST_ASSERT(editor.set_step_us(25.4));
    const auto upload = editor.upload();
    TEST_ASSERT(upload.period_us == 25 && upload.positions.size() == 40);
    editor.assign_points({0xFF, 0x00, 0x81});
    const auto read_back = editor.snapshot();
    TEST_ASSERT(read_back.point_count() == 3 && read_back.get_point_mask(0) == 0xFF && read_back.get_point_mask(2) == 0x81);
}

void test_concurrent_readers() {
    PatternEditor editor;
    TEST_ASSERT(editor.set_point_count(1440));
    std::atomic_bool stop{false};
    std::atomic_int bad{0};
    std::vector<std::thread> readers;
    for (int i = 0; i < 3; ++i)
        readers.emplace_back([&] {
            while (!stop) {
                // A snapshot is internally consistent: every position has the same mask.
                const auto copy = editor.snapshot();
                const auto first = copy.get_point_mask(0);
                for (std::size_t p = 1; p < copy.point_count(); p += 97)
                    if (copy.get_point_mask(p) != first) ++bad;
            }
        });
    for (int round = 0; round < 200; ++round)
        editor.update([&](DigitalPatternModel& p) {
            for (std::size_t point = 0; point < p.point_count(); ++point)
                p.set_point_mask(point, static_cast<std::uint8_t>(round));
        });
    stop = true;
    for (auto& reader : readers) reader.join();
    TEST_ASSERT(bad == 0);
}

int main() {
    std::cout << "=== TestPatternEditor ===\n";
    run_test("Validated edits, ranges, inversion and clear", test_edits_and_validation);
    run_test("Presets, upload period and read-back assignment", test_presets_and_upload);
    run_test("Snapshots stay consistent under concurrent edits", test_concurrent_readers);
    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    return passed_tests == total_tests ? 0 : 1;
}
