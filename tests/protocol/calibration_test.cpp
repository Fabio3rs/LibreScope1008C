#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "hantek/protocol/calibration.hpp"
#include "hantek/protocol/packets.hpp"

using namespace hantek;
using namespace hantek::protocol;

namespace {

// Captured bank dimensions are independent of the decoder.
constexpr int CAPTURE_CHANNEL_COUNT = 8;
constexpr int ZERO_BANK_BYTES = 64;
constexpr int ZERO_CAPTURE_BYTES = 128;
constexpr int AMPLITUDE_FULL_BANK_BYTES = 64;
constexpr int AMPLITUDE_TAIL_OFFSET_BYTES = 128;
constexpr int AMPLITUDE_CAPTURE_BYTES = 184;

constexpr const char* REAL_B5_HEX = "000800080008000800080008000800087507660766077407830769078a077f0793078f078b079b07a2078f07a807a307d507db07cb07da07de07d107d907de07";
constexpr const char* REAL_B6_HEX = "04040404040404040404040404040404b800aa00af00ae00ba00ab00b600b2008b008f00900094009000900093009300f901f901f901fb01fa01fb01f801f901";
constexpr const char* REAL_F7_HEX = "28fdcafbddfa75f968006000640063006a0061006700650098017c01870184019c017f0194018b01cd02a302b402af02d602a802ca02bb02a3ffacffa8ffaaff";
constexpr const char* REAL_F8_HEX = "a2ffabffa4ffa6fffafe14ff09ff0cfff6fe11fffdfe04ff98febcfeacfeb2fe92feb8fe9cfea7fe84ff80ff7dff79ff7eff7cff7aff7bffc3feb5feadfea2fe";
constexpr const char* REAL_FA_HEX = "affeaffea2fea3fe71017b017e0186017e017e01830184016f027b0281028b0280028002880288021ffe04fef5fde1fdf9fdfbfde2fde3fd";

std::vector<uint8_t> hex_to_bytes(std::string_view hex) {
    constexpr int HEX_DIGITS_PER_BYTE = 2;
    constexpr int HEX_RADIX = 16;
    std::vector<uint8_t> bytes;
    bytes.reserve(hex.size() / HEX_DIGITS_PER_BYTE);
    for (size_t i = 0; i < hex.size(); i += HEX_DIGITS_PER_BYTE) {
        uint8_t byte = static_cast<uint8_t>(
            std::stoi(std::string(hex.substr(i, HEX_DIGITS_PER_BYTE)), nullptr, HEX_RADIX)
        );
        bytes.push_back(byte);
    }
    return bytes;
}

} // namespace

TEST(CalibrationTest, DefaultNominalCalibration) {
    ZeroCalibrationTable default_zero;
    for (uint8_t ch = 0; ch < CAPTURE_CHANNEL_COUNT; ++ch) {
        EXPECT_EQ(default_zero.zero_offset(ch, core::VoltageRange::Range_400mV), 2048);
        EXPECT_EQ(default_zero.zero_offset(ch, core::VoltageRange::Range_2V5), 2048);
        EXPECT_EQ(default_zero.zero_offset(ch, core::VoltageRange::Range_20V), 2048);
        EXPECT_NEAR(
            default_zero.gain_correction(ch, core::VoltageRange::Range_20V),
            1.0F, 1e-4F);
    }
}

TEST(CalibrationTest, RealHardwareZeroCalibration) {
    auto b5 = hex_to_bytes(REAL_B5_HEX);
    auto b6 = hex_to_bytes(REAL_B6_HEX);
    ASSERT_EQ(b5.size(), 64U);
    ASSERT_EQ(b6.size(), 64U);

    std::array<uint8_t, ZERO_CAPTURE_BYTES> offset_bytes{};
    std::ranges::copy(b5, offset_bytes.begin());
    std::ranges::copy(b6, offset_bytes.begin() + ZERO_BANK_BYTES);

    ZeroCalibrationTable zero_table = decode_zero_calibration(offset_bytes);

    for (uint8_t ch = 0; ch < CAPTURE_CHANNEL_COUNT; ++ch) {
        EXPECT_EQ(zero_table.words[ch], 2048);
    }

    constexpr std::array<uint16_t, 8> exp_r1 = {1909, 1894, 1894, 1908, 1923, 1897, 1930, 1919};
    for (uint8_t ch = 0; ch < CAPTURE_CHANNEL_COUNT; ++ch) {
        EXPECT_EQ(zero_table.zero_offset(ch, core::VoltageRange::Range_400mV), exp_r1[ch]);
        EXPECT_TRUE(zero_table.is_valid_zero(ch, core::VoltageRange::Range_400mV));
    }

    constexpr std::array<uint16_t, 8> exp_r2 = {1939, 1935, 1931, 1947, 1954, 1935, 1960, 1955};
    for (uint8_t ch = 0; ch < CAPTURE_CHANNEL_COUNT; ++ch) {
        EXPECT_EQ(zero_table.zero_offset(ch, core::VoltageRange::Range_2V5), exp_r2[ch]);
        EXPECT_TRUE(zero_table.is_valid_zero(ch, core::VoltageRange::Range_2V5));
    }

    constexpr std::array<uint16_t, 8> exp_r3 = {2005, 2011, 1995, 2010, 2014, 2001, 2009, 2014};
    for (uint8_t ch = 0; ch < CAPTURE_CHANNEL_COUNT; ++ch) {
        EXPECT_EQ(zero_table.zero_offset(ch, core::VoltageRange::Range_20V), exp_r3[ch]);
        EXPECT_TRUE(zero_table.is_valid_zero(ch, core::VoltageRange::Range_20V));
    }

    constexpr std::array<uint16_t, 8> exp_div_r3 = {505, 505, 505, 507, 506, 507, 504, 505};
    for (uint8_t ch = 0; ch < CAPTURE_CHANNEL_COUNT; ++ch) {
        EXPECT_EQ(zero_table.scale_divisor(ch, core::VoltageRange::Range_20V), exp_div_r3[ch]);
        const float expected_gain = 513.0F / static_cast<float>(exp_div_r3[ch]);
        EXPECT_NEAR(
            zero_table.gain_correction(ch, core::VoltageRange::Range_20V),
            expected_gain, 1e-4F);
    }
}

TEST(CalibrationTest, CorruptedZeroProtection) {
    ZeroCalibrationTable bad_table;
    bad_table.words[8] = 0;
    bad_table.words[9] = 0xFFFF;
    bad_table.words[10] = 500;

    EXPECT_FALSE(bad_table.is_valid_zero(0, core::VoltageRange::Range_400mV));
    EXPECT_EQ(bad_table.zero_offset(0, core::VoltageRange::Range_400mV), 2048);

    EXPECT_FALSE(bad_table.is_valid_zero(1, core::VoltageRange::Range_400mV));
    EXPECT_EQ(bad_table.zero_offset(1, core::VoltageRange::Range_400mV), 2048);

    EXPECT_FALSE(bad_table.is_valid_zero(2, core::VoltageRange::Range_400mV));
    EXPECT_EQ(bad_table.zero_offset(2, core::VoltageRange::Range_400mV), 2048);
}

TEST(CalibrationTest, RealHardwareAmplitudeCalibration) {
    auto f7 = hex_to_bytes(REAL_F7_HEX);
    auto f8 = hex_to_bytes(REAL_F8_HEX);
    auto fa = hex_to_bytes(REAL_FA_HEX);
    ASSERT_EQ(f7.size(), 64U);
    ASSERT_EQ(f8.size(), 64U);
    ASSERT_EQ(fa.size(), 56U);

    std::array<uint8_t, AMPLITUDE_CAPTURE_BYTES> amp_bytes{};
    std::ranges::copy(f7, amp_bytes.begin());
    std::ranges::copy(f8, amp_bytes.begin() + AMPLITUDE_FULL_BANK_BYTES);
    std::ranges::copy(fa, amp_bytes.begin() + AMPLITUDE_TAIL_OFFSET_BYTES);

    AmplitudeCalibrationTable amp_table = decode_amplitude_calibration(amp_bytes);
    EXPECT_EQ(amp_table.words.size(), 92U);

    float gain_ch1 = amp_table.amplitude_gain(0, 0);
    EXPECT_NEAR(gain_ch1, 1028.0F / 634.0F, 1e-3F);

    AmplitudeCalibrationTable zero_delta_table{};
    EXPECT_EQ(zero_delta_table.amplitude_gain(0, 0), 1.0F);
}

TEST(CalibrationTest, CalibratedVoltsPhysicalConversion) {
    constexpr int CAPTURED_CH1_20V_ZERO_CODE = 2005;
    constexpr int SIGNAL_DELTA_COUNTS = 100;
    constexpr double PROBE_ATTENUATION = 10.0;
    auto b5 = hex_to_bytes(REAL_B5_HEX);
    auto b6 = hex_to_bytes(REAL_B6_HEX);
    auto f7 = hex_to_bytes(REAL_F7_HEX);
    auto f8 = hex_to_bytes(REAL_F8_HEX);
    auto fa = hex_to_bytes(REAL_FA_HEX);

    std::array<uint8_t, ZERO_CAPTURE_BYTES> offset_bytes{};
    std::ranges::copy(b5, offset_bytes.begin());
    std::ranges::copy(b6, offset_bytes.begin() + ZERO_BANK_BYTES);

    std::array<uint8_t, AMPLITUDE_CAPTURE_BYTES> amp_bytes{};
    std::ranges::copy(f7, amp_bytes.begin());
    std::ranges::copy(f8, amp_bytes.begin() + AMPLITUDE_FULL_BANK_BYTES);
    std::ranges::copy(fa, amp_bytes.begin() + AMPLITUDE_TAIL_OFFSET_BYTES);

    ParsedCalibration cal = parse_factory_calibration(offset_bytes, amp_bytes);

    double v_zero = cal.calibrated_volts(CAPTURED_CH1_20V_ZERO_CODE, 0, core::VoltageRange::Range_20V);
    EXPECT_NEAR(v_zero, 0.0, 1e-9);

    double v_100 = cal.calibrated_volts(CAPTURED_CH1_20V_ZERO_CODE + SIGNAL_DELTA_COUNTS,
                                       0, core::VoltageRange::Range_20V);
    EXPECT_NEAR(v_100, 1.01584, 1e-4);

    double v_10x = cal.calibrated_volts(CAPTURED_CH1_20V_ZERO_CODE + SIGNAL_DELTA_COUNTS,
                                       0, core::VoltageRange::Range_20V, PROBE_ATTENUATION);
    EXPECT_NEAR(v_10x, 10.1584, 1e-3);
}

TEST(CalibrationTest, TemperatureAndArmVersion) {
    std::vector<uint8_t> e6_resp = hex_to_bytes("bf06bb06ba06bb06bb06");
    auto temp = decode_temperature_response(e6_resp);
    ASSERT_TRUE(temp.has_value());
    EXPECT_NEAR(*temp, 22.2418, 0.01);

    std::array<uint8_t, 8> short_e6{};
    EXPECT_FALSE(decode_temperature_response(short_e6).has_value());

    std::array<uint8_t, 2> arm_resp = {1, 9};
    auto arm = decode_arm_version_response(arm_resp);
    ASSERT_TRUE(arm.has_value());
    EXPECT_EQ(arm->major, 1);
    EXPECT_EQ(arm->minor, 9);
    EXPECT_FALSE(decode_arm_version_response(std::array<uint8_t, 1>{1}));
    EXPECT_FALSE(decode_arm_version_response(std::array<uint8_t, 3>{1, 9, 0}));

    std::array<uint8_t, 2> cal_temp_resp = {0xE4, 0x06};
    EXPECT_EQ(decode_cal_temperature_response(cal_temp_resp), 1764);
}

TEST(CalibrationTest, WriteCalibrationEncoders) {
    constexpr int ZERO_WRITE_PAYLOAD_BYTES = 32;
    std::array<uint8_t, ZERO_WRITE_PAYLOAD_BYTES> chunk{};
    for (size_t i = 0; i < ZERO_WRITE_PAYLOAD_BYTES; ++i) {
        chunk[i] = static_cast<uint8_t>(i + 1);
    }

    auto b1 = encode_write_zero_cal_chunk(0, chunk);
    EXPECT_EQ(b1.size(), 33U);
    EXPECT_EQ(b1[0], 0xB1);
    EXPECT_EQ(b1[1], 1);
    EXPECT_EQ(b1[32], 32);

    EXPECT_EQ(encode_write_zero_cal_chunk(1, chunk)[0], 0xB2);
    EXPECT_EQ(encode_write_zero_cal_chunk(2, chunk)[0], 0xB3);
    EXPECT_EQ(encode_write_zero_cal_chunk(3, chunk)[0], 0xB4);

    std::array<uint8_t, 63> amp63{};
    amp63[0] = 0xAA;
    amp63[62] = 0x55;

    auto f1 = encode_write_amp_cal_chunk_1(amp63);
    EXPECT_EQ(f1.size(), 64U);
    EXPECT_EQ(f1[0], 0xF1);
    EXPECT_EQ(f1[1], 0xAA);
    EXPECT_EQ(f1[63], 0x55);

    auto f2 = encode_write_amp_cal_chunk_2(amp63);
    EXPECT_EQ(f2.size(), 64U);
    EXPECT_EQ(f2[0], 0xF2);

    std::array<uint8_t, 58> amp58{};
    amp58[0] = 0x12;
    amp58[57] = 0x34;

    auto f9 = encode_write_amp_cal_chunk_3(amp58);
    EXPECT_EQ(f9.size(), 59U);
    EXPECT_EQ(f9[0], 0xF9);
    EXPECT_EQ(f9[1], 0x12);
    EXPECT_EQ(f9[58], 0x34);
}
