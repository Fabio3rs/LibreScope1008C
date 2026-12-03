#include <gtest/gtest.h>
#include <cstdint>
#include <memory>
#include <vector>

#include "hantek/backends/usb_device.hpp"

using namespace hantek;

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

    ASSERT_TRUE(dev.open().has_value());
    EXPECT_TRUE(dev.is_connected());

    auto info_res = dev.get_device_info();
    ASSERT_TRUE(info_res.has_value());
    EXPECT_EQ(info_res->vid, 0x0783);
    EXPECT_EQ(info_res->pid, 0x5725);
    EXPECT_EQ(info_res->product, "1008C USB Automotive Oscilloscope");

    dev.close();
    ASSERT_GE(mock_ptr->recorded_writes.size(), 6U);
    EXPECT_EQ(mock_ptr->recorded_writes[0][0], 0xB0);
    EXPECT_EQ(mock_ptr->recorded_writes[1][0], 0xF3);
    EXPECT_EQ(mock_ptr->recorded_writes[2][0], 0xA0);
    EXPECT_EQ(mock_ptr->recorded_writes[3][0], 0xAA);
    EXPECT_EQ(mock_ptr->recorded_writes[4][0], 0xA3);
    EXPECT_EQ(mock_ptr->recorded_writes[5][0], 0xA2);

    EXPECT_FALSE(dev.is_connected());
}

TEST(UsbDeviceMockTest, DiagnosticsTemperatureAndArmVersion) {
    auto mock = std::make_unique<protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    mock_ptr->queue_response({0xB0});
    mock_ptr->queue_response({0xF3});
    mock_ptr->queue_response({0xA0});
    mock_ptr->queue_response({0xAA});
    mock_ptr->queue_response({0xA3});
    mock_ptr->queue_response({0xA2});

    mock_ptr->queue_response({0xE4});
    constexpr int TEMPERATURE_ADC_READINGS = 5;
    std::vector<uint8_t> temp_bytes;
    for (int i = 0; i < TEMPERATURE_ADC_READINGS; ++i) {
        temp_bytes.push_back(0xCC);
        temp_bytes.push_back(0x06);
    }
    mock_ptr->queue_response(temp_bytes);
    mock_ptr->queue_response({0x01, 0x09});
    mock_ptr->queue_response({0xE4, 0x06});
    mock_ptr->queue_response({0xF4});

    backends::UsbDevice dev(std::move(mock));
    ASSERT_TRUE(dev.open().has_value());

    auto temp_res = dev.read_temperature();
    ASSERT_TRUE(temp_res.has_value());
    EXPECT_GE(*temp_res, 15.0);
    EXPECT_LE(*temp_res, 30.0);

    auto arm_res = dev.read_arm_version();
    ASSERT_TRUE(arm_res.has_value());
    EXPECT_EQ(arm_res->major, 0x01);
    EXPECT_EQ(arm_res->minor, 0x09);

    auto cal_t_res = dev.read_cal_temperature();
    ASSERT_TRUE(cal_t_res.has_value());
    EXPECT_EQ(*cal_t_res, 0x06E4);

    dev.close();
}

TEST(UsbDeviceMockTest, ArmVersionRejectsMalformedReply) {
    for (const auto& reply : {std::vector<uint8_t>{1}, std::vector<uint8_t>{1, 9, 0}}) {
        auto mock = std::make_unique<protocol::MockTransport>();
        auto* transport = mock.get();
        const auto queue_startup = [&] {
            for (const uint8_t ack : {0xB0, 0xF3, 0xA0, 0xAA, 0xA3, 0xA2}) {
                transport->queue_response({ack});
            }
        };
        queue_startup();
        transport->queue_response(reply);

        backends::UsbDevice device(std::move(mock));
        ASSERT_TRUE(device.open().has_value());
        const auto version = device.read_arm_version();
        ASSERT_FALSE(version.has_value());
        EXPECT_EQ(version.error(), core::DeviceError::CommunicationFailed);
        EXPECT_EQ(transport->recorded_writes.back(), (std::vector<uint8_t>{0xE9}));
        const auto writes = transport->recorded_writes.size();
        EXPECT_FALSE(device.is_connected());
        const auto next = device.read_cal_temperature();
        ASSERT_FALSE(next.has_value());
        EXPECT_EQ(next.error(), core::DeviceError::InvalidState);
        EXPECT_EQ(transport->recorded_writes.size(), writes);

        device.close();
        queue_startup();
        transport->queue_response({1, 9});
        transport->queue_response({0xF4});
        ASSERT_TRUE(device.open().has_value());
        const auto recovered = device.read_arm_version();
        ASSERT_TRUE(recovered.has_value());
        EXPECT_EQ(recovered->major, 1);
        EXPECT_EQ(recovered->minor, 9);
        EXPECT_TRUE(device.is_connected());
        device.close();
        EXPECT_TRUE(transport->response_queue.empty());
    }
}
