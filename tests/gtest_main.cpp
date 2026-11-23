#include <gtest/gtest.h>
#include <filesystem>
#include <cmath>
#include "hantek/core/amr_parser.hpp"
#include "hantek/core/amr_writer.hpp"
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"

using namespace hantek;

// 1. Testes de Parser e Serialização AMR
TEST(AmrCoreTest, ValidFileParsingAndProperties) {
    const char* path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    if (!std::filesystem::exists(path)) {
        GTEST_SKIP() << "Proprietary Hantek AMR file not present on this system (deferred in CI)";
    }
    auto res = core::AmrParser::parse_file(path);
    ASSERT_TRUE(res.has_value());
    EXPECT_EQ(res->channel_count, 1);
    EXPECT_EQ(res->points_per_channel, 1467u);
    EXPECT_EQ(res->channels.size(), 1u);
    EXPECT_EQ(res->channels[0].samples.size(), 1467u);
}

TEST(AmrCoreTest, SyntheticRoundTripAccuracy) {
    core::AmrDocument orig_doc{};
    orig_doc.format_type = core::AmrFormatType::StandardFloat;
    orig_doc.channel_count = 2;
    orig_doc.points_per_channel = 500;

    for (size_t ch = 0; ch < 2; ++ch) {
        core::AmrChannel channel{};
        channel.calibration.max_voltage = 12.0;
        channel.calibration.min_voltage = -12.0;
        channel.samples.resize(500);
        for (size_t i = 0; i < 500; ++i) {
            channel.samples[i] = static_cast<float>(std::sin(i * 0.1) * 5.0);
        }
        orig_doc.channels.push_back(channel);
    }

    auto bytes = core::AmrWriter::serialize(orig_doc);
    ASSERT_FALSE(bytes.empty());

    auto re_read = core::AmrParser::parse_bytes(bytes);
    ASSERT_TRUE(re_read.has_value());
    EXPECT_EQ(re_read->channel_count, orig_doc.channel_count);
    EXPECT_EQ(re_read->points_per_channel, orig_doc.points_per_channel);
    EXPECT_NEAR(re_read->channels[0].calibration.max_voltage, orig_doc.channels[0].calibration.max_voltage, 1e-6);
    EXPECT_NEAR(re_read->channels[0].samples[0], orig_doc.channels[0].samples[0], 1e-6f);
    EXPECT_NEAR(re_read->channels[0].samples[10], orig_doc.channels[0].samples[10], 1e-6f);
}

TEST(AmrCoreTest, RoundTripSerializationAccuracy) {
    const char* path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    if (!std::filesystem::exists(path)) {
        GTEST_SKIP() << "Proprietary Hantek AMR file not present on this system (deferred in CI)";
    }
    auto res = core::AmrParser::parse_file(path);
    ASSERT_TRUE(res.has_value());

    auto bytes = core::AmrWriter::serialize(*res);
    ASSERT_FALSE(bytes.empty());

    auto re_read = core::AmrParser::parse_bytes(bytes);
    ASSERT_TRUE(re_read.has_value());
    EXPECT_EQ(re_read->channel_count, res->channel_count);
    EXPECT_EQ(re_read->points_per_channel, res->points_per_channel);
    EXPECT_NEAR(re_read->channels[0].calibration.max_voltage, res->channels[0].calibration.max_voltage, 1e-6);
    EXPECT_NEAR(re_read->channels[0].samples[0], res->channels[0].samples[0], 1e-6f);
}

// 2. Testes de Protocolo USB e Desentrelaçamento
TEST(ProtocolTest, ChannelRoundingRules) {
    EXPECT_EQ(protocol::round_physical_channels(1), 1);
    EXPECT_EQ(protocol::round_physical_channels(2), 2);
    EXPECT_EQ(protocol::round_physical_channels(3), 4);
    EXPECT_EQ(protocol::round_physical_channels(5), 6);
    EXPECT_EQ(protocol::round_physical_channels(7), 8);
}

TEST(ProtocolTest, DummyLaneStripping) {
    std::vector<uint8_t> active_ch = {0, 1, 2}; // 3 canais -> hardware envia 4 pistas (slot 3 dummy)
    uint16_t words[] = {
        static_cast<uint16_t>(0xF000 | 100), // CH0
        static_cast<uint16_t>(0xA000 | 200), // CH1
        static_cast<uint16_t>(0x3000 | 300), // CH2
        static_cast<uint16_t>(0x5000 | 999)  // Dummy descartado
    };

    std::vector<uint8_t> raw_bytes(sizeof(words));
    std::memcpy(raw_bytes.data(), words, sizeof(words));

    std::array<std::vector<core::RawSample>, 8> out_channels;
    protocol::deinterleave_triggered_samples(raw_bytes, active_ch, out_channels);

    EXPECT_EQ(out_channels[0].size(), 1u);
    EXPECT_EQ(out_channels[0][0], 100);
    EXPECT_EQ(out_channels[1][0], 200);
    EXPECT_EQ(out_channels[2][0], 300);
    EXPECT_TRUE(out_channels[3].empty());
}

// 3. Testes de DSP e Medições
TEST(DspTest, DutyCycleAndPulseWidth) {
    std::vector<float> samples;
    for (int cycle = 0; cycle < 3; ++cycle) {
        for (int i = 0; i < 60; ++i) samples.push_back(5.0f);
        for (int i = 0; i < 40; ++i) samples.push_back(0.0f);
    }

    auto meas = dsp::SignalProcessor::measure_pulse(samples, 100'000.0);
    ASSERT_TRUE(meas.has_value());
    EXPECT_NEAR(meas->duty_cycle_percent, 60.0f, 1.5f);
}

TEST(DspTest, SoftwareTriggerRisingEdge) {
    std::vector<float> signal = {-1.0f, -0.5f, 0.2f, 1.0f, -0.2f};
    auto idx = dsp::SignalProcessor::find_trigger_point(signal, core::TriggerSlope::Rising, 0.0f);
    ASSERT_TRUE(idx.has_value());
    EXPECT_EQ(*idx, 2u);
}

// 4. Testes de Catálogo Automotivo
TEST(AutomotiveTest, PresetCatalogAndReferenceLoading) {
    const auto& presets = automotive::PresetDatabase::get_all_presets();
    EXPECT_GE(presets.size(), 10u);

    auto can = automotive::PresetDatabase::find_by_id("BUS_CAN_HIGH_LOW");
    ASSERT_TRUE(can.has_value());
    EXPECT_EQ(can->recommended_channels, 2);
}

// 5. Testes de UsbDevice com MockTransport
TEST(UsbDeviceMockTest, LifecycleAndSyncHandshake) {
    auto mock = std::make_unique<protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    mock_ptr->queue_response({0xB0});
    mock_ptr->queue_response({0xF3});
    mock_ptr->queue_response({0xA0});
    mock_ptr->queue_response({0xAA});
    mock_ptr->queue_response({0xA3});
    mock_ptr->queue_response({0xA2});
    mock_ptr->queue_response({0xF4});

    backends::UsbDevice dev(std::move(mock));
    EXPECT_FALSE(dev.is_connected());

    auto open_res = dev.open();
    EXPECT_TRUE(open_res.has_value());
    EXPECT_TRUE(dev.is_connected());

    dev.close();
    EXPECT_FALSE(dev.is_connected());
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
