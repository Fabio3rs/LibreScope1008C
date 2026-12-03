#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "fixtures/generator_upload_fixture.hpp"
#include "hantek/protocol/commands.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/protocol/transport.hpp"

using namespace hantek;
using namespace hantek::protocol;

TEST(ProtocolTest, PacketEncoders) {
    auto init = encode_init();
    ASSERT_EQ(init.size(), 1U);
    EXPECT_EQ(init[0], 0xB0);

    auto ping = encode_watchdog_ping();
    ASSERT_EQ(ping.size(), 1U);
    EXPECT_EQ(ping[0], 0xF3);

    EXPECT_EQ(encode_set_gnd()[0], 0xF5);
    EXPECT_EQ(encode_exit_gnd()[0], 0xF6);
    EXPECT_EQ(encode_trigger_enable()[0], 0xC0);
    EXPECT_EQ(encode_force_trigger()[0], 0xC2);
}

TEST(ProtocolTest, ChannelCountAndOddRounding) {
    EXPECT_EQ(round_physical_channels(1), 1);
    EXPECT_EQ(round_physical_channels(2), 2);
    EXPECT_EQ(round_physical_channels(3), 4);
    EXPECT_EQ(round_physical_channels(4), 4);
    EXPECT_EQ(round_physical_channels(5), 6);
    EXPECT_EQ(round_physical_channels(6), 6);
    EXPECT_EQ(round_physical_channels(7), 8);
    EXPECT_EQ(round_physical_channels(8), 8);

    for (uint8_t count : {3, 5, 7}) {
        for (auto rate : {core::SampleRateCode::Rate_4kSa, core::SampleRateCode::Rate_2kSa}) {
            EXPECT_EQ(encode_set_channel_count(count, rate)[1], count);
            EXPECT_EQ(encode_set_channel_count(count, rate, core::AcquisitionMode::Roll)[1], count + 1);
            const double expected = core::aggregate_sample_rate_hz(rate) / count;
            const double actual = triggered_channel_rate_hz(rate, count);
            EXPECT_LE(std::abs(actual - expected), std::numeric_limits<double>::epsilon() * expected);
        }
    }

    constexpr int CHANNEL_CASE_COUNT = 8;
    constexpr std::array<double, CHANNEL_CASE_COUNT> rates = {800000, 400000, 200000, 200000,
                                             800000.0 / 6, 800000.0 / 6, 100000, 100000};
    for (uint8_t channels = 1; channels <= CHANNEL_CASE_COUNT; ++channels) {
        const double rate = triggered_channel_rate_hz(core::SampleRateCode::Rate_800kSa, channels);
        const double expected = rates[channels - 1];
        EXPECT_LE(std::abs(rate - expected), std::numeric_limits<double>::epsilon() * expected);
    }

    auto p1 = encode_set_channel_count(1);
    EXPECT_EQ(triggered_aggregate_rate_hz(core::SampleRateCode::Rate_80kSa), 75000);
    EXPECT_EQ(triggered_channel_rate_hz(core::SampleRateCode::Rate_80kSa, 8), 9375);
    EXPECT_NEAR(triggered_channel_rate_hz(core::SampleRateCode::Rate_40kSa, 4), 9259.259, 0.001);
    EXPECT_NEAR(triggered_channel_rate_hz(core::SampleRateCode::Rate_20kSa, 2), 8928.571, 0.001);
    EXPECT_NEAR(triggered_channel_rate_hz(core::SampleRateCode::Rate_8kSa, 1), 7936.508, 0.001);
    EXPECT_EQ(core::aggregate_sample_rate_hz(core::SampleRateCode::Rate_80kSa), 80000);
    EXPECT_EQ(p1[0], 0xA0);
    EXPECT_EQ(p1[1], 1);

    auto p3 = encode_set_channel_count(3);
    EXPECT_EQ(p3[0], 0xA0);
    EXPECT_EQ(p3[1], 4);

    auto p7 = encode_set_channel_count(7);
    EXPECT_EQ(p7[0], 0xA0);
    EXPECT_EQ(p7[1], 8);
}

TEST(ProtocolTest, ChannelOpenMask) {
    std::array<bool, 8> mask = {true, false, true, false, false, false, false, true};
    auto pkt = encode_set_channel_open(mask);
    ASSERT_EQ(pkt.size(), 9U);
    EXPECT_EQ(pkt[0], 0xAA);
    EXPECT_EQ(pkt[1], 1);
    EXPECT_EQ(pkt[2], 0);
    EXPECT_EQ(pkt[3], 1);
    EXPECT_EQ(pkt[4], 0);
    EXPECT_EQ(pkt[5], 0);
    EXPECT_EQ(pkt[6], 0);
    EXPECT_EQ(pkt[7], 0);
    EXPECT_EQ(pkt[8], 1);
}

TEST(ProtocolTest, ChannelVoltageRanges) {
    std::array<core::VoltageRange, 8> ranges = {
        core::VoltageRange::Range_400mV,
        core::VoltageRange::Range_2V5,
        core::VoltageRange::Range_20V,
        core::VoltageRange::Range_20V,
        core::VoltageRange::Range_400mV,
        core::VoltageRange::Range_2V5,
        core::VoltageRange::Range_400mV,
        core::VoltageRange::Range_20V
    };
    auto pkt = encode_set_channel_volt(ranges);
    ASSERT_EQ(pkt.size(), 9U);
    EXPECT_EQ(pkt[0], 0xA2);
    EXPECT_EQ(pkt[1], 1);
    EXPECT_EQ(pkt[2], 2);
    EXPECT_EQ(pkt[3], 3);
    EXPECT_EQ(pkt[4], 3);
    EXPECT_EQ(pkt[5], 1);
    EXPECT_EQ(pkt[6], 2);
    EXPECT_EQ(pkt[7], 1);
    EXPECT_EQ(pkt[8], 3);
}

TEST(ProtocolTest, HorizontalTriggerPositionBigEndian) {
    uint16_t v1 = 0x1234;
    uint32_t v2 = 0x00A1B2C3;
    uint32_t v3 = 0x00D4E5F6;

    auto pkt = encode_set_h_trig_pos(v1, v2, v3);
    ASSERT_EQ(pkt.size(), 9U);
    EXPECT_EQ(pkt[0], 0xAC);
    EXPECT_EQ(pkt[1], 0x12);
    EXPECT_EQ(pkt[2], 0x34);
    EXPECT_EQ(pkt[3], 0xA1);
    EXPECT_EQ(pkt[4], 0xB2);
    EXPECT_EQ(pkt[5], 0xC3);
    EXPECT_EQ(pkt[6], 0xD4);
    EXPECT_EQ(pkt[7], 0xE5);
    EXPECT_EQ(pkt[8], 0xF6);

    using R = core::SampleRateCode;
    EXPECT_EQ(triggered_position(R::Rate_20kSa, 1, 50), encode_set_h_trig_pos(3570, 99889, 99889));
    EXPECT_EQ(triggered_position(R::Rate_8kSa, 8, 50), encode_set_h_trig_pos(500, 251985, 251985));
    EXPECT_EQ(triggered_position(R::Rate_2_4MSa, 3, 0), encode_set_h_trig_pos(1000, 834, 834));
    EXPECT_EQ(triggered_position(R::Rate_4kSa, 3, 100), encode_set_h_trig_pos(2666, 1, 1));
    EXPECT_EQ(triggered_position(R::Rate_800kSa, 1, 100), encode_set_h_trig_pos(7996, 4998, 3));
    EXPECT_EQ(triggered_position(R::Rate_800kSa, 8, 100), encode_set_h_trig_pos(996, 4981, 21));
    EXPECT_EQ(triggered_position(R::Rate_800kSa, 5, 100), encode_set_h_trig_pos(1332, 4996, 6));
    EXPECT_EQ(triggered_position(R::Rate_800kSa, 1, 99), encode_set_h_trig_pos(7920, 4951, 51));
    EXPECT_EQ(triggered_position(R::Rate_4kSa, 1, 100), encode_set_h_trig_pos(8000, 1, 1));
}

TEST(ProtocolTest, PollAndBankLengthDecoders) {
    auto poll_cmd = encode_poll_capture();
    EXPECT_EQ(poll_cmd[0], 0xA5);
    EXPECT_EQ(poll_cmd[1], 0x5A);

    for (unsigned state = 0; state < 256; ++state) {
        const uint8_t reply[]{0xA5, static_cast<uint8_t>(state)};
        EXPECT_EQ(decode_poll_capture_response(reply), (state == 2));
    }
    const uint8_t wrong_echo[]{0, 2}, extra_byte[]{0xA5, 2, 0};
    EXPECT_FALSE(decode_poll_capture_response(wrong_echo));
    EXPECT_FALSE(decode_poll_capture_response(extra_byte));
    EXPECT_FALSE(decode_poll_capture_response(std::span(extra_byte).first(1)));

    uint8_t resp_bank_len[2] = {0x0F, 0xA0};
    EXPECT_EQ(decode_bank_length_response(resp_bank_len), 4000);
}

TEST(ProtocolTest, DeinterleaveTriggeredWithDummyLanes) {
    std::vector<uint8_t> active_ch = {0, 1, 2};
    uint16_t words[] = {
        static_cast<uint16_t>(0xF000 | 100),
        static_cast<uint16_t>(0xA000 | 200),
        static_cast<uint16_t>(0x3000 | 300),
        static_cast<uint16_t>(0x5000 | 999),
        static_cast<uint16_t>(0x1000 | 101),
        static_cast<uint16_t>(0x2000 | 201),
        static_cast<uint16_t>(0x4000 | 301),
        static_cast<uint16_t>(0x6000 | 999)
    };

    std::vector<uint8_t> raw_bytes(sizeof(words));
    std::memcpy(raw_bytes.data(), words, sizeof(words));

    std::array<std::vector<core::RawSample>, 8> out_channels;
    deinterleave_triggered_samples(raw_bytes, active_ch, out_channels);

    ASSERT_EQ(out_channels[0].size(), 2U);
    EXPECT_EQ(out_channels[0][0], 100);
    EXPECT_EQ(out_channels[0][1], 101);

    ASSERT_EQ(out_channels[1].size(), 2U);
    EXPECT_EQ(out_channels[1][0], 200);
    EXPECT_EQ(out_channels[1][1], 201);

    ASSERT_EQ(out_channels[2].size(), 2U);
    EXPECT_EQ(out_channels[2][0], 300);
    EXPECT_EQ(out_channels[2][1], 301);

    EXPECT_TRUE(out_channels[3].empty());
}

TEST(ProtocolTest, SparseTriggeredMaskAndSamples) {
    const std::array<bool, 8> mask{false, true, false, true, false, false, false, true};
    const std::array<uint8_t, 9> command{0xAA, 0, 1, 0, 1, 0, 0, 0, 1};
    EXPECT_EQ(encode_set_channel_open(mask), command);
    const std::array<uint8_t, 16> bytes{0xbc, 7, 0x54, 7, 0xb1, 7, 0xb0, 7,
                                        0xbc, 7, 0x55, 7, 0xb0, 7, 0xb1, 7};
    std::array<std::vector<core::RawSample>, 8> channels;
    deinterleave_triggered_samples(bytes, std::array<uint8_t, 3>{1, 3, 7}, channels, core::SampleRateCode::Rate_800kSa);
    std::array<std::vector<core::RawSample>, 8> expected;
    expected[1] = {1980, 1980};
    expected[3] = {1876, 1877};
    expected[7] = {1969, 1968};
    EXPECT_EQ(channels, expected);
}

TEST(ProtocolTest, TriggeredPairOrder) {
    constexpr int ACTIVE_CHANNEL_INDEX = 6;
    const std::array<uint8_t, 10> raw{1, 0xF0, 2, 0, 3, 0, 4, 0, 5, 0};
    for (auto rate : core::selectable_sample_rates) {
        std::array<std::vector<core::RawSample>, 8> output;
        deinterleave_triggered_samples(raw, std::array<uint8_t, 1>{ACTIVE_CHANNEL_INDEX}, output, rate);
        const std::vector<core::RawSample> expected = rate < core::SampleRateCode::Rate_4kSa
            ? std::vector<core::RawSample>{2, 1, 4, 3, 5} : std::vector<core::RawSample>{1, 2, 3, 4, 5};
        EXPECT_EQ(output[ACTIVE_CHANNEL_INDEX], expected);
    }
}

TEST(ProtocolTest, DeinterleaveRollWithAuxWord) {
    std::vector<uint8_t> active_ch = {0, 1};
    uint16_t words[] = {
        50, 75, 0xFFFF,
        51, 76, 0xEEEE
    };

    std::vector<uint8_t> raw_bytes(sizeof(words));
    std::memcpy(raw_bytes.data(), words, sizeof(words));

    std::array<std::vector<core::RawSample>, 8> out_channels;
    deinterleave_roll_samples(raw_bytes, active_ch, out_channels);

    ASSERT_EQ(out_channels[0].size(), 2U);
    EXPECT_EQ(out_channels[0][0], 50);
    EXPECT_EQ(out_channels[0][1], 51);

    ASSERT_EQ(out_channels[1].size(), 2U);
    EXPECT_EQ(out_channels[1][0], 75);
    EXPECT_EQ(out_channels[1][1], 76);
}

namespace {

void check_odd_continuous_rows(core::AcquisitionMode mode) {
    constexpr int SPARSE_CHANNEL_COUNT = 3;
    constexpr int ROW_SAMPLE_STRIDE_COUNTS = 10;
    constexpr int ALIGNMENT_PAD_WORDS = 1;
    constexpr int ROLL_AUX_WORDS = 1;
    constexpr double ROLL_RATE_WORDS_PER_S = 4012.0;
    constexpr double SCAN_RATE_WORDS_PER_S = 800.0;
    const bool roll = mode == core::AcquisitionMode::Roll;
    for (uint8_t count : {3, 5, 7}) {
        std::vector<uint8_t> active;
        for (uint8_t ch = 0; ch < count; ++ch) {
            active.push_back(ch);
        }
        if (count == SPARSE_CHANNEL_COUNT) {
            active = {0, 4, 7};
        }
        std::vector<uint8_t> bytes;
        for (uint8_t row : {0, 1}) {
            for (auto ch : active) {
                bytes.insert(bytes.end(), {uint8_t(ROW_SAMPLE_STRIDE_COUNTS * row + ch), 0});
            }
            bytes.insert(bytes.end(), {0xfe, 3});
            if (roll) {
                bytes.insert(bytes.end(), {0xff, 4});
            }
        }
        std::array<std::vector<core::RawSample>, 8> out;
        deinterleave_continuous_samples(mode, bytes, active, out);
        for (auto ch : active) {
            EXPECT_EQ(out[ch], (std::vector<core::RawSample>{
                                   ch, core::RawSample(ROW_SAMPLE_STRIDE_COUNTS + ch)}));
        }
        if (count == SPARSE_CHANNEL_COUNT) {
            for (const uint8_t inactive : {1, 2, 3, 5, 6}) {
                EXPECT_TRUE(out[inactive].empty());
            }
        }
        bytes.insert(bytes.end(), {0x34, 0x02, 0xff});
        for (auto &channel : out) {
            channel.clear();
        }
        deinterleave_continuous_samples(mode, bytes, active, out);
        ASSERT_EQ(out[active.front()].size(), 3U);
        EXPECT_EQ(out[active.front()].back(), 0x234);
        for (size_t col = 1; col < active.size(); ++col) {
            EXPECT_EQ(out[active[col]].size(), 2U);
        }
        const auto rate = roll ? core::SampleRateCode::Rate_4kSa : core::SampleRateCode::Rate_Roll;
        const double expected = roll
            ? ROLL_RATE_WORDS_PER_S / (count + ALIGNMENT_PAD_WORDS + ROLL_AUX_WORDS)
            : SCAN_RATE_WORDS_PER_S / (count + ALIGNMENT_PAD_WORDS);
        EXPECT_EQ(continuous_channel_rate_hz(mode, rate, count), expected);
    }
}

} // namespace

TEST(ProtocolTest, OddRollChannelCountsPreserveAlignmentAndClock) {
    check_odd_continuous_rows(core::AcquisitionMode::Roll);
}

TEST(ProtocolTest, OddScanChannelCountsPreserveAlignmentAndClock) {
    check_odd_continuous_rows(core::AcquisitionMode::Scan);
}

TEST(ProtocolTest, MockTransportHandshakeFlow) {
    MockTransport mock;
    mock.queue_response({0xB0});
    mock.queue_response({0xA0});
    mock.queue_response({0xA5, 0x02});

    auto init_pkt = encode_init();
    ASSERT_TRUE(mock.write_bulk(init_pkt).has_value());

    std::array<uint8_t, 64> rx_buf{};
    auto r1 = mock.read_bulk(rx_buf);
    ASSERT_TRUE(r1.has_value());
    EXPECT_EQ(*r1, 1U);
    EXPECT_EQ(rx_buf[0], 0xB0);

    auto ch_pkt = encode_set_channel_count(2);
    ASSERT_TRUE(mock.write_bulk(ch_pkt).has_value());

    auto r2 = mock.read_bulk(rx_buf);
    ASSERT_TRUE(r2.has_value());
    EXPECT_EQ(*r2, 1U);
    EXPECT_EQ(rx_buf[0], 0xA0);

    auto poll_pkt = encode_poll_capture();
    ASSERT_TRUE(mock.write_bulk(poll_pkt).has_value());

    auto r3 = mock.read_bulk(rx_buf);
    ASSERT_TRUE(r3.has_value());
    EXPECT_EQ(*r3, 2U);
    EXPECT_TRUE(decode_poll_capture_response(std::span(rx_buf.data(), *r3)));

    ASSERT_EQ(mock.recorded_writes.size(), 3U);
    EXPECT_EQ(mock.recorded_writes[0], (std::vector<uint8_t>{0xB0}));
    EXPECT_EQ(mock.recorded_writes[1], (std::vector<uint8_t>{0xA0, 0x02}));
    EXPECT_EQ(mock.recorded_writes[2], (std::vector<uint8_t>{0xA5, 0x5A}));
}

TEST(ProtocolTest, RollScanPacketEncodersAndDecoders) {
    auto roll_q = encode_query_roll_count();
    ASSERT_EQ(roll_q.size(), 1U);
    EXPECT_EQ(roll_q[0], 0xC7);

    auto roll_drain = encode_drain_roll_chunk();
    ASSERT_EQ(roll_drain.size(), 1U);
    EXPECT_EQ(roll_drain[0], 0xC8);

    std::array<uint8_t, 2> roll_resp = {0x0F, 0xA0};
    EXPECT_EQ(decode_roll_count_response(roll_resp), 4000);

    auto scan_q = encode_query_scan_count();
    ASSERT_EQ(scan_q.size(), 1U);
    EXPECT_EQ(scan_q[0], 0xC9);

    auto scan_drain = encode_drain_scan_chunk();
    ASSERT_EQ(scan_drain.size(), 1U);
    EXPECT_EQ(scan_drain[0], 0xCA);

    std::array<uint8_t, 2> scan_resp = {0x00, 0x40};
    EXPECT_EQ(decode_scan_count_response(scan_resp), 64);
}

TEST(ProtocolTest, DigitalPatternPackets) {
    constexpr int B8_PAYLOAD_POINTS = 62;
    for (const size_t count : {1, 62, 63, 64, 1440}) {
        std::vector<uint8_t> positions(count);
        for (size_t i = 0; i < count; ++i) {
            positions[i] = static_cast<uint8_t>(0x80U + i);
        }
        const auto packets = encode_digital_pattern({positions});
        ASSERT_TRUE(packets.has_value());
        EXPECT_EQ(packets->length[0], 0xBF);
        EXPECT_EQ((packets->length[1] | (unsigned(packets->length[2]) << 8)), count);
        EXPECT_EQ(packets->chunks.size(), (count + (B8_PAYLOAD_POINTS - 1)) / B8_PAYLOAD_POINTS);

        MockTransport mock;
        EXPECT_TRUE(mock.write_bulk(packets->length).has_value());
        for (const auto &chunk : packets->chunks) {
            EXPECT_TRUE(mock.write_bulk(chunk).has_value());
        }
        ASSERT_EQ(mock.recorded_writes.size(), packets->chunks.size() + 1);
        for (size_t index = 1; index < mock.recorded_writes.size(); ++index) {
            const auto& chunk = mock.recorded_writes[index];
            ASSERT_EQ(chunk.size(), 64U);
            EXPECT_EQ(chunk[0], 0xB8);
            EXPECT_EQ(chunk[1], index);
            for (size_t i = 0; i < B8_PAYLOAD_POINTS; ++i) {
                const auto offset = (index - 1) * B8_PAYLOAD_POINTS + i;
                EXPECT_EQ(chunk[i + 2], (offset < count ? positions[offset] : 0));
            }
        }
    }
    const std::vector<uint8_t> oversized(1441);
    EXPECT_FALSE(encode_digital_pattern({}));
    EXPECT_FALSE(encode_digital_pattern({oversized}));
}

TEST(ProtocolTest, CapturedGeneratorUpload) {
    const auto packets = encode_digital_pattern({generator_upload_fixture::positions});
    ASSERT_TRUE(packets.has_value());
    EXPECT_EQ(packets->length, generator_upload_fixture::length);
    ASSERT_EQ(packets->chunks.size(), generator_upload_fixture::chunks.size());
    for (size_t i = 0; i < packets->chunks.size(); ++i) {
        EXPECT_EQ(packets->chunks[i], generator_upload_fixture::chunks[i]);
    }
}

TEST(ProtocolTest, GeneratorNominalTiming) {
    const std::array<uint8_t, 40> positions{};
    const auto timing = calculate_digital_pattern_timing({positions}, 6000);
    ASSERT_TRUE(timing.has_value());
    EXPECT_EQ(timing->position_us, 500U);
    EXPECT_EQ(timing->pattern_us, 20000U);
    EXPECT_EQ(timing->position_rate_hz, 2000.0);
    EXPECT_EQ(timing->pattern_rate_hz, 50.0);
    const auto slow = calculate_digital_pattern_timing({positions}, 0.01);
    ASSERT_TRUE(slow.has_value());
    EXPECT_EQ(slow->position_us, 30'000'000U);
    EXPECT_FALSE(calculate_digital_pattern_timing({positions}, 0));
    EXPECT_FALSE(calculate_digital_pattern_timing({}, 6000));
}

TEST(ProtocolTest, GeneratorTimePackets) {
    EXPECT_EQ(encode_generator_time(50, 8), (std::array<uint8_t, 6>{0xB9, 1, 0xB0, 4, 0, 0}));
    EXPECT_EQ(encode_generator_time(20, 8), (std::array<uint8_t, 6>{0xB9, 1, 0xE0, 1, 0, 0}));
    EXPECT_EQ(encode_generator_time(19, 3), (std::array<uint8_t, 6>{0xB9, 2, 213, 0, 0, 0}));
    EXPECT_EQ(encode_generator_time(19, 5), (std::array<uint8_t, 6>{0xB9, 2, 206, 0, 0, 0}));
    EXPECT_EQ(encode_generator_time(19, 8), (std::array<uint8_t, 6>{0xB9, 2, 195, 0, 0, 0}));
    EXPECT_EQ(encode_generator_time(1, 8), (std::array<uint8_t, 6>{0xB9, 2, 0, 0, 0, 0}));
    EXPECT_FALSE(encode_generator_time(-1, 8));
    EXPECT_FALSE(encode_generator_time(20, 4));
    EXPECT_FALSE(encode_generator_time(std::numeric_limits<double>::quiet_NaN(), 8));
    EXPECT_FALSE(encode_generator_time(std::numeric_limits<double>::max(), 8));
}

TEST(ProtocolTest, GeneratorReadbackPackets) {
    constexpr int BA_REPLY_BYTES = 64;
    constexpr int BA_LENGTH_BYTES = 2;
    constexpr int BA_FIRST_REPLY_POINTS = BA_REPLY_BYTES - BA_LENGTH_BYTES;
    using Reply = std::array<uint8_t, BA_REPLY_BYTES>;
    for (const size_t count : {1, 62, 63, 126, 127, 1440}) {
        const size_t first_count = std::min(count, size_t{BA_FIRST_REPLY_POINTS});
        std::vector<Reply> replies(1 + (count - first_count + (BA_REPLY_BYTES - 1)) / BA_REPLY_BYTES);
        for (auto &reply : replies) {
            reply.fill(0xEF);
        }
        replies.front()[0] = static_cast<uint8_t>(count);
        replies.front()[1] = static_cast<uint8_t>(count >> 8);
        std::vector<uint8_t> expected;
        for (size_t i = 0; i < count; ++i) {
            const auto value = static_cast<uint8_t>(i);
            if (i < BA_FIRST_REPLY_POINTS) {
                replies.front()[i + BA_LENGTH_BYTES] = value;
            } else {
                const auto continuation_offset = i - BA_FIRST_REPLY_POINTS;
                replies[1 + continuation_offset / BA_REPLY_BYTES][continuation_offset % BA_REPLY_BYTES] = value;
            }
            expected.push_back(value);
        }
        EXPECT_EQ(decode_digital_pattern(replies), expected);
        EXPECT_FALSE(decode_digital_pattern(std::span(replies).first(replies.size() - 1)));
        replies.emplace_back();
        EXPECT_FALSE(decode_digital_pattern(replies));
    }
    std::array<Reply, 1> bad{};
    EXPECT_FALSE(decode_digital_pattern(bad));
    bad[0][0] = 0xA1;
    bad[0][1] = 0x05;
    EXPECT_FALSE(decode_digital_pattern(bad));
}

TEST(ProtocolTest, GeneratorCommandEncoders) {
    EXPECT_EQ(encode_generator_slot(0), (std::array<uint8_t, 2>{0xB7, 0x00}));
    EXPECT_EQ(encode_generator_slot(5), (std::array<uint8_t, 2>{0xB7, 0x05}));
    EXPECT_EQ(encode_generator_output(8, true), (std::array<uint8_t, 3>{0xBB, 8, 1}));
    EXPECT_EQ(encode_generator_output(8, false), (std::array<uint8_t, 3>{0xBB, 8, 0}));
    EXPECT_EQ(encode_generator_output(3, true), (std::array<uint8_t, 3>{0xBB, 3, 1}));
    EXPECT_EQ(encode_generator_io_program(true), (std::array<uint8_t, 2>{0xBC, 1}));
    EXPECT_EQ(encode_generator_io_program(false), (std::array<uint8_t, 2>{0xBC, 0}));
    EXPECT_EQ(encode_save_to_device(), (std::array<uint8_t, 1>{0xEA}));
    EXPECT_EQ(encode_generator_readback_query(), (std::array<uint8_t, 1>{0xBA}));
}

TEST(ProtocolTest, GeneratorFrequencyAndAsymmetricPattern) {
    const auto f1 = calculate_frequency_from_period(500.0, 40);
    ASSERT_TRUE(f1.has_value());
    EXPECT_NEAR(*f1, 50.0, 1e-6);

    const auto step1 = calculate_step_us_from_frequency(50.0, 40);
    ASSERT_TRUE(step1.has_value());
    EXPECT_NEAR(*step1, 500.0, 1e-6);

    const auto f2 = calculate_frequency_from_period(1.0, 1440);
    ASSERT_TRUE(f2.has_value());
    EXPECT_NEAR(*f2, (1'000'000.0 / 1440.0), 1e-6);

    EXPECT_FALSE(calculate_frequency_from_period(0.0, 40));
    EXPECT_FALSE(calculate_frequency_from_period(-10.0, 40));
    EXPECT_FALSE(calculate_frequency_from_period(100.0, 0));
    EXPECT_FALSE(calculate_frequency_from_period(100.0, 1441));
    EXPECT_FALSE(calculate_step_us_from_frequency(0.0, 40));
    EXPECT_FALSE(calculate_step_us_from_frequency(-50.0, 40));
    EXPECT_FALSE(calculate_step_us_from_frequency(50.0, 0));
    EXPECT_FALSE(calculate_step_us_from_frequency(50.0, 1441));

    const std::array<uint8_t, 3> asym_positions = {0x01, 0x02, 0x80};
    const auto packets = encode_digital_pattern({asym_positions});
    ASSERT_TRUE(packets.has_value());
    EXPECT_EQ(packets->length, (std::array<uint8_t, 3>{0xBF, 3, 0}));
    ASSERT_EQ(packets->chunks.size(), 1U);
    EXPECT_EQ(packets->chunks[0][0], 0xB8);
    EXPECT_EQ(packets->chunks[0][1], 1);
    EXPECT_EQ(packets->chunks[0][2], 0x01);
    EXPECT_EQ(packets->chunks[0][3], 0x02);
    EXPECT_EQ(packets->chunks[0][4], 0x80);
    for (size_t i = 5; i < 64; ++i) {
        EXPECT_EQ(packets->chunks[0][i], 0);
    }

    std::array<std::array<uint8_t, 64>, 1> replies{};
    replies[0].fill(0);
    replies[0][0] = 3;
    replies[0][1] = 0;
    replies[0][2] = 0x01;
    replies[0][3] = 0x02;
    replies[0][4] = 0x80;
    const auto decoded = decode_digital_pattern(replies);
    ASSERT_TRUE(decoded.has_value());
    ASSERT_EQ(decoded->size(), 3U);
    EXPECT_EQ((*decoded)[0], 0x01);
    EXPECT_EQ((*decoded)[1], 0x02);
    EXPECT_EQ((*decoded)[2], 0x80);
}
