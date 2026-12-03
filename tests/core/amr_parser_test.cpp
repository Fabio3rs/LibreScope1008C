#include <gtest/gtest.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <span>
#include <vector>

#include "hantek/core/amr_parser.hpp"
#include "hantek/core/amr_writer.hpp"
#include "support/temp_directory.hpp"
#include "support/test_paths.hpp"

using namespace hantek::core;

namespace {

// Independent byte layout for the handcrafted fixtures below.
constexpr int FIXTURE_CHANNEL_COUNT_OFFSET_BYTES = 20;
constexpr int FIXTURE_POINT_COUNT_OFFSET_BYTES = 22;
constexpr int FIXTURE_HEADER_BYTES = 26;
constexpr uint8_t FLOAT_FIXTURE_SIGNATURE[] = {
    'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0
};
constexpr uint8_t RAW_FIXTURE_SIGNATURE[] = {
    'H', 0, 'T', 0, 'K', 0, '-', 0, 'N', 0, 'E', 0, 'W', 0, '-', 0, 'A', 0, 'M', 0
};

void write_fixture_header(std::span<uint8_t> bytes, std::span<const uint8_t> signature,
                          uint16_t channels, uint32_t points) {
    std::memcpy(bytes.data(), signature.data(), signature.size());
    std::memcpy(bytes.data() + FIXTURE_CHANNEL_COUNT_OFFSET_BYTES, &channels, sizeof(channels));
    std::memcpy(bytes.data() + FIXTURE_POINT_COUNT_OFFSET_BYTES, &points, sizeof(points));
}

std::filesystem::path proprietary_amr_path(const char* name) {
    return test::source_dir() / "Hantek1008C/Auto/wfm" / name;
}

} // namespace

TEST(AmrParserTest, Real1ChFile) {
    const auto path = proprietary_amr_path("AM_ACTUATORS_CCSV.amr");
    if (!std::filesystem::exists(path)) {
        GTEST_SKIP() << "Proprietary Hantek AMR file not present on this system";
    }
    auto res = AmrParser::parse_file(path.string());
    ASSERT_TRUE(res.has_value());
    const auto& doc = *res;
    EXPECT_EQ(doc.format_type, AmrFormatType::StandardFloat);
    EXPECT_EQ(doc.channel_count, 1);
    EXPECT_EQ(doc.points_per_channel, 1467U);
    ASSERT_EQ(doc.channels.size(), 1U);
    EXPECT_EQ(doc.channels[0].samples.size(), 1467U);
    EXPECT_NE(doc.channels[0].calibration.max_voltage, 0.0);
    EXPECT_GT(doc.duration_seconds(10000.0), 0.0);
}

TEST(AmrParserTest, Real2ChFile) {
    const auto path = proprietary_amr_path("AM_ACTUATORS_IP_IVC.amr");
    if (!std::filesystem::exists(path)) {
        GTEST_SKIP() << "Proprietary Hantek AMR file not present on this system";
    }
    auto res = AmrParser::parse_file(path.string());
    ASSERT_TRUE(res.has_value());
    const auto& doc = *res;
    EXPECT_EQ(doc.format_type, AmrFormatType::StandardFloat);
    EXPECT_EQ(doc.channel_count, 2);
    EXPECT_EQ(doc.points_per_channel, 50006U);
    ASSERT_EQ(doc.channels.size(), 2U);
    EXPECT_EQ(doc.channels[0].samples.size(), 50006U);
    EXPECT_EQ(doc.channels[1].samples.size(), 50006U);
}

TEST(AmrParserTest, Real4ChFile) {
    const auto path = proprietary_amr_path("AM_ACTUATORS_ID_CRD.amr");
    if (!std::filesystem::exists(path)) {
        GTEST_SKIP() << "Proprietary Hantek AMR file not present on this system";
    }
    auto res = AmrParser::parse_file(path.string());
    ASSERT_TRUE(res.has_value());
    const auto& doc = *res;
    EXPECT_EQ(doc.format_type, AmrFormatType::StandardFloat);
    EXPECT_EQ(doc.channel_count, 4);
    EXPECT_EQ(doc.points_per_channel, 62502U);
    ASSERT_EQ(doc.channels.size(), 4U);
    for (size_t ch = 0; ch < 4; ++ch) {
        EXPECT_EQ(doc.channels[ch].samples.size(), 62502U);
    }
}

TEST(AmrParserTest, FileNotFound) {
    auto res = AmrParser::parse_file("non_existent_file_xyz123.amr");
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ParseError::FileNotFound);
}

TEST(AmrParserTest, FileTooSmall) {
    constexpr int INCOMPLETE_HEADER_BYTES = 20;
    std::vector<uint8_t> short_buf(INCOMPLETE_HEADER_BYTES, 0x41);
    auto res = AmrParser::parse_bytes(short_buf);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ParseError::FileTooSmall);
}

TEST(AmrParserTest, InvalidMagic) {
    constexpr int MALFORMED_FILE_BYTES = 30;
    constexpr int MALFORMED_SIGNATURE_BYTES = 20;
    std::vector<uint8_t> bad_buf(MALFORMED_FILE_BYTES, 0x00);
    std::memcpy(bad_buf.data(), "CORRUPT_MAGIC_HEADER", MALFORMED_SIGNATURE_BYTES);
    auto res = AmrParser::parse_bytes(bad_buf);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ParseError::InvalidMagic);
}

TEST(AmrParserTest, ZeroChannels) {
    std::vector<uint8_t> buf = {
        'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0,
        0, 0, // ch = 0
        100, 0, 0, 0 // pts = 100
    };
    auto res = AmrParser::parse_bytes(buf);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ParseError::CorruptedHeader);
}

TEST(AmrParserTest, ZeroPoints) {
    std::vector<uint8_t> buf = {
        'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0,
        1, 0, // ch = 1
        0, 0, 0, 0 // pts = 0
    };
    auto res = AmrParser::parse_bytes(buf);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ParseError::CorruptedHeader);
}

TEST(AmrParserTest, TruncatedPayload) {
    constexpr int TRUNCATED_FILE_BYTES = 35; // Ends within the first calibration pair.
    std::vector<uint8_t> buf(TRUNCATED_FILE_BYTES, 0);
    constexpr uint32_t DECLARED_POINTS = 10;
    write_fixture_header(buf, FLOAT_FIXTURE_SIGNATURE, 1, DECLARED_POINTS);

    auto res = AmrParser::parse_bytes(buf);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ParseError::PayloadTruncated);
}

TEST(AmrParserTest, SyntheticStandardFloat) {
    constexpr uint32_t POINTS_PER_CHANNEL = 3;
    constexpr double calibration[][2] = {{15.0, -5.0}, {3.3, 0.0}}; // Max, min per channel.
    constexpr float samples[][POINTS_PER_CHANNEL] = {{1.0F, 2.0F, 3.0F}, {0.5F, 1.5F, 2.5F}};
    constexpr size_t SAMPLES_OFFSET_BYTES = FIXTURE_HEADER_BYTES + sizeof(calibration);
    std::vector<uint8_t> buf(SAMPLES_OFFSET_BYTES + sizeof(samples), 0);
    write_fixture_header(buf, FLOAT_FIXTURE_SIGNATURE, 2, POINTS_PER_CHANNEL);
    std::memcpy(buf.data() + FIXTURE_HEADER_BYTES, calibration, sizeof(calibration));
    std::memcpy(buf.data() + SAMPLES_OFFSET_BYTES, samples, sizeof(samples));

    auto res = AmrParser::parse_bytes(buf);
    ASSERT_TRUE(res.has_value());
    const auto& doc = *res;
    EXPECT_EQ(doc.format_type, AmrFormatType::StandardFloat);
    EXPECT_EQ(doc.channel_count, 2);
    EXPECT_EQ(doc.points_per_channel, 3U);

    EXPECT_NEAR(doc.channels[0].calibration.max_voltage, 15.0, 1e-6);
    EXPECT_NEAR(doc.channels[0].calibration.min_voltage, -5.0, 1e-6);
    EXPECT_NEAR(doc.channels[0].samples[0], 1.0F, 1e-6F);
    EXPECT_NEAR(doc.channels[0].samples[1], 2.0F, 1e-6F);
    EXPECT_NEAR(doc.channels[0].samples[2], 3.0F, 1e-6F);

    EXPECT_NEAR(doc.channels[1].calibration.max_voltage, 3.3, 1e-6);
    EXPECT_NEAR(doc.channels[1].calibration.min_voltage, 0.0, 1e-6);
    EXPECT_NEAR(doc.channels[1].samples[0], 0.5F, 1e-6F);
    EXPECT_NEAR(doc.channels[1].samples[1], 1.5F, 1e-6F);
    EXPECT_NEAR(doc.channels[1].samples[2], 2.5F, 1e-6F);
}

TEST(AmrParserTest, SyntheticRawAdc) {
    constexpr uint32_t POINTS_PER_CHANNEL = 3;
    constexpr double calibration[] = {10.0, 0.0}; // Max, min.
    constexpr uint16_t raw_samples[POINTS_PER_CHANNEL] = {0, 2047, 4095};
    constexpr size_t SAMPLES_OFFSET_BYTES = FIXTURE_HEADER_BYTES + sizeof(calibration);
    std::vector<uint8_t> buf(SAMPLES_OFFSET_BYTES + sizeof(raw_samples), 0);
    write_fixture_header(buf, RAW_FIXTURE_SIGNATURE, 1, POINTS_PER_CHANNEL);
    std::memcpy(buf.data() + FIXTURE_HEADER_BYTES, calibration, sizeof(calibration));
    std::memcpy(buf.data() + SAMPLES_OFFSET_BYTES, raw_samples, sizeof(raw_samples));

    auto res = AmrParser::parse_bytes(buf);
    ASSERT_TRUE(res.has_value());
    const auto& doc = *res;
    EXPECT_EQ(doc.format_type, AmrFormatType::RawAdc);
    EXPECT_EQ(doc.channel_count, 1);
    EXPECT_EQ(doc.points_per_channel, 3U);

    EXPECT_NEAR(doc.channels[0].samples[0], 0.0F, 1e-3F);
    EXPECT_NEAR(doc.channels[0].samples[1], 4.9987F, 1e-2F);
    EXPECT_NEAR(doc.channels[0].samples[2], 10.0F, 1e-3F);
}

TEST(AmrParserTest, SyntheticRoundTripSerializationAndFileWrite) {
    constexpr int POINTS_PER_CHANNEL = 1000;
    constexpr double CALIBRATION_LIMIT_STEP_V = 10.0;
    constexpr float PHASE_STEP_RAD = 0.05F;
    constexpr float CH1_PEAK_V = 5.0F;
    constexpr float CH2_PEAK_V = 3.0F;
    AmrDocument orig_doc{};
    orig_doc.format_type = AmrFormatType::StandardFloat;
    orig_doc.channel_count = 2;
    orig_doc.points_per_channel = POINTS_PER_CHANNEL;

    for (size_t ch = 0; ch < orig_doc.channel_count; ++ch) {
        AmrChannel channel{};
        channel.calibration.max_voltage = CALIBRATION_LIMIT_STEP_V * (ch + 1);
        channel.calibration.min_voltage = -CALIBRATION_LIMIT_STEP_V * (ch + 1);
        channel.samples.resize(orig_doc.points_per_channel);
        for (size_t i = 0; i < channel.samples.size(); ++i) {
            float phase = static_cast<float>(i) * PHASE_STEP_RAD;
            channel.samples[i] =
                (ch == 0) ? std::sin(phase) * CH1_PEAK_V : std::cos(phase) * CH2_PEAK_V;
        }
        orig_doc.channels.push_back(channel);
    }

    auto bytes = AmrWriter::serialize(orig_doc);
    ASSERT_FALSE(bytes.empty());

    auto roundtrip_res = AmrParser::parse_bytes(bytes);
    ASSERT_TRUE(roundtrip_res.has_value());
    const auto& rt_doc = *roundtrip_res;

    EXPECT_EQ(rt_doc.channel_count, orig_doc.channel_count);
    EXPECT_EQ(rt_doc.points_per_channel, orig_doc.points_per_channel);
    for (size_t ch = 0; ch < orig_doc.channel_count; ++ch) {
        EXPECT_NEAR(rt_doc.channels[ch].calibration.max_voltage, orig_doc.channels[ch].calibration.max_voltage, 1e-9);
        EXPECT_NEAR(rt_doc.channels[ch].calibration.min_voltage, orig_doc.channels[ch].calibration.min_voltage, 1e-9);
        ASSERT_EQ(rt_doc.channels[ch].samples.size(), orig_doc.channels[ch].samples.size());
        for (size_t i = 0; i < orig_doc.points_per_channel; ++i) {
            EXPECT_NEAR(rt_doc.channels[ch].samples[i],
                        orig_doc.channels[ch].samples[i], 1e-6F);
        }
    }

    test::TempDirectory temp;
    const auto temp_file = temp.path() / "synthetic_roundtrip.amr";
    auto write_res = AmrWriter::write_file(temp_file, orig_doc);
    ASSERT_TRUE(write_res.has_value());

    auto file_read_res = AmrParser::parse_file(temp_file);
    ASSERT_TRUE(file_read_res.has_value());
    EXPECT_EQ(file_read_res->points_per_channel, orig_doc.points_per_channel);
}

TEST(AmrParserTest, ProprietaryRoundTripSerialization) {
    const auto path = proprietary_amr_path("AM_ACTUATORS_CCSV.amr");
    if (!std::filesystem::exists(path)) {
        GTEST_SKIP() << "Proprietary Hantek AMR file not present on this system";
    }

    auto orig_res = AmrParser::parse_file(path.string());
    ASSERT_TRUE(orig_res.has_value());
    const auto& orig_doc = *orig_res;

    auto bytes = AmrWriter::serialize(orig_doc);
    ASSERT_FALSE(bytes.empty());

    auto roundtrip_res = AmrParser::parse_bytes(bytes);
    ASSERT_TRUE(roundtrip_res.has_value());
    const auto& rt_doc = *roundtrip_res;

    EXPECT_EQ(rt_doc.channel_count, orig_doc.channel_count);
    EXPECT_EQ(rt_doc.points_per_channel, orig_doc.points_per_channel);
    for (size_t ch = 0; ch < orig_doc.channel_count; ++ch) {
        EXPECT_NEAR(rt_doc.channels[ch].calibration.max_voltage, orig_doc.channels[ch].calibration.max_voltage, 1e-9);
        EXPECT_NEAR(rt_doc.channels[ch].calibration.min_voltage, orig_doc.channels[ch].calibration.min_voltage, 1e-9);
        for (size_t i = 0; i < orig_doc.points_per_channel; ++i) {
            EXPECT_NEAR(rt_doc.channels[ch].samples[i],
                        orig_doc.channels[ch].samples[i], 1e-6F);
        }
    }
}
