#include <iostream>
#include <vector>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <cstring>
#include "hantek/protocol/commands.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/protocol/transport.hpp"
#include "fixtures/generator_upload_fixture.hpp"

using namespace hantek;
using namespace hantek::protocol;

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

} // namespace

void test_packet_encoders() {
    auto init = encode_init();
    TEST_ASSERT(init.size() == 1);
    TEST_ASSERT(init[0] == 0xB0);

    auto ping = encode_watchdog_ping();
    TEST_ASSERT(ping.size() == 1);
    TEST_ASSERT(ping[0] == 0xF3);

    auto gnd = encode_set_gnd();
    TEST_ASSERT(gnd[0] == 0xF5);

    auto exit_gnd = encode_exit_gnd();
    TEST_ASSERT(exit_gnd[0] == 0xF6);

    auto trig_en = encode_trigger_enable();
    TEST_ASSERT(trig_en[0] == 0xC0);

    auto force_trig = encode_force_trigger();
    TEST_ASSERT(force_trig[0] == 0xC2);
}

void test_channel_count_and_odd_rounding() {
    TEST_ASSERT(round_physical_channels(1) == 1);
    TEST_ASSERT(round_physical_channels(2) == 2);
    TEST_ASSERT(round_physical_channels(3) == 4);
    TEST_ASSERT(round_physical_channels(4) == 4);
    TEST_ASSERT(round_physical_channels(5) == 6);
    TEST_ASSERT(round_physical_channels(6) == 6);
    TEST_ASSERT(round_physical_channels(7) == 8);
    TEST_ASSERT(round_physical_channels(8) == 8);

    for (uint8_t count : {3, 5, 7}) {
        for (auto rate : {core::SampleRateCode::Rate_4kSa, core::SampleRateCode::Rate_2kSa}) {
            TEST_ASSERT(encode_set_channel_count(count, rate)[1] == count);
            TEST_ASSERT(encode_set_channel_count(count, rate, core::AcquisitionMode::Roll)[1] == count + 1);
            const double expected = core::aggregate_sample_rate_hz(rate) / count;
            const double actual = triggered_channel_rate_hz(rate, count);
            TEST_ASSERT(std::abs(actual - expected) <= std::numeric_limits<double>::epsilon() * expected);
        }
    }

    constexpr std::array<double, 8> rates = {800000, 400000, 200000, 200000,
                                             800000.0 / 6, 800000.0 / 6, 100000, 100000};
    for (uint8_t channels = 1; channels <= 8; ++channels) {
        const double rate = triggered_channel_rate_hz(core::SampleRateCode::Rate_800kSa, channels);
        const double expected = rates[channels - 1];
        TEST_ASSERT(std::abs(rate - expected) <= std::numeric_limits<double>::epsilon() * expected);
    }

    auto p1 = encode_set_channel_count(1);
    TEST_ASSERT(triggered_aggregate_rate_hz(core::SampleRateCode::Rate_80kSa) == 75000);
    TEST_ASSERT(triggered_channel_rate_hz(core::SampleRateCode::Rate_80kSa, 8) == 9375);
    TEST_ASSERT(std::abs(triggered_channel_rate_hz(core::SampleRateCode::Rate_40kSa, 4) - 9259.259) < 0.001);
    TEST_ASSERT(std::abs(triggered_channel_rate_hz(core::SampleRateCode::Rate_20kSa, 2) - 8928.571) < 0.001);
    TEST_ASSERT(std::abs(triggered_channel_rate_hz(core::SampleRateCode::Rate_8kSa, 1) - 7936.508) < 0.001);
    TEST_ASSERT(core::aggregate_sample_rate_hz(core::SampleRateCode::Rate_80kSa) == 80000);
    TEST_ASSERT(p1[0] == 0xA0 && p1[1] == 1);

    auto p3 = encode_set_channel_count(3);
    TEST_ASSERT(p3[0] == 0xA0 && p3[1] == 4);

    auto p7 = encode_set_channel_count(7);
    TEST_ASSERT(p7[0] == 0xA0 && p7[1] == 8);
}

void test_channel_open_mask() {
    std::array<bool, 8> mask = {true, false, true, false, false, false, false, true};
    auto pkt = encode_set_channel_open(mask);
    TEST_ASSERT(pkt.size() == 9);
    TEST_ASSERT(pkt[0] == 0xAA);
    TEST_ASSERT(pkt[1] == 1);
    TEST_ASSERT(pkt[2] == 0);
    TEST_ASSERT(pkt[3] == 1);
    TEST_ASSERT(pkt[4] == 0);
    TEST_ASSERT(pkt[5] == 0);
    TEST_ASSERT(pkt[6] == 0);
    TEST_ASSERT(pkt[7] == 0);
    TEST_ASSERT(pkt[8] == 1);
}

void test_channel_voltage_ranges() {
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
    TEST_ASSERT(pkt.size() == 9);
    TEST_ASSERT(pkt[0] == 0xA2);
    TEST_ASSERT(pkt[1] == 1);
    TEST_ASSERT(pkt[2] == 2);
    TEST_ASSERT(pkt[3] == 3);
    TEST_ASSERT(pkt[4] == 3);
    TEST_ASSERT(pkt[5] == 1);
    TEST_ASSERT(pkt[6] == 2);
    TEST_ASSERT(pkt[7] == 1);
    TEST_ASSERT(pkt[8] == 3);
}

void test_h_trig_pos_big_endian() {
    uint16_t v1 = 0x1234;
    uint32_t v2 = 0x00A1B2C3;
    uint32_t v3 = 0x00D4E5F6;

    auto pkt = encode_set_h_trig_pos(v1, v2, v3);
    TEST_ASSERT(pkt.size() == 9);
    TEST_ASSERT(pkt[0] == 0xAC);
    TEST_ASSERT(pkt[1] == 0x12);
    TEST_ASSERT(pkt[2] == 0x34);
    TEST_ASSERT(pkt[3] == 0xA1);
    TEST_ASSERT(pkt[4] == 0xB2);
    TEST_ASSERT(pkt[5] == 0xC3);
    TEST_ASSERT(pkt[6] == 0xD4);
    TEST_ASSERT(pkt[7] == 0xE5);
    TEST_ASSERT(pkt[8] == 0xF6);

    using R = core::SampleRateCode;
    TEST_ASSERT(triggered_position(R::Rate_20kSa, 1, 50) == encode_set_h_trig_pos(3570, 99889, 99889));
    TEST_ASSERT(triggered_position(R::Rate_8kSa, 8, 50) == encode_set_h_trig_pos(500, 251985, 251985));
    TEST_ASSERT(triggered_position(R::Rate_2_4MSa, 3, 0) == encode_set_h_trig_pos(1000, 834, 834));
    TEST_ASSERT(triggered_position(R::Rate_4kSa, 3, 100) == encode_set_h_trig_pos(2666, 1, 1));
    TEST_ASSERT(triggered_position(R::Rate_800kSa, 1, 100) == encode_set_h_trig_pos(7996, 4998, 3));
    TEST_ASSERT(triggered_position(R::Rate_800kSa, 8, 100) == encode_set_h_trig_pos(996, 4981, 21));
    TEST_ASSERT(triggered_position(R::Rate_800kSa, 5, 100) == encode_set_h_trig_pos(1332, 4996, 6));
    TEST_ASSERT(triggered_position(R::Rate_800kSa, 1, 99) == encode_set_h_trig_pos(7920, 4951, 51));
    TEST_ASSERT(triggered_position(R::Rate_4kSa, 1, 100) == encode_set_h_trig_pos(8000, 1, 1));
}

void test_poll_and_bank_length_decoders() {
    auto poll_cmd = encode_poll_capture();
    TEST_ASSERT(poll_cmd[0] == 0xA5 && poll_cmd[1] == 0x5A);

    for (unsigned state = 0; state < 256; ++state) {
        const uint8_t reply[]{0xA5, static_cast<uint8_t>(state)};
        TEST_ASSERT(decode_poll_capture_response(reply) == (state == 2));
    }
    const uint8_t wrong_echo[]{0, 2}, extra_byte[]{0xA5, 2, 0};
    TEST_ASSERT(!decode_poll_capture_response(wrong_echo) && !decode_poll_capture_response(extra_byte));
    TEST_ASSERT(!decode_poll_capture_response(std::span(extra_byte).first(1)));

    uint8_t resp_bank_len[2] = {0x0F, 0xA0}; // Big-Endian: (0x0F << 8) | 0xA0 = 4000 bytes
    TEST_ASSERT(decode_bank_length_response(resp_bank_len) == 4000);
}

void test_deinterleave_triggered_with_dummy_lanes() {
    // 3 canais ativos: CH0, CH1, CH2.
    // O hardware amostra 4 pistas (1 dummy): [CH0, CH1, CH2, DUMMY, CH0, CH1, CH2, DUMMY]
    std::vector<uint8_t> active_ch = {0, 1, 2};

    // Amostras:
    // Ch0: 100, 101
    // Ch1: 200, 201
    // Ch2: 300, 301
    // Dummy: 999, 999
    // Palavras com 12-bit mask: e.g. bit 15 setado (0xF000 | 100) deve ser mascarado para 100!
    uint16_t words[] = {
        static_cast<uint16_t>(0xF000 | 100),
        static_cast<uint16_t>(0xA000 | 200),
        static_cast<uint16_t>(0x3000 | 300),
        static_cast<uint16_t>(0x5000 | 999), // Dummy
        static_cast<uint16_t>(0x1000 | 101),
        static_cast<uint16_t>(0x2000 | 201),
        static_cast<uint16_t>(0x4000 | 301),
        static_cast<uint16_t>(0x6000 | 999)  // Dummy
    };

    std::vector<uint8_t> raw_bytes(sizeof(words));
    std::memcpy(raw_bytes.data(), words, sizeof(words));

    std::array<std::vector<core::RawSample>, 8> out_channels;
    deinterleave_triggered_samples(raw_bytes, active_ch, out_channels);

    TEST_ASSERT(out_channels[0].size() == 2);
    TEST_ASSERT(out_channels[0][0] == 100);
    TEST_ASSERT(out_channels[0][1] == 101);

    TEST_ASSERT(out_channels[1].size() == 2);
    TEST_ASSERT(out_channels[1][0] == 200);
    TEST_ASSERT(out_channels[1][1] == 201);

    TEST_ASSERT(out_channels[2].size() == 2);
    TEST_ASSERT(out_channels[2][0] == 300);
    TEST_ASSERT(out_channels[2][1] == 301);

    // Dummy descartado, CH3 vazio
    TEST_ASSERT(out_channels[3].empty());
}

void test_sparse_triggered_mask_and_samples() {
    // First two rows of tags-248-0-4.bin. CH4 was set to +/-400 mV.
    const std::array<bool, 8> mask{false, true, false, true, false, false, false, true};
    const std::array<uint8_t, 9> command{0xAA, 0, 1, 0, 1, 0, 0, 0, 1};
    TEST_ASSERT(encode_set_channel_open(mask) == command);
    const std::array<uint8_t, 16> bytes{0xbc, 7, 0x54, 7, 0xb1, 7, 0xb0, 7,
                                        0xbc, 7, 0x55, 7, 0xb0, 7, 0xb1, 7};
    std::array<std::vector<core::RawSample>, 8> channels;
    deinterleave_triggered_samples(bytes, std::array<uint8_t, 3>{1, 3, 7}, channels, core::SampleRateCode::Rate_800kSa);
    std::array<std::vector<core::RawSample>, 8> expected;
    expected[1] = {1980, 1980};
    expected[3] = {1876, 1877};
    expected[7] = {1969, 1968};
    TEST_ASSERT(channels == expected);
}

void test_triggered_pair_order() {
    const std::array<uint8_t, 10> raw{1, 0xF0, 2, 0, 3, 0, 4, 0, 5, 0};
    for (auto rate : core::selectable_sample_rates) {
        std::array<std::vector<core::RawSample>, 8> output;
        deinterleave_triggered_samples(raw, std::array<uint8_t, 1>{6}, output, rate);
        const std::vector<core::RawSample> expected = rate < core::SampleRateCode::Rate_4kSa
            ? std::vector<core::RawSample>{2, 1, 4, 3, 5} : std::vector<core::RawSample>{1, 2, 3, 4, 5};
        TEST_ASSERT(output[6] == expected);
    }
}

void test_deinterleave_roll_with_aux_word() {
    // 2 canais ativos: CH0, CH1.
    // Linha tem 3 palavras: [CH0, CH1, AUX]
    std::vector<uint8_t> active_ch = {0, 1};

    uint16_t words[] = {
        50, 75, 0xFFFF, // Linha 0 (CH0=50, CH1=75, AUX descartada)
        51, 76, 0xEEEE  // Linha 1 (CH0=51, CH1=76, AUX descartada)
    };

    std::vector<uint8_t> raw_bytes(sizeof(words));
    std::memcpy(raw_bytes.data(), words, sizeof(words));

    std::array<std::vector<core::RawSample>, 8> out_channels;
    deinterleave_roll_samples(raw_bytes, active_ch, out_channels);

    TEST_ASSERT(out_channels[0].size() == 2);
    TEST_ASSERT(out_channels[0][0] == 50);
    TEST_ASSERT(out_channels[0][1] == 51);

    TEST_ASSERT(out_channels[1].size() == 2);
    TEST_ASSERT(out_channels[1][0] == 75);
    TEST_ASSERT(out_channels[1][1] == 76);
}

void check_odd_continuous_rows(core::AcquisitionMode mode) {
    const bool roll = mode == core::AcquisitionMode::Roll;
    for (uint8_t count : {3, 5, 7}) {
        std::vector<uint8_t> active;
        for (uint8_t ch = 0; ch < count; ++ch) active.push_back(ch);
        if (count == 3) active = {0, 4, 7};
        std::vector<uint8_t> bytes;
        for (uint8_t row : {0, 1}) {
            for (auto ch : active) bytes.insert(bytes.end(), {uint8_t(10 * row + ch), 0});
            bytes.insert(bytes.end(), {0xfe, 3});
            if (roll) bytes.insert(bytes.end(), {0xff, 4});
        }
        std::array<std::vector<core::RawSample>, 8> out;
        deinterleave_continuous_samples(mode, bytes, active, out);
        for (auto ch : active)
            TEST_ASSERT((out[ch] == std::vector<core::RawSample>{ch, core::RawSample(10 + ch)}));
        if (count == 3)
            for (const uint8_t inactive : {1, 2, 3, 5, 6}) TEST_ASSERT(out[inactive].empty());
        // Decode an incomplete final row without reading the trailing half-word.
        bytes.insert(bytes.end(), {0x34, 0x02, 0xff});
        for (auto& channel : out) channel.clear();
        deinterleave_continuous_samples(mode, bytes, active, out);
        TEST_ASSERT(out[active.front()].size() == 3 && out[active.front()].back() == 0x234);
        for (size_t col = 1; col < active.size(); ++col)
            TEST_ASSERT(out[active[col]].size() == 2);
        const auto rate = roll ? core::SampleRateCode::Rate_4kSa : core::SampleRateCode::Rate_Roll;
        const double expected = roll ? 4012.0 / (count + 2) : 800.0 / (count + 1);
        TEST_ASSERT(continuous_channel_rate_hz(mode, rate, count) == expected);
    }
}

void test_mock_transport_handshake_flow() {
    MockTransport mock;

    // Simula fila de respostas USB do dispositivo
    mock.queue_response({0xB0});       // Resposta do handshake
    mock.queue_response({0xA0});       // Resposta de set channel count
    mock.queue_response({0xA5, 0x02}); // Resposta do polling (dados prontos)

    // 1. Envia Init (0xB0)
    auto init_pkt = encode_init();
    auto w1 = mock.write_bulk(init_pkt);
    TEST_ASSERT(w1.has_value());

    std::array<uint8_t, 64> rx_buf{};
    auto r1 = mock.read_bulk(rx_buf);
    TEST_ASSERT(r1.has_value() && *r1 == 1 && rx_buf[0] == 0xB0);

    // 2. Envia Set Channels (0xA0)
    auto ch_pkt = encode_set_channel_count(2);
    auto w2 = mock.write_bulk(ch_pkt);
    TEST_ASSERT(w2.has_value());

    auto r2 = mock.read_bulk(rx_buf);
    TEST_ASSERT(r2.has_value() && *r2 == 1 && rx_buf[0] == 0xA0);

    // 3. Envia Poll (0xA5 0x5A)
    auto poll_pkt = encode_poll_capture();
    auto w3 = mock.write_bulk(poll_pkt);
    TEST_ASSERT(w3.has_value());

    auto r3 = mock.read_bulk(rx_buf);
    TEST_ASSERT(r3.has_value() && *r3 == 2);
    TEST_ASSERT(decode_poll_capture_response(std::span(rx_buf.data(), *r3)));

    // Verifica gravações registradas
    TEST_ASSERT(mock.recorded_writes.size() == 3);
    TEST_ASSERT((mock.recorded_writes[0] == std::vector<uint8_t>{0xB0}));
    TEST_ASSERT((mock.recorded_writes[1] == std::vector<uint8_t>{0xA0, 0x02}));
    TEST_ASSERT((mock.recorded_writes[2] == std::vector<uint8_t>{0xA5, 0x5A}));
}

void test_roll_scan_packet_encoders_and_decoders() {
    // Teste de codificadores Roll (0xC7, 0xC8)
    auto roll_q = encode_query_roll_count();
    TEST_ASSERT(roll_q.size() == 1 && roll_q[0] == 0xC7);

    auto roll_drain = encode_drain_roll_chunk();
    TEST_ASSERT(roll_drain.size() == 1 && roll_drain[0] == 0xC8);

    // Decodificação de contagem Roll (Big-endian byte count)
    std::array<uint8_t, 2> roll_resp = {0x0F, 0xA0};
    TEST_ASSERT(decode_roll_count_response(roll_resp) == 4000);

    // Teste de codificadores Scan (0xC9, 0xCA)
    auto scan_q = encode_query_scan_count();
    TEST_ASSERT(scan_q.size() == 1 && scan_q[0] == 0xC9);

    auto scan_drain = encode_drain_scan_chunk();
    TEST_ASSERT(scan_drain.size() == 1 && scan_drain[0] == 0xCA);

    // Decodificação de contagem Scan
    std::array<uint8_t, 2> scan_resp = {0x00, 0x40}; // 64 bytes
    TEST_ASSERT(decode_scan_count_response(scan_resp) == 64);
}

void test_digital_pattern_packets() {
    for (const size_t count : {1, 62, 63, 64, 1440}) {
        std::vector<uint8_t> positions(count);
        for (size_t i = 0; i < count; ++i) positions[i] = static_cast<uint8_t>(0x80u + i);
        const auto packets = encode_digital_pattern({positions});
        TEST_ASSERT(packets);
        TEST_ASSERT(packets->length[0] == 0xBF);
        TEST_ASSERT((packets->length[1] | (unsigned(packets->length[2]) << 8)) == count);
        TEST_ASSERT(packets->chunks.size() == (count + 61) / 62);

        MockTransport mock;
        TEST_ASSERT(mock.write_bulk(packets->length));
        for (const auto& chunk : packets->chunks) TEST_ASSERT(mock.write_bulk(chunk));
        TEST_ASSERT(mock.recorded_writes.size() == packets->chunks.size() + 1);
        for (size_t index = 1; index < mock.recorded_writes.size(); ++index) {
            const auto& chunk = mock.recorded_writes[index];
            TEST_ASSERT(chunk.size() == 64 && chunk[0] == 0xB8 && chunk[1] == index);
            for (size_t i = 0; i < 62; ++i) {
                const auto offset = (index - 1) * 62 + i;
                TEST_ASSERT(chunk[i + 2] == (offset < count ? positions[offset] : 0));
            }
        }
    }
    const std::vector<uint8_t> oversized(1441);
    TEST_ASSERT(!encode_digital_pattern({}));
    TEST_ASSERT(!encode_digital_pattern({oversized}));
}

void test_captured_generator_upload() {
    const auto packets = encode_digital_pattern({generator_upload_fixture::positions});
    TEST_ASSERT(packets);
    TEST_ASSERT(packets->length == generator_upload_fixture::length);
    TEST_ASSERT(packets->chunks.size() == generator_upload_fixture::chunks.size());
    for (size_t i = 0; i < packets->chunks.size(); ++i) {
        TEST_ASSERT(packets->chunks[i] == generator_upload_fixture::chunks[i]);
    }
}

void test_generator_nominal_timing() {
    const std::array<uint8_t, 40> positions{};
    const auto timing = calculate_digital_pattern_timing({positions}, 6000);
    TEST_ASSERT(timing);
    TEST_ASSERT(timing->position_us == 500 && timing->pattern_us == 20000);
    TEST_ASSERT(timing->position_rate_hz == 2000 && timing->pattern_rate_hz == 50);
    const auto slow = calculate_digital_pattern_timing({positions}, 0.01);
    TEST_ASSERT(slow && slow->position_us == 30'000'000);
    TEST_ASSERT(!calculate_digital_pattern_timing({positions}, 0));
    TEST_ASSERT(!calculate_digital_pattern_timing({}, 6000));
}

void test_generator_time_packets() {
    TEST_ASSERT((encode_generator_time(50, 8) == std::array<uint8_t, 6>{0xB9, 1, 0xB0, 4, 0, 0}));
    TEST_ASSERT((encode_generator_time(20, 8) == std::array<uint8_t, 6>{0xB9, 1, 0xE0, 1, 0, 0}));
    TEST_ASSERT((encode_generator_time(19, 3) == std::array<uint8_t, 6>{0xB9, 2, 213, 0, 0, 0}));
    TEST_ASSERT((encode_generator_time(19, 5) == std::array<uint8_t, 6>{0xB9, 2, 206, 0, 0, 0}));
    TEST_ASSERT((encode_generator_time(19, 8) == std::array<uint8_t, 6>{0xB9, 2, 195, 0, 0, 0}));
    TEST_ASSERT((encode_generator_time(1, 8) == std::array<uint8_t, 6>{0xB9, 2, 0, 0, 0, 0}));
    TEST_ASSERT(!encode_generator_time(-1, 8));
    TEST_ASSERT(!encode_generator_time(20, 4));
    TEST_ASSERT(!encode_generator_time(std::numeric_limits<double>::quiet_NaN(), 8));
    TEST_ASSERT(!encode_generator_time(std::numeric_limits<double>::max(), 8));
}

void test_generator_readback_packets() {
    using Reply = std::array<uint8_t, 64>;
    for (const size_t count : {1, 62, 63, 126, 127, 1440}) {
        const size_t first_count = std::min(count, size_t{62});
        std::vector<Reply> replies(1 + (count - first_count + 63) / 64);
        for (auto& reply : replies) reply.fill(0xEF);
        replies.front()[0] = static_cast<uint8_t>(count);
        replies.front()[1] = static_cast<uint8_t>(count >> 8);
        std::vector<uint8_t> expected;
        for (size_t i = 0; i < count; ++i) {
            const auto value = static_cast<uint8_t>(i);
            if (i < 62) replies.front()[i + 2] = value;
            else replies[1 + (i - 62) / 64][(i - 62) % 64] = value;
            expected.push_back(value);
        }
        TEST_ASSERT(decode_digital_pattern(replies) == expected);
        TEST_ASSERT(!decode_digital_pattern(std::span(replies).first(replies.size() - 1)));
        replies.emplace_back();
        TEST_ASSERT(!decode_digital_pattern(replies));
    }
    std::array<Reply, 1> bad{};
    TEST_ASSERT(!decode_digital_pattern(bad));
    bad[0][0] = 0xA1;
    bad[0][1] = 0x05;
    TEST_ASSERT(!decode_digital_pattern(bad));
}

void test_generator_command_encoders() {
    TEST_ASSERT((encode_generator_slot(0) == std::array<uint8_t, 2>{0xB7, 0x00}));
    TEST_ASSERT((encode_generator_slot(5) == std::array<uint8_t, 2>{0xB7, 0x05}));
    TEST_ASSERT((encode_generator_output(8, true) == std::array<uint8_t, 3>{0xBB, 8, 1}));
    TEST_ASSERT((encode_generator_output(8, false) == std::array<uint8_t, 3>{0xBB, 8, 0}));
    TEST_ASSERT((encode_generator_output(3, true) == std::array<uint8_t, 3>{0xBB, 3, 1}));
    TEST_ASSERT((encode_generator_io_program(true) == std::array<uint8_t, 2>{0xBC, 1}));
    TEST_ASSERT((encode_generator_io_program(false) == std::array<uint8_t, 2>{0xBC, 0}));
    TEST_ASSERT((encode_save_to_device() == std::array<uint8_t, 1>{0xEA}));
    TEST_ASSERT((encode_generator_readback_query() == std::array<uint8_t, 1>{0xBA}));
}

void test_generator_frequency_and_asymmetric_pattern() {
    // Frequency <-> Period
    const auto f1 = calculate_frequency_from_period(500.0, 40);
    TEST_ASSERT(f1.has_value());
    TEST_ASSERT(std::abs(*f1 - 50.0) < 1e-6);

    const auto step1 = calculate_step_us_from_frequency(50.0, 40);
    TEST_ASSERT(step1.has_value());
    TEST_ASSERT(std::abs(*step1 - 500.0) < 1e-6);

    // High frequency case: 1440 points, 1 us -> 694.44 Hz
    const auto f2 = calculate_frequency_from_period(1.0, 1440);
    TEST_ASSERT(f2.has_value());
    TEST_ASSERT(std::abs(*f2 - (1'000'000.0 / 1440.0)) < 1e-6);

    // Invalid parameters
    TEST_ASSERT(!calculate_frequency_from_period(0.0, 40));
    TEST_ASSERT(!calculate_frequency_from_period(-10.0, 40));
    TEST_ASSERT(!calculate_frequency_from_period(100.0, 0));
    TEST_ASSERT(!calculate_frequency_from_period(100.0, 1441));
    TEST_ASSERT(!calculate_step_us_from_frequency(0.0, 40));
    TEST_ASSERT(!calculate_step_us_from_frequency(-50.0, 40));
    TEST_ASSERT(!calculate_step_us_from_frequency(50.0, 0));
    TEST_ASSERT(!calculate_step_us_from_frequency(50.0, 1441));

    // Asymmetric pattern: 3 points with distinct bit masks
    const std::array<uint8_t, 3> asym_positions = {0x01, 0x02, 0x80}; // D0, D1, D7
    const auto packets = encode_digital_pattern({asym_positions});
    TEST_ASSERT(packets.has_value());
    TEST_ASSERT(packets->length == (std::array<uint8_t, 3>{0xBF, 3, 0}));
    TEST_ASSERT(packets->chunks.size() == 1);
    TEST_ASSERT(packets->chunks[0][0] == 0xB8);
    TEST_ASSERT(packets->chunks[0][1] == 1); // 1-based index
    TEST_ASSERT(packets->chunks[0][2] == 0x01);
    TEST_ASSERT(packets->chunks[0][3] == 0x02);
    TEST_ASSERT(packets->chunks[0][4] == 0x80);
    // Padding verification: remainder of 64-byte packet is zero
    for (size_t i = 5; i < 64; ++i) {
        TEST_ASSERT(packets->chunks[0][i] == 0);
    }

    // Decode roundtrip of asymmetric pattern
    std::array<std::array<uint8_t, 64>, 1> replies{};
    replies[0].fill(0);
    replies[0][0] = 3;
    replies[0][1] = 0;
    replies[0][2] = 0x01;
    replies[0][3] = 0x02;
    replies[0][4] = 0x80;
    const auto decoded = decode_digital_pattern(replies);
    TEST_ASSERT(decoded.has_value());
    TEST_ASSERT(decoded->size() == 3);
    TEST_ASSERT((*decoded)[0] == 0x01);
    TEST_ASSERT((*decoded)[1] == 0x02);
    TEST_ASSERT((*decoded)[2] == 0x80);
}

int main() {
    std::cout << "=== Hantek 1008C - Protocol Packets & Deinterleaving Tests ===\n";

    run_test("Basic Packet Encoders", test_packet_encoders);
    run_test("Digital pattern length, chunk indices and padding", test_digital_pattern_packets);
    run_test("Generator time packets match the capture and DLL arithmetic", test_generator_time_packets);
    run_test("Generator nominal timing matches the Scope RPM model", test_generator_nominal_timing);
    run_test("Generator upload matches the 300-position USB capture", test_captured_generator_upload);
    run_test("Generator BA readback length and continuation", test_generator_readback_packets);
    run_test("Generator command encoders (0xB7, 0xBB, 0xBC, 0xEA, 0xBA)", test_generator_command_encoders);
    run_test("Generator frequency and asymmetric pattern handling", test_generator_frequency_and_asymmetric_pattern);
    run_test("Channel Count and Odd Rounding Logic", test_channel_count_and_odd_rounding);
    run_test("Channel Open Mask Packet (0xAA)", test_channel_open_mask);
    run_test("Channel Voltage Ranges Packet (0xA2)", test_channel_voltage_ranges);
    run_test("Horizontal Trigger Position Big-Endian (0xAC)", test_h_trig_pos_big_endian);
    run_test("Poll Status and Bank Length Decoders", test_poll_and_bank_length_decoders);
    run_test("Roll and Scan Protocol Encoders & Decoders", test_roll_scan_packet_encoders_and_decoders);
    run_test("Triggered Mode Deinterleaving with Dummy Lane Stripping", test_deinterleave_triggered_with_dummy_lanes);
    run_test("Sparse triggered channels from physical CH2/CH4/CH8 capture", test_sparse_triggered_mask_and_samples);
    run_test("Single-channel Triggered chronological order by timebase", test_triggered_pair_order);
    run_test("Roll Mode Deinterleaving with Aux Word Stripping", test_deinterleave_roll_with_aux_word);
    run_test("Odd Roll channel counts preserve alignment and clock", []{ check_odd_continuous_rows(core::AcquisitionMode::Roll); });
    run_test("Odd Scan channel counts preserve alignment and clock", []{ check_odd_continuous_rows(core::AcquisitionMode::Scan); });
    run_test("Mock Transport Full Handshake Sequence", test_mock_transport_handshake_flow);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All Protocol & Transport tests passed successfully!\n";
    return 0;
}
