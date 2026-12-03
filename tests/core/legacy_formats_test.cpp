#include <gtest/gtest.h>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "hantek/generator/digital_pattern_model.hpp"
#include "hantek/storage/legacy_tsv_export.hpp"
#include "hantek/storage/rfc_format.hpp"
#include "hantek/storage/scope_csv.hpp"
#include "hantek/storage/scope_drc.hpp"
#include "hantek/storage/scope_set.hpp"
#include "hantek/storage/session_document.hpp"
#include "hantek/storage/squ_format.hpp"
#include "support/temp_directory.hpp"
#include "support/test_paths.hpp"

using namespace hantek::storage;

TEST(LegacyFormatsTest, ReadExistingSquFiles) {
    const std::filesystem::path fixtures =
        test::source_dir() / "docs/reverse-engineering/evidence/generator/patterns";
    const std::pair<const char*, std::uint32_t> squ_files[] = {
        {"scope-default-40-positions.squ", 40},
        {"scope-edited-100-positions.squ", 100},
        {"scope-edited-300-positions.squ", 300}
    };

    for (const auto& [filename, expected_points] : squ_files) {
        const auto path = fixtures / filename;
        std::ifstream file(path, std::ios::binary);
        ASSERT_TRUE(file.is_open()) << "Could not open SQU fixture: " << path;

        auto result = SquFormat::read(file);
        ASSERT_TRUE(result.has_value());
        const auto& pat = result.value();

        EXPECT_EQ(pat.num_tracks, 8);
        EXPECT_EQ(pat.num_points, expected_points);
        EXPECT_GT(pat.speed_us, 0.0);
    }
}

TEST(LegacyFormatsTest, SquRoundTrip) {
    constexpr int ROUND_TRIP_POINTS = 60;
    constexpr double ROUND_TRIP_STEP_US = 125.5;
    constexpr int ALTERNATING_TRACK_ACTIVE_POINTS = 58;
    constexpr int BLOCK_TRACK_HIGH_POINTS = 30;
    SquPattern original{};
    original.speed_us = ROUND_TRIP_STEP_US;
    original.num_tracks = 8;
    original.num_points = ROUND_TRIP_POINTS;
    original.initial_levels = {0, 1, 0x1234, 0x8000, 0xffff, 0, 0, 0};

    for (size_t i = 0; i < original.num_points; ++i) {
        original.set_bit(i, 0, i < ALTERNATING_TRACK_ACTIVE_POINTS && (i % 2 == 0));
        original.set_bit(i, 1, i < BLOCK_TRACK_HIGH_POINTS);
    }

    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    auto write_res = SquFormat::write(ss, original);
    ASSERT_TRUE(write_res.has_value());

    std::string data = ss.str();
    EXPECT_EQ(data.size(), SquPattern::kTotalFileSize);
    EXPECT_EQ(static_cast<uint8_t>(data[34]), 0x34);
    EXPECT_EQ(static_cast<uint8_t>(data[35]), 0x12);
    ss << "suffix";

    ss.seekg(0);
    auto read_res = SquFormat::read(ss);
    ASSERT_TRUE(read_res.has_value());
    EXPECT_EQ(ss.peek(), 's');

    const auto& parsed = read_res.value();
    EXPECT_NEAR(parsed.speed_us, 125.5, 1e-9);
    EXPECT_EQ(parsed.num_tracks, 8);
    EXPECT_EQ(parsed.num_points, 60U);
    EXPECT_EQ(parsed.initial_levels, original.initial_levels);
    const auto model = hantek::generator::DigitalPatternModel::from_squ_pattern(parsed);
    EXPECT_EQ(model.to_squ_pattern().initial_levels, original.initial_levels);
    auto zero_levels = parsed;
    zero_levels.initial_levels.fill(0);
    EXPECT_EQ(model.to_protocol_bytes(),
              hantek::generator::DigitalPatternModel::from_squ_pattern(zero_levels).to_protocol_bytes());

    for (size_t i = 0; i < original.num_points; ++i) {
        EXPECT_EQ(parsed.get_bit(i, 0), original.get_bit(i, 0));
        EXPECT_EQ(parsed.get_bit(i, 1), original.get_bit(i, 1));
        EXPECT_FALSE(parsed.get_bit(i, 2));
    }
}

TEST(LegacyFormatsTest, SquErrorHandling) {
    {
        std::stringstream ss("curto");
        auto res = SquFormat::read(ss);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), SquError::InvalidSize);
    }

    {
        std::vector<char> corrupt(SquPattern::kTotalFileSize, 0);
        std::stringstream ss(std::string(corrupt.begin(), corrupt.end()));
        auto res = SquFormat::read(ss);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), SquError::InvalidMagic);
    }

    {
        SquPattern invalid{};
        invalid.num_points = 2000;
        std::stringstream ss;
        auto res = SquFormat::write(ss, invalid);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), SquError::TooManyPoints);
    }
}

TEST(LegacyFormatsTest, RfcRoundTrip) {
    constexpr int RFC_FIXTURE_POINTS = 512;
    constexpr int RFC_FIXTURE_ZERO_COUNTS = 2048;
    constexpr int TONE_AMPLITUDE_COUNTS = 500;
    constexpr double TONE_PERIOD_SAMPLES = 64.0;
    RfcWaveform original{};
    original.num_points = RFC_FIXTURE_POINTS;
    original.volt_div = 3;
    original.zero_pos = RFC_FIXTURE_ZERO_COUNTS;
    original.samples.resize(original.num_points);

    for (size_t i = 0; i < original.num_points; ++i) {
        double rad = (2.0 * 3.141592653589793 * static_cast<double>(i)) / TONE_PERIOD_SAMPLES;
        original.samples[i] =
            static_cast<int16_t>(static_cast<int>(original.zero_pos) + TONE_AMPLITUDE_COUNTS * std::sin(rad));
    }

    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    auto write_res = RfcFormat::write(ss, original);
    ASSERT_TRUE(write_res.has_value());

    EXPECT_EQ(ss.str().size(), original.expected_file_size());
    EXPECT_EQ(ss.str().size(), 8U + (512U * 2U));
    EXPECT_EQ(ss.str().substr(0, 8), std::string("\x00\x02\x00\x00\x03\x00\x00\x08", 8));
    std::istringstream extra(ss.str() + "x");
    const auto oversized = RfcFormat::read(extra);
    ASSERT_FALSE(oversized.has_value());
    EXPECT_EQ(oversized.error(), RfcError::InvalidSize);

    ss.seekg(0);
    auto read_res = RfcFormat::read(ss);
    ASSERT_TRUE(read_res.has_value());

    const auto& parsed = read_res.value();
    EXPECT_EQ(parsed.num_points, original.num_points);
    EXPECT_EQ(parsed.volt_div, original.volt_div);
    EXPECT_EQ(parsed.zero_pos, original.zero_pos);
    ASSERT_EQ(parsed.samples.size(), original.samples.size());

    for (size_t i = 0; i < original.num_points; ++i) {
        EXPECT_EQ(parsed.samples[i], original.samples[i]);
    }
}

TEST(LegacyFormatsTest, RfcErrorHandling) {
    {
        std::stringstream ss("1234");
        auto res = RfcFormat::read(ss);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), RfcError::InvalidSize);
    }

    {
        std::vector<uint8_t> truncated(8 + 10, 0);
        uint32_t pts = 100;
        std::memcpy(truncated.data(), &pts, sizeof(uint32_t));
        std::stringstream ss(std::string(reinterpret_cast<const char*>(truncated.data()), truncated.size()));
        auto res = RfcFormat::read(ss);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), RfcError::InvalidSize);
    }

    {
        RfcWaveform invalid{};
        invalid.num_points = 0;
        std::stringstream ss;
        auto res = RfcFormat::write(ss, invalid);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), RfcError::TooFewPoints);
    }
}

TEST(LegacyFormatsTest, LegacyTsvExport) {
    ChannelExportData ch1{};
    ch1.channel_id = 1;
    ch1.clock_interval_s = 1e-6;
    ch1.probe_attenuation = 10;
    ch1.volt_div = 2.0;
    ch1.unit = "V";
    ch1.samples = {0.12345, 1.23456, -0.98765};

    {
        std::stringstream ss;
        LegacyTsvExporter::export_single_channel(ss, ch1, ExportFormat::Txt);
        std::string out = ss.str();

        EXPECT_NE(out.find("#CHANNEL:CH1\n"), std::string::npos);
        EXPECT_NE(out.find("#CLOCK=0.000001000\n"), std::string::npos);
        EXPECT_NE(out.find("#SIZE=3\n"), std::string::npos);
        EXPECT_NE(out.find("#PROBE=10\n"), std::string::npos);
        EXPECT_NE(out.find("#VOLTDIV=2.0000\n"), std::string::npos);
        EXPECT_NE(out.find("#UNITS:V\n\n"), std::string::npos);
        EXPECT_NE(out.find("0.1235\n"), std::string::npos);
        EXPECT_NE(out.find("1.2346\n"), std::string::npos);
        EXPECT_NE(out.find("-0.9877\n"), std::string::npos);
    }

    {
        ChannelExportData ch2 = ch1;
        ch2.channel_id = 2;
        ch2.samples = {3.33333, 4.44444};

        std::vector<ChannelExportData> channels = {ch1, ch2};
        std::stringstream ss;
        LegacyTsvExporter::export_multi_channel(ss, channels, ExportFormat::Csv);
        std::string out = ss.str();

        EXPECT_NE(out.find("CH1,CH2\n"), std::string::npos);
        EXPECT_NE(out.find("0.1235,3.3333\n"), std::string::npos);
        EXPECT_NE(out.find("1.2346,4.4444\n"), std::string::npos);
        EXPECT_NE(out.find("-0.9877,0.0000\n"), std::string::npos);
    }
}

TEST(LegacyFormatsTest, ScopeCsvImport) {
    constexpr std::array<std::int16_t, 8> raw{20, 32, 45, 60, 72, 85, 100, 112};
    constexpr std::array<std::uint32_t, 8> physical{
        0x3d2349b6, 0x3d816f81, 0x3db535b4, 0x3df0f303,
        0x3e105ed4, 0x3e2a41ee, 0x3e482096, 0x3e6005e8,
    };
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const auto value = scope_export_raw_to_physical(raw[i], 0, 6);
        ASSERT_TRUE(value.has_value());
        EXPECT_EQ(std::bit_cast<std::uint32_t>(*value), physical[i]);
    }
    EXPECT_FALSE(scope_export_raw_to_physical(20, 99, 6));
    EXPECT_FALSE(scope_export_raw_to_physical(20, 0, 9));

    test::TempDirectory temp;
    const auto path = temp.path() / "scope.csv";
    const auto write = [&](std::string_view contents) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << contents;
        ASSERT_TRUE(output.good());
    };
    write("#CLOCK=0.000500000\r\n#SIZE=2\r\n#PROBE=0\r\n#VOLTDIV=6\r\n0.039865,0,0\r\n-0.063201,0,0");
    const auto capture = read_scope_csv(path);
    ASSERT_TRUE(capture.has_value());
    EXPECT_EQ(capture->samples, (std::vector<float>{0.039865F, -0.063201F}));
    EXPECT_NEAR(capture->clock_setting_seconds, 0.0005, 1e-12);
    EXPECT_EQ(capture->probe_index, 0);
    EXPECT_EQ(capture->volt_div_index, 6);

    write("#CLOCK=0.000500000\n#SIZE=2\n#PROBE=0\n#VOLTDIV=6\n0.039865,0,0\n");
    const auto truncated = read_scope_csv(path);
    ASSERT_FALSE(truncated.has_value());
    EXPECT_EQ(truncated.error(), ScopeCsvError::SampleCountMismatch);
    write("#CLOCK=0.000500000\n#SIZE=1\n#PROBE=0\n#VOLTDIV=6\nnan,0,0\n");
    const auto invalid = read_scope_csv(path);
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error(), ScopeCsvError::InvalidSample);
}

TEST(LegacyFormatsTest, ScopeSetChannels) {
    using hantek::core::PhysicalUnit;
    constexpr char signature[] = "H\0T\0K\0-\0D\0S\0O\0";
    std::string fixture(signature, sizeof(signature) - 1);
    fixture.resize(0x24 + 2 * 30 + 6 * 4, '\0');
    fixture[0x22] = 1;
    fixture[0x24] = 1;
    fixture[0x28] = 8;
    fixture[0x2a] = 2;
    fixture[0x2c] = 11;
    fixture[0x2e] = 1;
    fixture[0x32] = 1;
    fixture[0x42] = 1;
    fixture[0x46] = 6;
    fixture[0x4a] = 1;
    std::istringstream input(fixture + "tail");
    const auto result = read_scope_set_channels(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->channel_reference, 1);
    ASSERT_TRUE(result->channels[0].has_value());
    ASSERT_TRUE(result->channels[1].has_value());
    EXPECT_FALSE(result->channels[2].has_value());
    const auto& first = *result->channels[0];
    const auto& second = *result->channels[1];
    EXPECT_EQ(first.input_volts_per_division(), 5.0);
    EXPECT_EQ(first.coupling(), ScopeSetCoupling::Ground);
    EXPECT_EQ(first.bandwidth_limit_flag, 1);
    EXPECT_EQ(first.invert_flag, 1);
    EXPECT_EQ(second.bandwidth_limit_flag, 0);
    EXPECT_EQ(second.invert_flag, 0);
    EXPECT_EQ(second.coupling(), ScopeSetCoupling::Dc);
    ASSERT_TRUE(first.probe().has_value());
    EXPECT_EQ(first.probe()->unit, PhysicalUnit::Amperes);
    EXPECT_EQ(first.probe()->factor, 1000);
    EXPECT_EQ(second.input_volts_per_division(), 1.0);
    ASSERT_TRUE(second.probe().has_value());
    EXPECT_EQ(second.probe()->unit, PhysicalUnit::Volts);
    EXPECT_EQ(second.probe()->factor, 10);
    EXPECT_EQ(input.peek(), 't');

    auto session = SessionDocument::create_default();
    session.channels[0].profile.gain_correction = 1.25F;
    session.channels[0].profile.user_zero_offset = 2.0F;
    session.channels[0].offset_volts = 3.0;
    session.channels[2].volt_div = 0.25;
    session.trigger.level_volts = 4.0;
    const auto imported = apply_scope_set_vertical(*result, session);
    ASSERT_TRUE(imported.has_value());
    EXPECT_TRUE(imported->coupling_omitted);
    EXPECT_TRUE(imported->bandwidth_limit_omitted);
    const auto [restored, restore_result] =
        SessionDocument::from_json_string(session.to_json_string(false));
    ASSERT_TRUE(restored.has_value());
    EXPECT_TRUE(restore_result.success);
    const auto& ch1 = restored->channels[0];
    EXPECT_EQ(ch1.volt_div, 5000.0);
    EXPECT_EQ(ch1.profile.probe.unit, PhysicalUnit::Amperes);
    EXPECT_TRUE(ch1.inverted);
    EXPECT_TRUE(ch1.profile.inverted);
    EXPECT_FALSE(restored->channels[1].inverted);
    EXPECT_EQ(ch1.profile.probe.scale_factor, 1000.0F);
    EXPECT_EQ(ch1.probe.name, "CC1100(1100A)");
    EXPECT_EQ(ch1.profile.gain_correction, 1.25F);
    EXPECT_EQ(ch1.profile.user_zero_offset, 0.0F);
    EXPECT_EQ(ch1.offset_volts, 0.0);
    EXPECT_EQ(restored->trigger.level_volts, 0.0);
    EXPECT_EQ(restored->channels[1].volt_div, 10.0);
    EXPECT_EQ(restored->channels[2].volt_div, 0.25);
    EXPECT_TRUE(restored->channels[0].active);
    EXPECT_TRUE(restored->channels[1].active);
    EXPECT_FALSE(restored->channels[2].active);

    fixture[0x2d] = 1;
    fixture[0x2b] = 1;
    std::istringstream unknown_index(fixture);
    const auto unknown = read_scope_set_channels(unknown_index);
    ASSERT_TRUE(unknown.has_value());
    EXPECT_EQ(unknown->channels[0]->probe_index, 267);
    EXPECT_FALSE(unknown->channels[0]->probe().has_value());
    EXPECT_EQ(unknown->channels[0]->coupling_index, 258);
    EXPECT_FALSE(unknown->channels[0]->coupling().has_value());
    auto partial_failure = *result;
    partial_failure.channels[0]->scale_index = 0;
    partial_failure.channels[1]->probe_index = 267;
    const auto before = session.to_json_string(false);
    EXPECT_FALSE(apply_scope_set_vertical(partial_failure, session));
    EXPECT_EQ(session.to_json_string(false), before);

    std::istringstream truncated(fixture.substr(0, 0x42 - 1));
    const auto missing = read_scope_set_channels(truncated);
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error(), ScopeSetError::TruncatedChannelTable);
    fixture[0] = '?';
    std::istringstream bad_header(fixture);
    const auto invalid = read_scope_set_channels(bad_header);
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error(), ScopeSetError::InvalidHeader);
}

TEST(LegacyFormatsTest, ScopeDrcAcquisitionVariants) {
    // Handwritten fixture layout from the captured DRC variant and trigger records.
    constexpr int CHANNEL_METADATA_OFFSET_BYTES = 0x14;
    constexpr int ACTIVE_CHANNEL_BYTES = 30;
    constexpr int INACTIVE_CHANNEL_BYTES = 4;
    constexpr int CHANNEL_SLOTS = 8;
    constexpr int TRIGGER_PREFIX_REMAINING_BYTES = 5;
    constexpr int CHANNEL_TRIGGER_COMMON_BYTES = 14;
    constexpr int GLOBAL_TRIGGER_COMMON_BYTES = 22;
    constexpr int FFT_MARKER_BYTES = 4;
    constexpr int FFT_METADATA_BYTES = 28;
    constexpr int TRAILING_METADATA_BYTES = 2934;
    constexpr auto trigger_option_bytes = [](unsigned mode) { return mode == 0 ? 2 : 6; };

    test::TempDirectory temp;
    const auto path = temp.path() / "trigger-fft.drc";
    for (unsigned mode : {0U, 1U, 2U, 3U}) {
        for (bool fft : {false, true}) {
            std::string data(CHANNEL_METADATA_OFFSET_BYTES + ACTIVE_CHANNEL_BYTES +
                             (CHANNEL_SLOTS - 1) * INACTIVE_CHANNEL_BYTES, '\0');
            data[CHANNEL_METADATA_OFFSET_BYTES] = 1;
            data.push_back(static_cast<char>(mode));
            data.append(TRIGGER_PREFIX_REMAINING_BYTES, '\0');
            if (mode == 3) {
                data.append(2, '\0');
                for (unsigned channel = 0; channel < CHANNEL_SLOTS; ++channel) {
                    const auto channel_mode = channel % 3;
                    data.push_back(static_cast<char>(channel_mode));
                    data.append(1 + trigger_option_bytes(channel_mode) + CHANNEL_TRIGGER_COMMON_BYTES, '\0');
                }
            } else {
                data.append(trigger_option_bytes(mode) + GLOBAL_TRIGGER_COMMON_BYTES, '\0');
            }
            data.push_back(fft ? 1 : 0);
            data.append(FFT_MARKER_BYTES - 1 + (fft ? FFT_METADATA_BYTES : 0) + TRAILING_METADATA_BYTES, '\0');
            const char frame[]{2, 0, 0, 0, 4, 0, 21, 0, 42, 0, '\xff', '\xff'};
            data.append(frame, sizeof(frame));

            std::istringstream input(data);
            const auto check_frame = [](const ScopeDrcWaveform& waveform) {
                EXPECT_EQ(waveform.channel, 1);
                EXPECT_EQ(waveform.frame, 0U);
                EXPECT_EQ(waveform.samples.size(), 2U);
                if (waveform.samples.size() == 2U) {
                    EXPECT_EQ(waveform.samples[0], 42);
                    EXPECT_EQ(waveform.samples[1], -1);
                }
                return true;
            };
            const auto count = read_scope_drc(input, check_frame);
            ASSERT_TRUE(count.has_value());
            EXPECT_EQ(*count, 1U);

            {
                std::ofstream output(path, std::ios::binary);
                ASSERT_TRUE(bool(output.write(data.data(), data.size())));
            }
            {
                auto index = IndexedScopeDrc::open(path);
                ASSERT_TRUE(index.has_value());
                EXPECT_EQ(index->frame_count(), 1U);
                EXPECT_TRUE(index->read_frame(0, check_frame));
            }
            std::filesystem::resize_file(path, data.size() - sizeof(frame) - 1);
            const auto truncated = IndexedScopeDrc::open(path);
            ASSERT_FALSE(truncated.has_value());
            EXPECT_EQ(truncated.error(), ScopeDrcError::Truncated);
        }
    }
}

TEST(LegacyFormatsTest, ScopeDrcStream) {
    test::TempDirectory temp;
    constexpr int FIRST_CHANNEL_OFFSET_BYTES = 0x14;
    constexpr int LAST_CHANNEL_OFFSET_BYTES = 0x14 + 30 + 6 * 4;
    constexpr int FIRST_PROBE_OFFSET_BYTES = 0x14 + 8;
    constexpr int WAVEFORM_OFFSET_BYTES = LAST_CHANNEL_OFFSET_BYTES + 30 + 2968;
    std::string data(WAVEFORM_OFFSET_BYTES, '\0');
    data[FIRST_CHANNEL_OFFSET_BYTES] = 1;
    data[LAST_CHANNEL_OFFSET_BYTES] = 1;
    data[FIRST_PROBE_OFFSET_BYTES] = 1;
    const char first_header[]{0x01, 0x20, 0, 0, 6, 0, 17, 0};
    data.append(first_header, sizeof(first_header));
    data.append(8192 * 2, '\0');
    data.append("\xff\xff", 2);
    const char last_record[]{1, 0, 0, 0, 4, 0, 21, 0, 42, 0};
    data.append(last_record, sizeof(last_record));

    std::istringstream input(data);
    unsigned callbacks = 0;
    const auto frames =
        read_scope_drc(input, [&](const ScopeDrcWaveform &waveform) {
            EXPECT_EQ(waveform.frame, 0U);
            if (callbacks < 2) {
                EXPECT_EQ(waveform.channel, 1);
                EXPECT_EQ(waveform.probe_index, 1);
                EXPECT_EQ(waveform.vertical_scale_index, 6);
                EXPECT_EQ(waveform.timebase_index, 17);
                EXPECT_EQ(waveform.sample_count, 8193U);
                EXPECT_EQ(waveform.sample_offset, callbacks * 8192);
                EXPECT_EQ(waveform.samples.back(), (callbacks == 0 ? 0 : -1));
            } else {
                EXPECT_EQ(waveform.channel, 8);
                EXPECT_EQ(waveform.samples.size(), 1U);
                EXPECT_EQ(waveform.samples[0], 42);
                EXPECT_EQ(waveform.timebase_index, 21);
            }
            ++callbacks;
            return true;
        });
    ASSERT_TRUE(frames.has_value());
    EXPECT_EQ(*frames, 1U);
    EXPECT_EQ(callbacks, 3U);
    std::istringstream truncated(data.substr(0, data.size() - 1));
    const auto broken = read_scope_drc(truncated, [](const ScopeDrcWaveform&) { return true; });
    ASSERT_FALSE(broken.has_value());
    EXPECT_EQ(broken.error(), ScopeDrcError::Truncated);
    std::istringstream cancel(data);
    const auto stopped = read_scope_drc(cancel, [](const ScopeDrcWaveform&) { return false; });
    ASSERT_FALSE(stopped.has_value());
    EXPECT_EQ(stopped.error(), ScopeDrcError::Cancelled);

    const auto path = temp.path() / "sparse.drc";
    data.append(last_record, sizeof(last_record));
    data.append(last_record, sizeof(last_record));
    {
        std::ofstream output(path, std::ios::binary);
        output.write(data.data(), data.size());
        ASSERT_TRUE(output.good());
    }
    auto index = IndexedScopeDrc::open(path);
    ASSERT_TRUE(index.has_value());
    EXPECT_EQ(index->frame_count(), 2U);
    const auto check_second = [](const ScopeDrcWaveform &waveform) {
        EXPECT_EQ(waveform.frame, 1U);
        EXPECT_EQ(waveform.samples.size(), 1U);
        EXPECT_EQ(waveform.samples[0], 42);
        return true;
    };
    EXPECT_TRUE(index->read_frame(1, check_second));
    const auto display = index->read_display_frame(0, 8194);
    ASSERT_TRUE(display.has_value());
    EXPECT_EQ(display->source, hantek::core::SignalSource::RecordingReplay);
    EXPECT_FALSE(display->is_sample_rate_valid());
    EXPECT_EQ(display->sequence_id, 1U);
    EXPECT_EQ(display->channels[0].size(), 8193U);
    EXPECT_EQ(display->channels[7].size(), 1U);
    EXPECT_EQ(display->channels[0].back(), *scope_export_raw_to_physical(-1, 1, 6));
    EXPECT_EQ(display->channels[7][0], *scope_export_raw_to_physical(42, 0, 4));
    const auto limited = index->read_display_frame(0, 8193);
    ASSERT_FALSE(limited.has_value());
    EXPECT_EQ(limited.error(), ScopeDrcError::SampleLimitExceeded);
    const auto cancelled = index->read_frame(0, [](const ScopeDrcWaveform&) { return false; });
    ASSERT_FALSE(cancelled.has_value());
    EXPECT_EQ(cancelled.error(), ScopeDrcError::Cancelled);
    EXPECT_TRUE(index->read_frame(1, check_second));
    const auto outside = index->read_frame(2, check_second);
    ASSERT_FALSE(outside.has_value());
    EXPECT_EQ(outside.error(), ScopeDrcError::FrameOutOfRange);
    const auto broken_path = path.parent_path() / "truncated.drc";
    {
        std::ofstream output(broken_path, std::ios::binary);
        output.write(data.data(), data.size() - 1);
        ASSERT_TRUE(output.good());
    }
    const auto incomplete = IndexedScopeDrc::open(broken_path);
    ASSERT_FALSE(incomplete.has_value());
    EXPECT_EQ(incomplete.error(), ScopeDrcError::Truncated);

    const auto segment0 = path.parent_path() / "series.0.drc";
    const auto segment2 = path.parent_path() / "series.2.drc";
    const auto segment10 = path.parent_path() / "series.10.drc";
    std::filesystem::copy_file(path, segment0);
    std::filesystem::copy_file(path, segment2);
#ifndef _WIN32
    std::filesystem::create_symlink("missing-target.drc", path.parent_path() / "series.1.drc");
#endif
    {
        std::ofstream output(segment10, std::ios::binary);
        data[data.size() - 2] = 43;
        output.write(data.data(), data.size());
        ASSERT_TRUE(output.good());
    }
    auto series = IndexedScopeDrcSession::open(segment2);
    ASSERT_TRUE(series.has_value());
    EXPECT_EQ(series->frame_count(), 6U);
    const auto dfr_alias = IndexedScopeDrcSession::open(path.parent_path() / "series.DFR");
    ASSERT_TRUE(dfr_alias.has_value());
    EXPECT_EQ(dfr_alias->frame_count(), series->frame_count());
#ifdef _WIN32
    std::error_code case_error;
    const auto case_variant = path.parent_path() / "SERIES.2.DRC";
    if (std::filesystem::equivalent(segment2, case_variant, case_error)) {
        const auto mixed_case_segment = IndexedScopeDrcSession::open(case_variant);
        const auto mixed_case_alias = IndexedScopeDrcSession::open(path.parent_path() / "SERIES.DFR");
        ASSERT_TRUE(mixed_case_segment.has_value());
        ASSERT_TRUE(mixed_case_alias.has_value());
        EXPECT_EQ(mixed_case_segment->frame_count(), series->frame_count());
        EXPECT_EQ(mixed_case_alias->frame_count(), series->frame_count());
    }
#endif
    const auto nonexistent_alias = IndexedScopeDrcSession::open(path.parent_path() / "unrelated.dfr");
    ASSERT_FALSE(nonexistent_alias.has_value());
    EXPECT_EQ(nonexistent_alias.error(), ScopeDrcError::OpenFailed);
    const auto absent_segment = IndexedScopeDrcSession::open(path.parent_path() / "series.9.drc");
    ASSERT_FALSE(absent_segment.has_value());
    EXPECT_EQ(absent_segment.error(), ScopeDrcError::OpenFailed);
    std::filesystem::copy_file(path, path.parent_path() / "series.02.drc");
    const auto canonical_series = IndexedScopeDrcSession::open(path.parent_path() / "series.dfr");
    ASSERT_TRUE(canonical_series.has_value());
    EXPECT_EQ(canonical_series->frame_count(), series->frame_count());
    const auto first_in_series = series->read_display_frame(0, 8194);
    const auto after_missing = series->read_display_frame(2, 8194);
    const auto inside_segment = series->read_display_frame(3, 8194);
    const auto last = series->read_display_frame(5, 8194);
    ASSERT_TRUE(first_in_series.has_value());
    EXPECT_FALSE(first_in_series->has_gap_before());
    ASSERT_TRUE(after_missing.has_value());
    EXPECT_EQ(after_missing->sequence_id, 3U);
    EXPECT_TRUE(after_missing->has_gap_before());
    ASSERT_TRUE(inside_segment.has_value());
    EXPECT_EQ(inside_segment->sequence_id, 4U);
    EXPECT_FALSE(inside_segment->has_gap_before());
    ASSERT_TRUE(last.has_value());
    EXPECT_EQ(last->channels[7][0], *scope_export_raw_to_physical(43, 0, 4));
#ifndef _WIN32
    std::filesystem::create_symlink("missing-target.drc", path.parent_path() / "series.11.drc");
    const auto missing_tail = IndexedScopeDrcSession::open(path.parent_path() / "series.dfr");
    ASSERT_TRUE(missing_tail.has_value());
    EXPECT_EQ(missing_tail->frame_count(), 6u);
    EXPECT_EQ(missing_tail->damaged_segment_count(), 2u);
    EXPECT_TRUE(missing_tail->has_terminal_gap());
    std::filesystem::copy_file(path, path.parent_path() / "series.2.DRC");
    const auto duplicate_segment = IndexedScopeDrcSession::open(path.parent_path() / "series.dfr");
    ASSERT_FALSE(duplicate_segment.has_value());
    EXPECT_EQ(duplicate_segment.error(), ScopeDrcError::InvalidRecord);
#endif

    for (const auto *name : {"recover.0.drc", "recover.3.drc"}) {
        std::filesystem::copy_file(path, path.parent_path() / name);
    }
    for (const auto *name : {"recover.1.drc", "recover.4.drc"}) {
        std::filesystem::copy_file(broken_path, path.parent_path() / name);
    }
    const auto unreadable = path.parent_path() / "recover.2.drc";
    { std::ofstream output(unreadable, std::ios::binary); output << "short"; }
    auto recovered = IndexedScopeDrcSession::open(unreadable);
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->frame_count(), 6U);
    EXPECT_EQ(recovered->damaged_segment_count(), 3U);
    EXPECT_TRUE(recovered->has_terminal_gap());
    const auto before_damage = recovered->read_display_frame(2, 8194);
    const auto resumed = recovered->read_display_frame(3, 8194);
    const auto last_complete = recovered->read_display_frame(5, 8194);
    ASSERT_TRUE(before_damage.has_value());
    EXPECT_FALSE(before_damage->has_gap_before());
    ASSERT_TRUE(resumed.has_value());
    EXPECT_TRUE(resumed->has_gap_before());
    EXPECT_EQ(resumed->gap_duration_ns, 0U);
    ASSERT_TRUE(last_complete.has_value());
    EXPECT_FALSE(last_complete->has_gap_before());
    std::array<unsigned, 6> visited{};
    EXPECT_TRUE(recovered->visit_frames([&](const ScopeDrcWaveform& waveform, bool gap, bool terminal) {
        EXPECT_LT(waveform.frame, visited.size());
        EXPECT_EQ(gap, (waveform.frame == 3));
        EXPECT_EQ(terminal, (waveform.frame == 5));
        ++visited[waveform.frame];
        return true;
    }));
    EXPECT_EQ(visited, (std::array<unsigned, 6>{3, 2, 3, 3, 2, 3}));

    const auto csv = path.parent_path() / "recover.csv";
    const auto exported = export_scope_drc_csv(unreadable, csv, true);
    ASSERT_TRUE(exported.has_value());
    EXPECT_EQ(exported->frames, 6U);
    EXPECT_EQ(exported->damaged_segments, 3U);
    EXPECT_EQ(exported->gaps, 2U);
    const auto size = std::filesystem::file_size(csv);
    const auto duplicate = export_scope_drc_csv(unreadable, csv, true);
    ASSERT_FALSE(duplicate.has_value());
    EXPECT_EQ(duplicate.error(), ScopeDrcError::OutputFailed);
    EXPECT_EQ(std::filesystem::file_size(csv), size);

    const auto new_csv = path.parent_path() / "not-published.csv";
    std::atomic<bool> cancel_export{true};
    const auto cancelled_export = export_scope_drc_csv(unreadable, new_csv, true, &cancel_export);
    ASSERT_FALSE(cancelled_export.has_value());
    EXPECT_EQ(cancelled_export.error(), ScopeDrcError::Cancelled);
    cancel_export = false;
    std::vector<std::size_t> progress;
    const auto mid_export =
        export_scope_drc_csv(unreadable, new_csv, true, &cancel_export,
                             [&](std::size_t written, std::size_t total) {
                                 EXPECT_EQ(total, 6U);
                                 progress.push_back(written);
                                 if (written == 1) {
                                     cancel_export = true;
                                 }
                             });
    ASSERT_FALSE(mid_export.has_value());
    EXPECT_EQ(mid_export.error(), ScopeDrcError::Cancelled);
    EXPECT_EQ(progress, (std::vector<std::size_t>{0, 1}));
    const auto truncated_export = export_scope_drc_csv(broken_path, new_csv, false);
    ASSERT_FALSE(truncated_export.has_value());
    EXPECT_EQ(truncated_export.error(), ScopeDrcError::Truncated);
    EXPECT_FALSE(std::filesystem::exists(new_csv));
    for (const auto &entry :
         std::filesystem::directory_iterator(path.parent_path())) {
        EXPECT_FALSE(entry.path().filename().string().starts_with(
            ".librescope-output-"));
    }
}
