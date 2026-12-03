// PatternEditor: validated edits, presets, upload data and concurrent readers.
#include <gtest/gtest.h>
#include <atomic>
#include <thread>
#include <vector>

#include "hantek/generator/pattern_editor.hpp"

using hantek::generator::DigitalPatternModel;
using hantek::generator::PatternEditor;

TEST(PatternEditorTest, EditsAndValidation) {
    constexpr int PATTERN_POINTS = 8;
    PatternEditor editor;
    EXPECT_TRUE(editor.set_point_count(PATTERN_POINTS));
    EXPECT_FALSE(editor.set_point_count(0));
    EXPECT_FALSE(editor.set_point_count(1441));
    EXPECT_EQ(editor.read([](const auto &p) { return p.point_count(); }), 8U);
    EXPECT_TRUE(editor.set_bit(2, 3, true));
    EXPECT_EQ(editor.snapshot().get_point_mask(2), (1U << 3));
    EXPECT_FALSE(editor.set_bit(-1, 0, true));
    EXPECT_FALSE(editor.set_bit(0, -1, true));
    EXPECT_TRUE(editor.toggle_bit(2, 3));
    EXPECT_EQ(editor.snapshot().get_point_mask(2), 0U);
    EXPECT_TRUE(editor.set_range(1, 4, 0, true));
    EXPECT_FALSE(editor.set_range(4, 1, 0, true));
    EXPECT_FALSE(editor.set_range(0, PATTERN_POINTS, 0, true));
    for (int point = 1; point <= 4; ++point) {
        EXPECT_NE(editor.snapshot().get_point_mask(point) & 1U, 0U);
    }
    editor.invert_track(0);
    EXPECT_EQ(editor.snapshot().get_point_mask(1) & 1U, 0U);
    EXPECT_NE(editor.snapshot().get_point_mask(0) & 1U, 0U);
    editor.clear();
    for (int point = 0; point < PATTERN_POINTS; ++point) {
        EXPECT_EQ(editor.snapshot().get_point_mask(point), 0U);
    }
}

TEST(PatternEditorTest, PresetsAndUpload) {
    PatternEditor editor;
    EXPECT_FALSE(editor.apply_preset("unknown"));
    EXPECT_TRUE(editor.apply_preset("CKP_60_2"));
    const auto ckp = editor.snapshot();
    EXPECT_GT(ckp.point_count(), 0U);
    EXPECT_TRUE(ckp.is_valid());
    EXPECT_TRUE(editor.apply_preset("OndaQuadrada"));
    EXPECT_EQ(editor.snapshot().point_count(), 40U);
    EXPECT_TRUE(editor.set_step_us(25.4));
    const auto upload = editor.upload();
    EXPECT_EQ(upload.period_us, 25U);
    EXPECT_EQ(upload.positions.size(), 40U);
    editor.assign_points({0xFF, 0x00, 0x81});
    const auto read_back = editor.snapshot();
    EXPECT_EQ(read_back.point_count(), 3U);
    EXPECT_EQ(read_back.get_point_mask(0), 0xFF);
    EXPECT_EQ(read_back.get_point_mask(2), 0x81);
}

TEST(PatternEditorTest, ConcurrentReaders) {
    constexpr int SNAPSHOT_POINT_STRIDE = 97;
    constexpr int UPDATE_ROUNDS = 200;
    PatternEditor editor;
    ASSERT_TRUE(editor.set_point_count(1440));
    std::atomic_bool stop{false};
    std::atomic_int bad{0};
    std::vector<std::thread> readers;
    for (int i = 0; i < 3; ++i) {
        readers.emplace_back([&] {
            while (!stop) {
                const auto copy = editor.snapshot();
                const auto first = copy.get_point_mask(0);
                for (std::size_t p = 1; p < copy.point_count(); p += SNAPSHOT_POINT_STRIDE) {
                    if (copy.get_point_mask(p) != first) {
                        ++bad;
                    }
                }
            }
        });
    }
    for (int round = 0; round < UPDATE_ROUNDS; ++round) {
        editor.update([&](DigitalPatternModel& p) {
            for (std::size_t point = 0; point < p.point_count(); ++point) {
                p.set_point_mask(point, static_cast<std::uint8_t>(round));
            }
        });
    }
    stop = true;
    for (auto &reader : readers) {
        reader.join();
    }
    EXPECT_EQ(bad.load(), 0);
}
