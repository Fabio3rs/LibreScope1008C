#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "fixtures/pcap_batch47_fixture.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/protocol/capture_replay_transport.hpp"
#include "hantek/protocol/packets.hpp"

using namespace hantek;

namespace {

constexpr int REPLAY_PACKET_BYTES = 64;
constexpr int REPLAY_CHANNEL_SLOTS = 8;

void queue_standard_handshake(protocol::CaptureReplayTransport& transport, uint8_t ch_count = 2,
                              core::SampleRateCode rate = core::SampleRateCode::Rate_200kSa,
                              std::optional<uint8_t> expected_physical_channels = std::nullopt,
                              bool confirm_external_inputs = false) {
    transport.add_transaction(13, {0xB0}, {0xB0}, "Handshake Init");
    transport.add_transaction(21, {0xF3}, {0xF3}, "Watchdog Ping");
    if (confirm_external_inputs) {
        transport.add_transaction(0, {0xF6}, {0xF6}, "Confirm external inputs after reopen");
    }
    transport.add_transaction(65, {0xA0, expected_physical_channels.value_or(ch_count)},
                              {0xA0}, "Set Physical Channel Count");
    std::vector<uint8_t> open_mask = {0xAA};
    for (int i = 0; i < REPLAY_CHANNEL_SLOTS; ++i) {
        open_mask.push_back(i < ch_count ? 1 : 0);
    }
    transport.add_transaction(69, open_mask, {0xAA}, "Set Channel Open Mask");
    std::vector<uint8_t> ranges = {0xA2};
    for (int i = 0; i < REPLAY_CHANNEL_SLOTS; ++i) {
        ranges.push_back(static_cast<uint8_t>(core::VoltageRange::Range_20V));
    }
    transport.add_transaction(73, {0xA3, static_cast<uint8_t>(rate)}, {0xA3}, "Set Sample Rate");
    transport.add_transaction(93, ranges, {0xA2}, "Set Voltage Ranges");
}

void wait_for_worker_exit(backends::UsbDevice& dev) {
    constexpr auto WORKER_EXIT_TIMEOUT = std::chrono::seconds(2);
    const auto deadline = std::chrono::steady_clock::now() + WORKER_EXIT_TIMEOUT;
    while (dev.is_acquiring() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_FALSE(dev.is_acquiring());
}

void queue_calibration_identity(protocol::CaptureReplayTransport& replay) {
    for (uint8_t opcode : {0xB5, 0xB6, 0xF7, 0xF8, 0xFA}) {
        replay.add_transaction(0, {opcode}, std::vector<uint8_t>(opcode == 0xFA ? 56 : 64, 1));
    }
}

void queue_calibration_setup(protocol::CaptureReplayTransport& replay, bool ground) {
    queue_calibration_identity(replay);
    if (ground) {
        replay.add_transaction(0, {0xF5}, {0xF5});
    }
    replay.add_transaction(0, {0xA0, 8}, {0xA0});
    replay.add_transaction(0, {0xAA, 1, 1, 1, 1, 1, 1, 1, 1}, {0xAA});
    replay.add_transaction(0, {0xA3, 0x11}, {0xA3});
    replay.add_transaction(0, {0xC1, 0, 0}, {0xC1});
    replay.add_transaction(0, {0xAC, 1, 0xF4, 0, 9, 0xC5, 0, 9, 0xC5}, {0xAC});
}

void queue_calibration_capture(protocol::CaptureReplayTransport& replay, uint8_t range,
                               const std::array<uint16_t, 8>& codes) {
    replay.add_transaction(0, {0xF3}, {0xF3});
    replay.add_transaction(0, {0xA2, range, range, range, range, range, range, range, range}, {0xA2});
    replay.add_transaction(0, {0xA4, 1}, {0xA4});
    replay.add_transaction(0, {0xC0}, {0xC0});
    replay.add_transaction(0, {0xC2}, {0xC2});
    replay.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    for (uint8_t bank : {2, 3}) {
        std::vector<uint8_t> samples;
        for (int scan = 0; scan < 250; ++scan) {
            for (uint16_t code : codes) {
                code += scan % 2;
                samples.push_back(static_cast<uint8_t>(code));
                samples.push_back(static_cast<uint8_t>(code >> 8));
            }
        }
        replay.add_transaction(0, {0xC6, bank}, {0x0F, 0xA0});
        for (size_t offset = 0; offset < samples.size(); offset += 64) {
            const auto end = std::min(offset + 64, samples.size());
            replay.add_transaction(0, {0xA6, bank}, {samples.begin() + offset, samples.begin() + end});
        }
    }
}

void queue_calibration_restore(protocol::CaptureReplayTransport& replay, bool ground) {
    if (ground) {
        replay.add_transaction(0, {0xF6}, {0xF6});
    }
    replay.add_transaction(0, {0xA0, 2}, {0xA0});
    replay.add_transaction(0, {0xAA, 1, 1, 0, 0, 0, 0, 0, 0}, {0xAA});
    replay.add_transaction(0, {0xA3, 0x13}, {0xA3});
    replay.add_transaction(0, {0xA2, 3, 3, 3, 3, 3, 3, 3, 3}, {0xA2});
}

TEST(UsbReplayTest, ManualCalibrationMeasuresAllZerosAndUpdatesOnlySelectedGain) {
    const std::array<std::array<uint16_t, 8>, 3> zeros{{
        {1893, 1864, 1869, 1877, 1897, 1864, 1894, 1876},
        {1922, 1905, 1906, 1916, 1927, 1901, 1924, 1911},
        {1988, 1981, 1970, 1979, 1987, 1967, 1973, 1971}
    }};
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    queue_standard_handshake(*replay);
    queue_calibration_setup(*replay, true);
    for (uint8_t index = 0; index < zeros.size(); ++index) {
        queue_calibration_capture(*replay, index + 1, zeros[index]);
    }
    queue_calibration_restore(*replay, true);
    queue_calibration_setup(*replay, false);
    auto reference_codes = zeros[1];
    reference_codes[7] += 200;
    queue_calibration_capture(*replay, 2, reference_codes);
    queue_calibration_restore(*replay, false);
    replay->add_transaction(0, {0xF4}, {0xF4});
    const auto* trace = replay.get();
    backends::UsbDevice device(std::move(replay));
    ASSERT_TRUE(device.open());
    auto profile = device.calibrate_zero({});
    ASSERT_TRUE(profile) << trace->last_divergence_error();
    for (size_t range = 0; range < zeros.size(); ++range) {
        for (size_t channel = 0; channel < zeros[range].size(); ++channel) {
            EXPECT_EQ(profile->zero[range][channel], zeros[range][channel]);
            EXPECT_EQ(profile->gain[range][channel], 1);
        }
    }
    const auto amplitude = device.calibrate_amplitude(*profile, 7, core::VoltageRange::Range_2V5, 0.3125, {});
    ASSERT_TRUE(amplitude) << trace->last_divergence_error();
    EXPECT_NEAR(profile->gain[1][7], 0.3125 / (200.5 * 0.00125), 1e-6);
    EXPECT_EQ(profile->gain[1][6], 1);
    EXPECT_EQ(profile->gain[2][7], 1);
    device.close();
    EXPECT_TRUE(trace->complete());
}

TEST(UsbReplayTest, MultipointMeasuresFreshGroundAndBuildsBothPolarities) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    queue_standard_handshake(*replay);
    constexpr std::array<uint16_t, 8> ground{1980, 1980, 1980, 1980, 1980, 1980, 1980, 1980};
    queue_calibration_setup(*replay, true);
    for (const uint8_t range : {1, 2, 3}) {
        queue_calibration_capture(*replay, range, ground);
    }
    queue_calibration_restore(*replay, true);
    for (const uint16_t reference_code : {1780, 2180}) {
        queue_calibration_setup(*replay, true);
        queue_calibration_capture(*replay, 2, ground);
        queue_calibration_restore(*replay, true);
        auto signal = ground;
        signal[7] = reference_code;
        queue_calibration_setup(*replay, false);
        queue_calibration_capture(*replay, 2, signal);
        queue_calibration_restore(*replay, false);
    }
    replay->add_transaction(0, {0xF4}, {0xF4});
    const auto* trace = replay.get();
    backends::UsbDevice device(std::move(replay));
    ASSERT_TRUE(device.open());

    auto profile = device.calibrate_zero({});
    ASSERT_TRUE(profile) << trace->last_divergence_error();
    ASSERT_TRUE(device.calibrate_point(*profile, 7, core::VoltageRange::Range_2V5, -0.2, {}))
        << trace->last_divergence_error();
    EXPECT_FALSE(profile->curves[1][7].complete());
    ASSERT_TRUE(device.calibrate_point(*profile, 7, core::VoltageRange::Range_2V5, 0.4, {}))
        << trace->last_divergence_error();
    const auto& curve = profile->curves[1][7];
    ASSERT_TRUE(curve.complete());
    EXPECT_FLOAT_EQ(curve.points[0].counts, -199.5F);
    EXPECT_FLOAT_EQ(curve.points[2].counts, 200.5F);
    EXPECT_EQ(profile->curves[1][6].size, 0U);
    device.close();
    EXPECT_TRUE(trace->complete());
}

TEST(UsbReplayTest, ManualCalibrationRestoresHardwareOnInvalidWindow) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    queue_standard_handshake(*replay);
    queue_calibration_setup(*replay, true);
    queue_calibration_capture(*replay, 1, {2000, 2000, 2000, 2000, 2000, 2000, 2000, 0x1000});
    queue_calibration_restore(*replay, true);
    replay->add_transaction(0, {0xF4}, {0xF4});
    const auto* trace = replay.get();
    backends::UsbDevice device(std::move(replay));
    ASSERT_TRUE(device.open());
    const auto profile = device.calibrate_zero({});
    ASSERT_FALSE(profile);
    EXPECT_EQ(profile.error(), core::DeviceError::InvalidAdcData);
    EXPECT_TRUE(device.is_connected());
    device.close();
    EXPECT_TRUE(trace->complete()) << trace->last_divergence_error();
}

TEST(UsbReplayTest, ManualCalibrationReopenConfirmsExternalInputsAfterBadGroundExit) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    queue_standard_handshake(*replay);
    queue_calibration_setup(*replay, true);
    queue_calibration_capture(*replay, 1, {2000, 2000, 2000, 2000, 2000, 2000, 2000, 0x1000});
    replay->add_transaction(0, {0xF6}, {0xF5});
    queue_standard_handshake(*replay, 2, core::SampleRateCode::Rate_200kSa, std::nullopt, true);
    replay->add_transaction(0, {0xF4}, {0xF4});
    const auto* trace = replay.get();
    backends::UsbDevice device(std::move(replay));
    ASSERT_TRUE(device.open());
    const auto profile = device.calibrate_zero({});
    ASSERT_FALSE(profile);
    EXPECT_EQ(profile.error(), core::DeviceError::CommunicationFailed);
    EXPECT_FALSE(device.is_connected());
    device.close();
    ASSERT_TRUE(device.open()) << trace->last_divergence_error();
    device.close();
    EXPECT_TRUE(trace->complete()) << trace->last_divergence_error();
}

constexpr int DEFAULT_TRIGGER_OFFSET_BYTES = 2000;

void queue_ready_trigger(protocol::CaptureReplayTransport& tr, uint16_t offset = DEFAULT_TRIGGER_OFFSET_BYTES) {
    tr.add_transaction(0, {0xAC, static_cast<uint8_t>(offset >> 8), static_cast<uint8_t>(offset),
                          0, 0x27, 0x11, 0, 0x27, 0x11}, {0xAC});
    tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
    tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
    tr.add_transaction(26269, {0xA4, 1}, {0xA4});
    tr.add_transaction(26273, {0xC0}, {0xC0});
    tr.add_transaction(26285, {0xA5, 0x5A}, {0xA5, 2});
}

class ScanWarmupReplay : public protocol::CaptureReplayTransport {
public:
    size_t polls{};
    std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command, uint32_t timeout) override {
        if (!armed || command.front() == 0xC2) {
            if (armed && (!expect_ping || !pending.empty() || !polls)) {
                return std::unexpected(core::DeviceError::CommunicationFailed);
            }
            armed = false;
            auto result = CaptureReplayTransport::write_bulk(command, timeout);
            if (result && command.front() == 0xC0) {
                armed = true;
            }
            return result;
        }
        const std::vector<uint8_t> expected = expect_ping ? std::vector<uint8_t>{0xF3} :
                                                           std::vector<uint8_t>{0xA5, 0x5A};
        if (!pending.empty() || !std::ranges::equal(command, expected)) {
            return std::unexpected(core::DeviceError::CommunicationFailed);
        }
        pending = expect_ping ? std::vector<uint8_t>{0xF3} : std::vector<uint8_t>{0xA5, 0};
        expect_ping = !expect_ping;
        return {};
    }
    std::expected<size_t, core::DeviceError> read_bulk(std::span<uint8_t> buffer, uint32_t timeout) override {
        if (pending.empty()) {
            return CaptureReplayTransport::read_bulk(buffer, timeout);
        }
        if (pending.size() > buffer.size()) {
            return std::unexpected(core::DeviceError::BufferOverflow);
        }
        const size_t n = pending.size();
        if (pending.front() == 0xA5) {
            ++polls;
        }
        std::ranges::copy(pending, buffer.begin());
        pending.clear();
        return n;
    }
private:
    bool armed{}, expect_ping{true};
    std::vector<uint8_t> pending;
};

template<class Replay = protocol::CaptureReplayTransport>
class DelayedBankTransport : public Replay {
public:
    explicit DelayedBankTransport(uint8_t opcode = 0xA6) : delayed_opcode(opcode) {}
    const uint8_t delayed_opcode;
    std::promise<void> chunk_started;
    std::promise<void> release_chunk;

    std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command,
                                                     uint32_t timeout) override {
        auto result = Replay::write_bulk(command, timeout);
        if (result && command[0] == delayed_opcode && !std::exchange(delayed, true)) {
            chunk_started.set_value();
            constexpr auto TEST_BANK_RELEASE_TIMEOUT = std::chrono::seconds(2);
            if (release_chunk.get_future().wait_for(TEST_BANK_RELEASE_TIMEOUT) !=
                std::future_status::ready) {
                return std::unexpected(core::DeviceError::Timeout);
            }
        }
        return result;
    }
private:
    bool delayed{};
};

class RangeTimingReplay : public protocol::CaptureReplayTransport {
public:
    std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command,
                                                     uint32_t timeout) override {
        waiting_for_range_ack_ = command.front() == 0xA2;
        if (waiting_for_range_ack_) {
            constexpr auto RANGE_COMMAND_WRITE_DELAY = std::chrono::milliseconds(3);
            std::this_thread::sleep_for(RANGE_COMMAND_WRITE_DELAY);
        }
        return CaptureReplayTransport::write_bulk(command, timeout);
    }

    std::expected<size_t, core::DeviceError> read_bulk(std::span<uint8_t> buffer,
                                                      uint32_t timeout) override {
        if (std::exchange(waiting_for_range_ack_, false)) {
            constexpr auto RANGE_ACK_READ_DELAY = std::chrono::milliseconds(11);
            std::this_thread::sleep_for(RANGE_ACK_READ_DELAY);
        }
        return CaptureReplayTransport::read_bulk(buffer, timeout);
    }
private:
    bool waiting_for_range_ack_{false};
};

} // namespace

TEST(UsbReplayTest, StrictHandshakeAndConfig) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();
    queue_standard_handshake(*tr_ptr, 2);

    tr_ptr->add_transaction(0, {0xF4}, {0xF4}, "Session shutdown");
    backends::UsbDevice dev(std::move(replay));
    EXPECT_FALSE(dev.is_connected());

    auto open_res = dev.open();
    ASSERT_TRUE(open_res.has_value()) << tr_ptr->last_divergence_error();
    EXPECT_TRUE(dev.is_connected());
    EXPECT_EQ(tr_ptr->current_tx_index(), 6U);
    EXPECT_TRUE(tr_ptr->last_divergence_error().empty());

    dev.close();
    EXPECT_TRUE(tr_ptr->complete());
    EXPECT_FALSE(dev.is_connected());
}

TEST(UsbReplayTest, TemperatureAndVersionReplay) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();
    tr_ptr->add_transaction(0, {0xb0}, {0xb0});
    tr_ptr->add_transaction(0, {0xf3}, {0xf3});
    tr_ptr->add_transaction(1845, {0xE9}, {0x01, 0x09}, "Get ARM Version");
    tr_ptr->add_transaction(45, {0xE5}, {0xE4, 0x06}, "Get Cal Temperature");
    tr_ptr->add_transaction(1801, {0xE4, 0x01}, {0xE4}, "Start Temp Conversion");
    tr_ptr->add_transaction(1805, {0xE6, 0x01}, {0xD3, 0x06, 0xCF, 0x06, 0xCD, 0x06, 0xCD, 0x06, 0xCE, 0x06}, "Read Temp Words");

    tr_ptr->add_transaction(0, {0xb5}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 1));
    tr_ptr->add_transaction(0, {0xb6}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 2));
    tr_ptr->add_transaction(0, {0xf7}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 3));
    tr_ptr->add_transaction(0, {0xf8}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 4));
    tr_ptr->add_transaction(0, {0xfa}, std::vector<uint8_t>(56, 5));

    tr_ptr->add_transaction(0, {0xF4}, {0xF4}, "Session shutdown");
    backends::UsbDevice dev(std::move(replay));
    ASSERT_TRUE(dev.open_for_diagnostics().has_value());

    EXPECT_TRUE(dev.get_device_info()->firmware_version.empty());
    EXPECT_TRUE(dev.get_device_info()->serial_number.empty());
    auto arm_res = dev.read_arm_version();
    ASSERT_TRUE(arm_res.has_value());
    EXPECT_EQ(arm_res->major, 0x01);
    EXPECT_EQ(arm_res->minor, 0x09);
    EXPECT_EQ(dev.get_device_info()->firmware_version, "1.9");

    auto cal_t_res = dev.read_cal_temperature();
    ASSERT_TRUE(cal_t_res.has_value());
    EXPECT_EQ(*cal_t_res, 0x06E4);

    auto now_t_res = dev.read_temperature();
    ASSERT_TRUE(now_t_res.has_value());
    EXPECT_GE(*now_t_res, 17.0);
    EXPECT_LE(*now_t_res, 21.0);

    const auto tables = dev.read_factory_calibration();
    ASSERT_TRUE(tables.has_value());
    const auto offsets = std::span(tables->offset_bytes);
    const auto amplitude = std::span(tables->amplitude_bytes);
    EXPECT_EQ(std::ranges::count(offsets.first<64>(), 1), 64);
    EXPECT_EQ(std::ranges::count(offsets.last<64>(), 2), 64);
    EXPECT_EQ(std::ranges::count(amplitude.first<64>(), 3), 64);
    EXPECT_EQ(std::ranges::count((amplitude.subspan<64, 64>()), 4), 64);
    EXPECT_EQ(std::ranges::count(amplitude.last<56>(), 5), 56);

    dev.close();
    EXPECT_TRUE(tr_ptr->complete());
}

TEST(UsbReplayTest, ShortFactoryCalibrationReply) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& transport = *replay;
    queue_standard_handshake(transport, 2);
    transport.add_transaction(0, {0xb5}, std::vector<uint8_t>(REPLAY_PACKET_BYTES));
    transport.add_transaction(0, {0xb6}, std::vector<uint8_t>(62));
    backends::UsbDevice device(std::move(replay));
    ASSERT_TRUE(device.open().has_value());
    const auto result = device.read_factory_calibration();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), core::DeviceError::CommunicationFailed);
    EXPECT_FALSE(device.is_connected());
    device.close();
    EXPECT_TRUE(transport.complete());
}

TEST(UsbReplayTest, Batch47TriggeredWaveformReplay) {
    constexpr auto PENDING_TRIGGER_REPLY_DELAY = std::chrono::milliseconds(35);
    constexpr int CAPTURE_CHANNEL_COUNT = 8;
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();

    tr_ptr->add_transaction(13, {0xB0}, {0xB0});
    tr_ptr->add_transaction(21, {0xF3}, {0xF3});
    tr_ptr->add_transaction(65, {0xA0, 0x08}, {0xA0});
    std::vector<uint8_t> open_mask = {0xAA, 1, 1, 1, 1, 1, 1, 1, 1};
    tr_ptr->add_transaction(69, open_mask, {0xAA});
    std::vector<uint8_t> ranges = {0xA2, 3, 3, 3, 3, 3, 3, 3, 3};
    tr_ptr->add_transaction(73, {0xA3, 0x11}, {0xA3});
    tr_ptr->add_transaction(93, ranges, {0xA2});

    tr_ptr->add_transaction(22933, {0xAC, 1, 0xF4, 0, 9, 0xC5, 0, 9, 0xC5}, {0xAC});
    tr_ptr->add_transaction(77, {0xC1, 0, 0}, {0xC1});
    tr_ptr->add_transaction(0, {0xAB, 7, 0xD8}, {0xAB});
    tr_ptr->add_transaction(26269, {0xA4, 0x01}, {0xA4});
    tr_ptr->add_transaction(26273, {0xC0}, {0xC0});
    tr_ptr->add_transaction({.reference_frame = 26277, .expected_tx = {0xA5, 0x5A},
        .response_rx = {0xA5, 0x00}, .description = "Pending trigger",
        .response_delay = PENDING_TRIGGER_REPLY_DELAY});
    tr_ptr->add_transaction(26281, {0xF3}, {0xF3});
    tr_ptr->add_transaction(26285, {0xA5, 0x5A}, {0xA5, 0x02});

    const auto queue_captured_bank = [&](uint8_t bank, uint32_t first_frame, std::span<const uint8_t> bytes) {
        constexpr uint32_t CAPTURE_PACKET_FRAME_STRIDE = 4;
        uint32_t frame = first_frame;
        for (size_t offset = 0; offset < bytes.size(); offset += REPLAY_PACKET_BYTES) {
            std::vector<uint8_t> chunk(REPLAY_PACKET_BYTES, 0);
            const auto copy_len = std::min(bytes.size() - offset, static_cast<size_t>(REPLAY_PACKET_BYTES));
            std::ranges::copy(bytes.subspan(offset, copy_len), chunk.begin());
            tr_ptr->add_transaction(frame, {0xA6, bank}, std::move(chunk));
            frame += CAPTURE_PACKET_FRAME_STRIDE;
        }
    };
    tr_ptr->add_transaction(26289, {0xC6, 0x02}, {0x0F, 0xA0});
    queue_captured_bank(0x02, 26293, test::kBatch47Bank2);
    tr_ptr->add_transaction(26545, {0xC6, 0x03}, {0x0F, 0xA0});
    queue_captured_bank(0x03, 26549, test::kBatch47Bank3);

    tr_ptr->add_transaction(0, {0xF4}, {0xF4}, "Session shutdown");
    backends::UsbDevice dev(std::move(replay));

    for (uint8_t c = 0; c < CAPTURE_CHANNEL_COUNT; ++c) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        (void)dev.configure_channel(c, cfg);
    }
    (void)dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa);
    ASSERT_TRUE(dev.configure_trigger({.level_volts = -0.4F}).has_value());
    ASSERT_TRUE(dev.open().has_value());

    std::mutex mtx;
    std::condition_variable cv;
    core::SampleBatch received_batch{};
    bool batch_received = false;

    dev.set_data_callback([&](const core::SampleBatch &b) {
        std::scoped_lock lock(mtx);
        if (!batch_received) {
            (void)dev.stop_acquisition();
            received_batch = b;
            batch_received = true;
            cv.notify_one();
        }
    });

    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());

    {
        std::unique_lock<std::mutex> lock(mtx);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(2), [&] { return batch_received; }));
    }

    (void)dev.stop_acquisition();
    dev.close();

    EXPECT_TRUE(tr_ptr->complete());
    ASSERT_FALSE(received_batch.raw_channels[0].empty());
    EXPECT_EQ(received_batch.raw_channels[0].front(), 0x07d7);
    EXPECT_TRUE(received_batch.trailing_adc_words.empty());
    EXPECT_TRUE(received_batch.host_arrival_ns.has_value());
    EXPECT_FALSE(received_batch.host_timestamp_ns.has_value());
    EXPECT_EQ(received_batch.time_quality, core::TimeQuality::HardwareClock);
    for (int c = 0; c < CAPTURE_CHANNEL_COUNT; ++c) {
        ASSERT_EQ(received_batch.channels[c].size(), 500U);
        ASSERT_EQ(received_batch.raw_channels[c].size(), 500U);
        const auto& transform = received_batch.transforms[c];
        EXPECT_EQ(transform.v_per_lsb, static_cast<float>(core::volts_per_lsb(core::VoltageRange::Range_20V)));
        EXPECT_EQ(received_batch.channels[c].front(),
                  transform.raw_to_physical(received_batch.raw_channels[c].front()));
    }

    EXPECT_EQ(received_batch.sample_rate_hz, 100'000.0);
    const auto& ch1 = received_batch.channels[0];
    auto [min_it, max_it] = std::ranges::minmax_element(ch1);
    EXPECT_GT(*max_it - *min_it, 1.0F);

    float threshold = (*min_it + *max_it) * 0.5F;
    std::vector<size_t> rising_edges;
    for (size_t i = 1; i < ch1.size(); ++i) {
        if (ch1[i - 1] < threshold && ch1[i] >= threshold) {
            rising_edges.push_back(i);
        }
    }
    ASSERT_GE(rising_edges.size(), 4U);
    for (size_t e = 1; e < rising_edges.size(); ++e) {
        size_t period_samples = rising_edges[e] - rising_edges[e - 1];
        EXPECT_GE(period_samples, 98U);
        EXPECT_LE(period_samples, 102U);
        const double frequency = received_batch.sample_rate_hz / period_samples;
        EXPECT_GE(frequency, 980.0);
        EXPECT_LE(frequency, 1021.0);
    }

    for (int c = 1; c < CAPTURE_CHANNEL_COUNT; ++c) {
        const auto& ch = received_batch.channels[c];
        auto [mn, mx] = std::ranges::minmax_element(ch);
        EXPECT_LT(*mx - *mn, 0.2F);
    }
}

TEST(UsbReplayTest, SimulatedErrors) {
    {
        auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
        replay->set_simulate_timeout(true);
        backends::UsbDevice dev(std::move(replay));
        auto res = dev.open();
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), core::DeviceError::Timeout);
    }
    {
        auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
        replay->set_simulate_disconnect(true);
        backends::UsbDevice dev(std::move(replay));
        auto res = dev.open();
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error(), core::DeviceError::DeviceNotFound);
    }
}

TEST(UsbReplayTest, StrictTxDivergenceDetection) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    replay->add_transaction(1, {0xA0}, {0xA0});
    backends::UsbDevice dev(std::move(replay));
    auto res = dev.open();
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), core::DeviceError::CommunicationFailed);
}

TEST(UsbReplayTest, ContinuousModes) {
    for (const auto& [mode, oversize] : {std::pair{core::AcquisitionMode::Roll, false},
                                        std::pair{core::AcquisitionMode::Scan, false},
                                        std::pair{core::AcquisitionMode::Scan, true}}) {
        const bool scan = mode == core::AcquisitionMode::Scan;
        std::unique_ptr<protocol::CaptureReplayTransport> replay =
            scan ? std::make_unique<ScanWarmupReplay>() : std::make_unique<protocol::CaptureReplayTransport>();
        auto& tr = *replay;
        queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
        if (scan) {
            tr.add_transaction(0, {0xAC, 0, 0, 0, 0, 1, 0, 0, 1}, {0xAC});
        }
        tr.add_transaction(0, {0xF3}, {0xF3});
        tr.add_transaction(0, {0xA4, static_cast<uint8_t>(scan ? 1 : 2)}, {0xA4});
        if (scan) {
            tr.add_transaction(0, {0xE4, 1}, {0xE4});
            tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(10));
        }
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xC2}, {0xC2});
        auto poll = [&](uint16_t avail, std::vector<uint8_t> data, bool startup = true) {
            tr.add_transaction(0, {0xF3}, {0xF3});
            if (scan && startup) {
                tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
            }
            tr.add_transaction(0, {static_cast<uint8_t>(scan ? 0xC9 : 0xC7)},
                               {static_cast<uint8_t>(avail >> 8), static_cast<uint8_t>(avail)});
            if (!avail) {
                return;
            }
            data.resize(REPLAY_PACKET_BYTES, 0xEE);
            tr.add_transaction(0, {static_cast<uint8_t>(scan ? 0xCA : 0xC8)}, std::move(data));
        };
        if (scan) {
            poll(0, {});
        }
        if (scan && !oversize) {
            poll(2992, {});
        }
        poll(2, {0x23, 0x01});
        if (scan) {
            poll(6, {0x56, 0x04, 0x89, 0x07, 0xBC, 0x0A});
        } else {
            poll(10,
                 {0x56, 0x04, 0xFF, 0x06, 0x89, 0x07, 0xBC, 0x0A, 0xFF, 0x06});
        }
        if (oversize) {
            poll(96, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 1), false);
            std::vector<uint8_t> tail(REPLAY_PACKET_BYTES, 0xEE);
            std::fill_n(tail.begin(), 32, 2);
            tr.add_transaction(0, {0xCA}, std::move(tail));
            tr.add_transaction(0, {0xF3}, {0xF3});
            tr.add_transaction(0, {0xA4, 1}, {0xA4});
            tr.add_transaction(0, {0xE4, 1}, {0xE4});
            tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(10));
            tr.add_transaction(0, {0xC0}, {0xC0});
            tr.add_transaction(0, {0xC2}, {0xC2});
            poll(4, {0x23, 0x01, 0x56, 0x04});
        }
        tr.add_transaction(0, {0xF4}, {0xF4});
        backends::UsbDevice dev(std::move(replay));
        core::SampleBatch received;
        core::SampleBatch second;
        unsigned callbacks = 0;
        dev.set_data_callback([&](const auto& b){
            ++callbacks;
            if (callbacks == 1) {
                received = b;
            } else {
                second = b;
            }
            if (!oversize || callbacks == 2) {
                (void)dev.stop_acquisition();
            }
        });
        ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
        ASSERT_TRUE(dev.open().has_value());
        ASSERT_TRUE(dev.start_acquisition(mode).has_value());
        constexpr auto STREAM_COMPLETION_TIMEOUT = std::chrono::seconds(5);
        constexpr auto STREAM_COMPLETION_POLL_INTERVAL = std::chrono::milliseconds(2);
        const auto deadline = std::chrono::steady_clock::now() + STREAM_COMPLETION_TIMEOUT;
        while (dev.is_acquiring() &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(STREAM_COMPLETION_POLL_INTERVAL);
        }
        EXPECT_FALSE(dev.is_acquiring());
        auto stopped = dev.stop_acquisition();
        ASSERT_TRUE(stopped.has_value()) << tr.last_divergence_error();
        EXPECT_EQ(callbacks, (oversize ? 2U : 1U));
        EXPECT_EQ(received.time_quality, core::TimeQuality::HostMonotonic);
        EXPECT_TRUE(received.host_arrival_ns.has_value());
        EXPECT_FALSE(received.host_timestamp_ns.has_value());
        if (oversize) {
            std::vector<core::RawSample> expected(16, 0x101);
            expected.resize(24, 0x202);
            EXPECT_EQ(second.sequence_id, 1U);
            EXPECT_EQ(second.raw_channels[0], expected);
            EXPECT_EQ(second.raw_channels[1], expected);
            EXPECT_EQ(second.time_quality, core::TimeQuality::HostMonotonic);
            EXPECT_TRUE(second.host_arrival_ns.has_value());
            EXPECT_FALSE(second.host_timestamp_ns.has_value());
        }
        EXPECT_EQ(dev.first_nonzero_scan_count(),
                  (scan ? (oversize ? 2U : 2992U) : 0U));
        EXPECT_EQ(dev.last_oversize_scan_count(), (oversize ? 96U
                                                   : scan   ? 2992U
                                                            : 0U));
        EXPECT_EQ(received.raw_channels[0], (std::vector<core::RawSample>{0x123, 0x789}));
        EXPECT_EQ(received.raw_channels[1], (std::vector<core::RawSample>{0x456, 0xABC}));
        const double expected_rate = scan ? 800.0 / 2 : 802.0 / 3;
        EXPECT_LE(std::abs(received.sample_rate_hz - expected_rate),
                  std::numeric_limits<double>::epsilon() * expected_rate);
        const bool quarantined = scan && !oversize;
        EXPECT_EQ(received.sequence_id, (quarantined ? 1U : 0U));
        EXPECT_EQ(dev.discarded_since(0), quarantined);
        EXPECT_FALSE(dev.discarded_since(1));
        EXPECT_EQ(dev.quarantined_scan_packets(),
                  (scan && !oversize ? 1U : 0U));
        EXPECT_EQ(dev.unpublished_stream_bytes(), 0U);
        if (oversize) {
            dev.set_data_callback([&](const auto&) {
                ++callbacks;
                (void)dev.stop_acquisition();
            });
            ASSERT_TRUE(dev.start_acquisition(mode).has_value());
            const auto restart_deadline = std::chrono::steady_clock::now() + STREAM_COMPLETION_TIMEOUT;
            while (dev.is_acquiring() &&
                   std::chrono::steady_clock::now() < restart_deadline) {
                std::this_thread::sleep_for(STREAM_COMPLETION_POLL_INTERVAL);
            }
            EXPECT_FALSE(dev.is_acquiring());
            EXPECT_TRUE(dev.stop_acquisition().has_value());
            EXPECT_EQ(callbacks, 3U);
            EXPECT_EQ(dev.first_nonzero_scan_count(), 4U);
            EXPECT_EQ(dev.last_oversize_scan_count(), 0U);
        }
        dev.close();
        EXPECT_TRUE(tr.complete());
    }
}

TEST(UsbReplayTest, RollUnpublishedPartialRowOnError) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, 3, core::SampleRateCode::Rate_2kSa);
    tr.add_transaction(0, {0xA0, 4}, {0xA0});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 2}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xC7}, {0, 2});
    tr.add_transaction(0, {0xC8}, std::vector<uint8_t>(REPLAY_PACKET_BYTES));
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xC7}, {0});
    backends::UsbDevice dev(std::move(replay));
    ASSERT_TRUE(dev.configure_channel(2, {.enabled = true}).has_value());
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_2kSa).has_value());
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Roll).has_value());
    wait_for_worker_exit(dev);
    auto result = dev.stop_acquisition();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), core::DeviceError::CommunicationFailed);
    EXPECT_EQ(dev.unpublished_stream_bytes(), 2U);
    dev.close();
    EXPECT_TRUE(tr.complete());
}

namespace {

void check_rows_before_failed_drain(core::AcquisitionMode mode) {
    constexpr int SCAN_TEMPERATURE_REPLY_BYTES = 10;
    constexpr int ANNOUNCED_STREAM_BYTES = 128;
    constexpr int SHORT_SECOND_DRAIN_BYTES = 32;
    const bool scan = mode == core::AcquisitionMode::Scan;
    std::unique_ptr<protocol::CaptureReplayTransport> replay =
        scan ? std::make_unique<ScanWarmupReplay>() : std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    if (scan) {
        tr.add_transaction(0, {0xAC, 0, 0, 0, 0, 1, 0, 0, 1}, {0xAC});
    }
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, uint8_t(scan ? 1 : 2)}, {0xA4});
    if (scan) {
        tr.add_transaction(0, {0xE4, 1}, {0xE4});
        tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(SCAN_TEMPERATURE_REPLY_BYTES));
    }
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    if (scan) {
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 1});
    }
    tr.add_transaction(0, {uint8_t(scan ? 0xC9 : 0xC7)}, {0, ANNOUNCED_STREAM_BYTES});
    const uint8_t drain = scan ? 0xCA : 0xC8;
    tr.add_transaction(0, {drain}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 1));
    tr.add_transaction(0, {drain}, std::vector<uint8_t>(SHORT_SECOND_DRAIN_BYTES, 2));
    backends::UsbDevice dev(std::move(replay));
    core::SampleBatch last;
    dev.set_data_callback([&](const auto& b){ last = b; });
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.start_acquisition(mode).has_value());
    wait_for_worker_exit(dev);
    auto stopped = dev.stop_acquisition();
    ASSERT_FALSE(stopped.has_value());
    EXPECT_EQ(stopped.error(), core::DeviceError::CommunicationFailed);
    const std::vector<core::RawSample> expected(scan ? 16 : 10, 0x101);
    EXPECT_EQ(last.raw_channels[0], expected);
    EXPECT_EQ(last.raw_channels[1], expected);
    EXPECT_EQ(dev.unpublished_stream_bytes(), (scan ? 0U : 4U));
    const auto failed = dev.failed_usb_exchange();
    ASSERT_TRUE(failed.has_value());
    EXPECT_EQ(failed->opcode, drain);
    EXPECT_TRUE(failed->inbound);
    dev.close();
    EXPECT_TRUE(tr.complete());
}

} // namespace

TEST(UsbReplayTest, PreservesRowsBeforeFailedDrain) {
    check_rows_before_failed_drain(core::AcquisitionMode::Roll);
    check_rows_before_failed_drain(core::AcquisitionMode::Scan);
}

TEST(UsbReplayTest, ReportsRollQueryWriteTimeout) {
    class QueryWriteTimeout final : public protocol::CaptureReplayTransport {
    public:
        std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command,
                                                         uint32_t timeout) override {
            if (!command.empty() && command.front() == 0xC7) {
                return std::unexpected(core::DeviceError::Timeout);
            }
            return CaptureReplayTransport::write_bulk(command, timeout);
        }
    };
    auto replay = std::make_unique<QueryWriteTimeout>();
    auto& tr = *replay;
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 2}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    backends::UsbDevice dev(std::move(replay));
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Roll).has_value());
    wait_for_worker_exit(dev);
    const auto stopped = dev.stop_acquisition();
    ASSERT_FALSE(stopped.has_value());
    EXPECT_EQ(stopped.error(), core::DeviceError::Timeout);
    const auto failed = dev.failed_usb_exchange();
    ASSERT_TRUE(failed.has_value());
    EXPECT_EQ(failed->opcode, 0xC7);
    EXPECT_FALSE(failed->inbound);
    dev.close();
    EXPECT_TRUE(tr.complete());
}

namespace {

void queue_sequential_triggered_banks(protocol::CaptureReplayTransport& tr, uint8_t padding) {
    constexpr int WORDS_PER_BANK = 2000;
    constexpr int BYTES_PER_WORD = 2;
    constexpr int WORDS_PER_PACKET = REPLAY_PACKET_BYTES / BYTES_PER_WORD;
    constexpr int FIRST_BANK = 2;
    for (uint8_t bank : {FIRST_BANK, 3}) {
        tr.add_transaction(0, {0xC6, bank}, {0x0F, 0xA0});
        for (size_t off = 0; off < WORDS_PER_BANK; off += WORDS_PER_PACKET) {
            std::vector<uint8_t> chunk(REPLAY_PACKET_BYTES, padding);
            for (size_t j = 0; j < WORDS_PER_PACKET && off + j < WORDS_PER_BANK; ++j) {
                const size_t word = (bank - FIRST_BANK) * WORDS_PER_BANK + off + j;
                chunk[BYTES_PER_WORD * j] = static_cast<uint8_t>(word);
                chunk[BYTES_PER_WORD * j + 1] = static_cast<uint8_t>(word >> 8);
            }
            tr.add_transaction(0, {0xA6, bank}, std::move(chunk));
        }
    }
}

void check_six_lane_partial_final_scan(uint8_t count, backends::UsbDevice::Samples samples) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    constexpr uint8_t PHYSICAL_SCAN_WIDTH = 6;
    constexpr int HORIZONTAL_TRIGGER_OFFSET_BYTES = 666;
    queue_standard_handshake(tr, count, core::SampleRateCode::Rate_200kSa, PHYSICAL_SCAN_WIDTH);
    queue_ready_trigger(tr, HORIZONTAL_TRIGGER_OFFSET_BYTES);
    queue_sequential_triggered_banks(tr, 0xEE);
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay), samples);
    for (uint8_t ch = 0; ch < count; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        ASSERT_TRUE(dev.configure_channel(ch, cfg).has_value());
    }
    core::SampleBatch received;
    dev.set_data_callback([&](const auto& batch){
        received = batch;
        (void)dev.stop_acquisition();
    });
    if (samples == backends::UsbDevice::Samples::RawOnly) {
        ASSERT_TRUE(dev.open_for_diagnostics().has_value());
        EXPECT_EQ(tr.current_tx_index(), 2U);
    } else {
        ASSERT_TRUE(dev.open().has_value());
        EXPECT_EQ(tr.current_tx_index(), 6U);
    }
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    wait_for_worker_exit(dev);
    EXPECT_TRUE(dev.stop_acquisition().has_value());
    dev.close();
    EXPECT_TRUE(tr.complete());
    for (uint8_t ch = 0; ch < count; ++ch) {
        const auto last = 663 * 6 + ch;
        if (samples == backends::UsbDevice::Samples::RawOnly) {
            ASSERT_EQ(received.raw_channels[ch].size(), 664U);
            EXPECT_TRUE(received.channels[ch].empty());
            for (size_t row = 0; row < 664; ++row) {
                EXPECT_EQ(received.raw_channels[ch][row], row * 6 + ch);
            }
        } else {
            ASSERT_EQ(received.channels[ch].size(), 664U);
            EXPECT_TRUE(received.raw_channels[ch].empty());
            EXPECT_LT(
                std::abs(received.channels[ch].back() - (last - 2048) * 0.01F),
                1e-5F);
        }
    }
    const std::vector<core::RawSample> tail{3996, 3997, 3998, 3999};
    EXPECT_EQ(received.trailing_adc_words, tail);
    EXPECT_EQ(received.physical_scan_width, 6U);
}

void check_final_scans(core::SampleRateCode rate, uint8_t lanes, size_t rows) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, lanes, rate);
    const auto position = protocol::triggered_position(rate, lanes, 50);
    tr.add_transaction(0, std::vector<uint8_t>(position.begin(), position.end()), {0xAC});
    tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
    tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
    tr.add_transaction(0, {0xA4, 1}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    queue_sequential_triggered_banks(tr, 0);
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay), backends::UsbDevice::Samples::RawOnly);
    for (uint8_t ch = 0; ch < lanes; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        ASSERT_TRUE(dev.configure_channel(ch, cfg).has_value());
    }
    core::SampleBatch received;
    dev.set_data_callback([&](const auto& batch){
        received = batch;
        (void)dev.stop_acquisition();
    });
    ASSERT_TRUE(dev.configure_sample_rate(rate).has_value());
    ASSERT_TRUE(dev.open_for_diagnostics().has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    wait_for_worker_exit(dev);
    EXPECT_TRUE(dev.stop_acquisition().has_value());
    dev.close();
    EXPECT_TRUE(tr.complete());
    for (uint8_t ch = 0; ch < lanes; ++ch) {
        ASSERT_EQ(received.raw_channels[ch].size(), rows);
        EXPECT_EQ(received.raw_channels[ch].back(), (rows - 1) * lanes + ch);
    }
    EXPECT_TRUE(received.trailing_adc_words.empty());
    EXPECT_EQ(received.physical_scan_width, 0U);
}

} // namespace

TEST(UsbReplayTest, SixLanePartialFinalScan) {
    for (uint8_t count : {5, 6}) {
        check_six_lane_partial_final_scan(count, backends::UsbDevice::Samples::RawOnly);
        check_six_lane_partial_final_scan(count, backends::UsbDevice::Samples::VoltsOnly);
    }
}

TEST(UsbReplayTest, StaleFinalScans) {
    using R = core::SampleRateCode;
    check_final_scans(R::Rate_800kSa, 8, 500);
    check_final_scans(R::Rate_400kSa, 8, 498);
    check_final_scans(R::Rate_200kSa, 8, 498);
    check_final_scans(R::Rate_80kSa, 8, 500);
    check_final_scans(R::Rate_2kSa, 8, 500);
    check_final_scans(R::Rate_200kSa, 4, 999);
    check_final_scans(R::Rate_400kSa, 2, 2000);
}

TEST(UsbReplayTest, TriggerConfigurationDeltas) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    const std::array<core::TriggerConfig, 7> configs{
        {{},
         {.slope = core::TriggerSlope::Falling},
         {.slope = core::TriggerSlope::Falling},
         {.channel = 1, .slope = core::TriggerSlope::Falling},
         {.channel = 1,
          .slope = core::TriggerSlope::Falling,
          .level_volts = 1.0F},
         {.channel = 1,
          .slope = core::TriggerSlope::Falling,
          .level_volts = 1.0F,
          .pre_trigger_percent = 25},
         {.channel = 1,
          .slope = core::TriggerSlope::Falling,
          .level_volts = 1.0F,
          .pre_trigger_percent = 25}}};
    for (size_t i = 0; i < configs.size(); ++i) {
        if (i == 0) {
            tr.add_transaction(0, {0xAC, 7, 0xD0, 0, 0x27, 0x11, 0, 0x27, 0x11},
                               {0xAC});
        }
        if (i == 0) {
            tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
        }
        if (i == 1) {
            tr.add_transaction(0, {0xC1, 0, 1}, {0xC1});
        }
        if (i == 3) {
            tr.add_transaction(0, {0xC1, 1, 1}, {0xC1});
        }
        if (i == 0) {
            tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
        }
        if (i == 4) {
            tr.add_transaction(0, {0xAB, 8, 100}, {0xAB});
        }
        if (i == 5) {
            tr.add_transaction(0, {0xAC, 3, 0xE8, 0, 0x13, 0x89, 0, 0x3A, 0x99},
                               {0xAC});
        }
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
        tr.add_transaction(0, {0xC6, 2}, {0, 0});
        tr.add_transaction(0, {0xC6, 3}, {0, 4});
        tr.add_transaction(0, {0xA6, 3}, {1, 0, 2, 0});
    }
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    dev.set_data_callback([&](const auto&){ (void)dev.stop_acquisition(); });
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.configure_trigger({.channel = 7}).has_value());
    const auto disabled_source = dev.start_acquisition(core::AcquisitionMode::Triggered);
    ASSERT_FALSE(disabled_source.has_value());
    EXPECT_EQ(disabled_source.error(), core::DeviceError::InvalidParameter);
    for (const auto& config : configs) {
        EXPECT_FALSE(dev.configure_trigger({.pre_trigger_percent = 101}).has_value());
        ASSERT_TRUE(dev.configure_trigger(config).has_value());
        ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
        wait_for_worker_exit(dev);
        EXPECT_TRUE(dev.stop_acquisition().has_value());
    }
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, PeakRateInvalidAdcWindow) {
    constexpr auto rate = core::SampleRateCode::Rate_2_4MSa;
    constexpr int PHYSICAL_SCAN_WIDTH = 6;
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, PHYSICAL_SCAN_WIDTH, rate);
    tr.add_transaction(0, {0xAC, 2, 0x9A, 0, 3, 0x42, 0, 3, 0x42}, {0xAC});
    tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
    tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
    for (bool invalid : {false, true, false}) {
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
        tr.add_transaction(0, {0xC6, 2}, {0, 12});
        tr.add_transaction(0, {0xA6, 2}, std::vector<uint8_t>(12, 0));
        tr.add_transaction(0, {0xC6, 3}, {0, 2});
        tr.add_transaction(0, {0xA6, 3}, {0xff, static_cast<uint8_t>(invalid ? 0x1f : 0x0f)});
    }
    tr.add_transaction(0, {0xF4}, {0xF4});
    queue_standard_handshake(tr, PHYSICAL_SCAN_WIDTH, rate);
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    for (uint8_t ch = 0; ch < PHYSICAL_SCAN_WIDTH; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        ASSERT_TRUE(dev.configure_channel(ch, cfg).has_value());
    }
    size_t delivered = 0;
    core::SampleBatch last;
    dev.set_data_callback([&](const auto& batch) {
        ++delivered; last = batch;
        if (delivered == 2) {
            (void)dev.stop_acquisition();
        }
    });
    ASSERT_TRUE(dev.configure_sample_rate(rate).has_value());
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.configure_trigger({.pre_trigger_percent = 25}).has_value());
    const auto invalid_position = dev.start_acquisition(core::AcquisitionMode::Triggered);
    ASSERT_FALSE(invalid_position.has_value());
    EXPECT_EQ(invalid_position.error(), core::DeviceError::InvalidParameter);
    ASSERT_TRUE(dev.configure_trigger({}).has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    wait_for_worker_exit(dev);
    auto stopped = dev.stop_acquisition();
    ASSERT_TRUE(stopped.has_value());
    EXPECT_EQ(dev.discarded_windows(), 1U);
    EXPECT_TRUE(dev.discarded_since(1));
    EXPECT_FALSE(dev.discarded_since(2));
    EXPECT_EQ(delivered, 2U);
    EXPECT_EQ(last.sequence_id, 2U);
    EXPECT_EQ(last.trailing_adc_words, (std::vector<core::RawSample>{4095}));
    EXPECT_EQ(dev.unpublished_stream_bytes(), 0U);
    dev.close();
    ASSERT_TRUE(dev.open().has_value());
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, AutoTriggerDeadline) {
    constexpr auto PENDING_AT_DEADLINE_DELAY = std::chrono::milliseconds(500);
    for (bool automatic : {false, true}) {
        auto replay = std::make_unique<protocol::CaptureReplayTransport>();
        auto& tr = *replay;
        queue_standard_handshake(tr);
        tr.add_transaction(0, {0xAC, 7, 0xD0, 0, 0x27, 0x11, 0, 0x27, 0x11}, {0xAC});
        tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
        tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction({.expected_tx = {0xA5, 0x5A}, .response_rx = {0xA5, 0},
                            .description = "Pending at host deadline",
                            .response_delay = PENDING_AT_DEADLINE_DELAY});
        if (automatic) {
            tr.add_transaction(0, {0xC2}, {0xC2});
        }
        tr.add_transaction(0, {0xF3}, {0xF3});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 1});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 3});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
        tr.add_transaction(0, {0xC6, 2}, {0, 0});
        tr.add_transaction(0, {0xC6, 3}, {0, 4});
        tr.add_transaction(0, {0xA6, 3}, {1, 0, 2, 0});
        tr.add_transaction(0, {0xF4}, {0xF4});
        backends::UsbDevice dev(std::move(replay));
        dev.set_data_callback([&](const auto&){ (void)dev.stop_acquisition(); });
        ASSERT_TRUE(dev.configure_trigger({.auto_trigger = automatic}).has_value());
        ASSERT_TRUE(dev.open().has_value());
        ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
        wait_for_worker_exit(dev);
        EXPECT_TRUE(dev.stop_acquisition().has_value());
        dev.close();
        EXPECT_TRUE(tr.complete());
    }
}

TEST(UsbReplayTest, ShortBankFailsClosedAndReopens) {
    constexpr int SHORT_SECOND_BANK_REPLY_BYTES = REPLAY_PACKET_BYTES - 1;
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    auto open_and_arm = [&] {
        tr.add_transaction(0, {0xB0}, {0xB0});
        tr.add_transaction(0, {0xF3}, {0xF3});
        tr.add_transaction(0, {0xA0, 2}, {0xA0});
        tr.add_transaction(0, {0xAA, 1,0,0,0,0,0,0,1}, {0xAA});
        tr.add_transaction(0, {0xA3, 0x13}, {0xA3});
        tr.add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
        tr.add_transaction(0, {0xAC, 3,0xE8,0,0x13,0x89,0,0x3A,0x99}, {0xAC});
        tr.add_transaction(0, {0xC1, 7,1}, {0xC1});
        tr.add_transaction(0, {0xAB, 8,100}, {0xAB});
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    };
    open_and_arm();
    tr.add_transaction(10, {0xC6, 2}, {0, 64});
    tr.add_transaction(11, {0xA6, 2}, std::vector<uint8_t>(REPLAY_PACKET_BYTES));
    tr.add_transaction(12, {0xC6, 3}, {0, 64});
    tr.add_transaction(13, {0xA6, 3}, std::vector<uint8_t>(SHORT_SECOND_BANK_REPLY_BYTES));
    open_and_arm();
    tr.add_transaction(0, {0xC6, 2}, {0, 0});
    tr.add_transaction(0, {0xC6, 3}, {0, 4});
    tr.add_transaction(0, {0xA6, 3}, {0x11,0x08,0x22,0x08});
    tr.add_transaction(20, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    ASSERT_TRUE(dev.configure_channel(0, {.enabled = true, .range = core::VoltageRange::Range_2V5}).has_value());
    ASSERT_TRUE(dev.configure_channel(1, {.enabled = false}).has_value());
    ASSERT_TRUE(dev.configure_channel(7, {.enabled = true}).has_value());
    ASSERT_TRUE(dev.configure_trigger({.channel = 7,
                                       .slope = core::TriggerSlope::Falling,
                                       .level_volts = 1.0F,
                                       .pre_trigger_percent = 25})
                    .has_value());
    std::vector<core::SampleBatch> delivered;
    dev.set_data_callback([&](const auto& batch) { delivered.push_back(batch); (void)dev.stop_acquisition(); });
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    wait_for_worker_exit(dev);
    auto failure = dev.stop_acquisition();
    ASSERT_FALSE(failure.has_value());
    EXPECT_EQ(failure.error(), core::DeviceError::CommunicationFailed);
    EXPECT_EQ(dev.unpublished_stream_bytes(), 127U);
    const auto failed = dev.failed_usb_exchange();
    ASSERT_TRUE(failed.has_value());
    EXPECT_EQ(failed->opcode, 0xA6);
    EXPECT_TRUE(failed->inbound);
    EXPECT_FALSE(dev.is_connected());
    EXPECT_FALSE(dev.start_acquisition(core::AcquisitionMode::Triggered).has_value());
    EXPECT_TRUE(delivered.empty());
    dev.close();
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered, 1).has_value());
    wait_for_worker_exit(dev);
    EXPECT_TRUE(dev.stop_acquisition().has_value());
    EXPECT_TRUE(dev.stop_acquisition().has_value());
    EXPECT_FALSE(dev.failed_usb_exchange().has_value());
    ASSERT_EQ(delivered.size(), 1U);
    EXPECT_EQ(delivered.front().sequence_id, 1U);
    EXPECT_EQ(delivered.front().raw_channels[0], (std::vector<core::RawSample>{0x811}));
    EXPECT_EQ(delivered.front().raw_channels[7], (std::vector<core::RawSample>{0x822}));
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, OpenWithBadAckCanRetry) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    tr.add_transaction(0, {0xB0}, {0xB0});
    tr.add_transaction(0, {0xF3}, {0xF3, 0});
    queue_standard_handshake(tr);
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    auto result = dev.open();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), core::DeviceError::CommunicationFailed);
    EXPECT_FALSE(dev.is_connected());
    EXPECT_TRUE(dev.open().has_value());
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, HostDelayDoesNotAdvanceTrace) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    tr.add_transaction(0, {0xE9}, {1, 9});
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    ASSERT_TRUE(dev.open().has_value());
    const auto trace_time = tr.monotonic_now();
    constexpr auto HOST_ONLY_DELAY = std::chrono::milliseconds(70);
    std::this_thread::sleep_for(HOST_ONLY_DELAY);
    EXPECT_EQ(tr.monotonic_now(), trace_time);
    auto version = dev.read_arm_version();
    ASSERT_TRUE(version.has_value());
    EXPECT_EQ(version->major, 1);
    EXPECT_EQ(version->minor, 9);
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, IdleWatchdogError) {
    struct LiveClockReplay : protocol::CaptureReplayTransport {
        Clock::time_point monotonic_now() const noexcept override { return Clock::now(); }
    };
    auto replay = std::make_unique<LiveClockReplay>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    tr.add_transaction(7, {0xF3}, {0xF3});
    tr.add_transaction(8, {0xF3}, {0xFF});
    backends::UsbDevice dev(std::move(replay));
    ASSERT_TRUE(dev.open().has_value());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (dev.is_connected() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_FALSE(dev.is_connected());
    EXPECT_EQ(dev.stop_acquisition().error(), core::DeviceError::CommunicationFailed);
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, RangeTiming) {
    auto replay = std::make_unique<RangeTimingReplay>();
    auto& transport = *replay;
    queue_standard_handshake(*replay, 2, core::SampleRateCode::Rate_Roll);
    replay->add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
    replay->add_transaction(0, {0xA2, 2,2,3,3,3,3,3,3}, {0xA2});
    replay->add_transaction(0, {0xA0, 4}, {0xA0});
    replay->add_transaction(0, {0xAA, 1,1,1,0,0,0,0,0}, {0xAA});
    replay->add_transaction(0, {0xA2, 2,2,1,3,3,3,3,3}, {0xA2});
    replay->add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    dev.enable_usb_timing();
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
    ASSERT_TRUE(dev.open().has_value());
    const auto range = dev.range_usb_timing();
    EXPECT_EQ(range.attempts, 1U);
    EXPECT_GE(range.max_out_ns, 3'000'000U);
    EXPECT_GE(range.max_in_ns, 11'000'000U);
    core::ChannelConfig channel{.enabled = true, .range = core::VoltageRange::Range_2V5};
    ASSERT_TRUE(dev.configure_channel(0, channel).has_value());
    const auto changed = dev.range_usb_timing();
    EXPECT_EQ(changed.attempts, 2U);
    channel.name = "CH1 relabeled";
    ASSERT_TRUE(dev.configure_channel(0, channel).has_value());
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
    const auto unchanged = dev.range_usb_timing();
    EXPECT_EQ(unchanged.attempts, changed.attempts);
    EXPECT_EQ(unchanged.max_in_ns, changed.max_in_ns);
    EXPECT_EQ(unchanged.max_out_ns, changed.max_out_ns);
    core::ChannelConfig inactive{.enabled = false, .range = core::VoltageRange::Range_400mV};
    ASSERT_TRUE(dev.configure_channel(2, inactive).has_value());
    EXPECT_EQ(dev.range_usb_timing().attempts, 2U);
    ASSERT_TRUE(dev.configure_channel(1, channel).has_value());
    EXPECT_EQ(dev.range_usb_timing().attempts, 3U);
    inactive.enabled = true;
    ASSERT_TRUE(dev.configure_channel(2, inactive).has_value());
    EXPECT_EQ(dev.range_usb_timing().attempts, 4U);
    dev.close();
    EXPECT_TRUE(transport.complete());
}

namespace {

void check_stop_during_roll_read(uint8_t available) {
    constexpr auto DRAIN_START_TIMEOUT = std::chrono::seconds{1};
    // Two samples and the auxiliary word make up a row in this Roll fixture.
    constexpr int ROLL_ROW_BYTES = 6;
    auto replay = std::make_unique<DelayedBankTransport<>>(0xC8);
    auto& tr = *replay;
    auto started = tr.chunk_started.get_future();
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 2}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xC7}, {0, available});
    tr.add_transaction(0, {0xC8}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 1));
    if (available > REPLAY_PACKET_BYTES) {
        tr.add_transaction(0, {0xC8}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 1));
    }
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    dev.enable_usb_timing();
    core::SampleBatch final;
    dev.set_data_callback([&](const auto& batch){ final = batch; });
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Roll).has_value());
    ASSERT_EQ(started.wait_for(DRAIN_START_TIMEOUT), std::future_status::ready);
    auto stopped = std::async(std::launch::async, [&]{ return dev.stop_acquisition(); });
    wait_for_worker_exit(dev);
    constexpr auto STOP_DURING_DRAIN_DELAY = std::chrono::milliseconds(5);
    std::this_thread::sleep_for(STOP_DURING_DRAIN_DELAY);
    tr.release_chunk.set_value();
    EXPECT_TRUE(stopped.get().has_value());
    const std::vector<core::RawSample> expected(available / ROLL_ROW_BYTES, 0x101);
    EXPECT_EQ(final.raw_channels[0], expected);
    EXPECT_EQ(final.raw_channels[1], expected);
    EXPECT_EQ(dev.unpublished_stream_bytes(), available % ROLL_ROW_BYTES);
    const auto timing = dev.continuous_usb_timing();
    EXPECT_EQ(timing.queries, 1U);
    EXPECT_EQ(timing.drains, (available > REPLAY_PACKET_BYTES ? 2U : 1U));
    EXPECT_GT(timing.max_query_ns, 0U);
    EXPECT_GE(timing.max_drain_ns, 5'000'000U);
    EXPECT_EQ(dev.range_usb_timing().attempts, 1U);
    dev.close();
    EXPECT_TRUE(tr.complete());
}

void check_stop_during_bank_transfer(bool final_packet) {
    constexpr auto TRANSFER_START_TIMEOUT = std::chrono::seconds{1};
    constexpr int FIRST_SEQUENCE_TO_DISCARD = 41;
    auto replay = std::make_unique<DelayedBankTransport<>>();
    auto& tr = *replay;
    auto started = tr.chunk_started.get_future();
    queue_standard_handshake(tr);
    queue_ready_trigger(tr);
    tr.add_transaction(0, {0xC6, 2}, {0, 0});
    tr.add_transaction(0, {0xC6, 3}, {0, 0});
    tr.add_transaction(0, {0xA4, 1}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    if (final_packet) {
        tr.add_transaction(9, {0xC6, 2}, {0, 0});
        tr.add_transaction(10, {0xC6, 3}, {0, 64});
        tr.add_transaction(11, {0xA6, 3}, std::vector<uint8_t>(REPLAY_PACKET_BYTES));
    } else {
        tr.add_transaction(10, {0xC6, 2}, {0, 128});
        tr.add_transaction(11, {0xA6, 2}, std::vector<uint8_t>(REPLAY_PACKET_BYTES));
    }
    tr.add_transaction(12, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    std::atomic<size_t> callbacks{0};
    dev.set_data_callback([&](const auto &batch) {
        EXPECT_EQ(batch.sequence_id, 42U);
        EXPECT_EQ(batch.raw_channels[0].size(), 16U);
        ++callbacks;
    });
    ASSERT_TRUE(dev.open().has_value());
    EXPECT_EQ(dev.start_acquisition(core::AcquisitionMode::Scan).error(), core::DeviceError::NotSupported);
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Triggered, FIRST_SEQUENCE_TO_DISCARD).has_value());
    ASSERT_EQ(started.wait_for(TRANSFER_START_TIMEOUT), std::future_status::ready);
    EXPECT_EQ(dev.start_acquisition(core::AcquisitionMode::Triggered).error(), core::DeviceError::DeviceBusy);
    auto stopped = std::async(std::launch::async, [&]{ return dev.stop_acquisition(); });
    wait_for_worker_exit(dev);
    tr.release_chunk.set_value();
    EXPECT_TRUE(stopped.get().has_value());
    EXPECT_TRUE(dev.stop_acquisition().has_value());
    EXPECT_EQ(dev.discarded_windows(), 1U);
    EXPECT_TRUE(dev.discarded_since(41));
    EXPECT_FALSE(dev.discarded_since(42));
    EXPECT_EQ(dev.cancelled_window_bytes(), (final_packet ? 0U : 64U));
    EXPECT_EQ(dev.unpublished_stream_bytes(), 0U);
    dev.close();
    EXPECT_EQ(callbacks.load(), (final_packet ? 1U : 0U));
    EXPECT_TRUE(tr.complete());
}

} // namespace

TEST(UsbReplayTest, StopDuringRollRead) {
    constexpr int ROW_ALIGNED_BYTES_ACROSS_TWO_PACKETS = 72;
    check_stop_during_roll_read(REPLAY_PACKET_BYTES);
    check_stop_during_roll_read(ROW_ALIGNED_BYTES_ACROSS_TWO_PACKETS);
}

TEST(UsbReplayTest, StopDuringScanRead) {
    constexpr auto DRAIN_START_TIMEOUT = std::chrono::seconds{4};
    constexpr int SCAN_TEMPERATURE_REPLY_BYTES = 10;
    constexpr int ANNOUNCED_BYTES_WITH_PARTIAL_ROW = 62;
    auto replay = std::make_unique<DelayedBankTransport<ScanWarmupReplay>>(0xCA);
    auto& tr = *replay;
    auto started = tr.chunk_started.get_future();
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    tr.add_transaction(0, {0xAC, 0,0,0,0,1,0,0,1}, {0xAC});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 1}, {0xA4});
    tr.add_transaction(0, {0xE4, 1}, {0xE4});
    tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(SCAN_TEMPERATURE_REPLY_BYTES));
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    tr.add_transaction(0, {0xC9}, {0, ANNOUNCED_BYTES_WITH_PARTIAL_ROW});
    tr.add_transaction(0, {0xCA}, std::vector<uint8_t>(REPLAY_PACKET_BYTES, 1));
    tr.add_transaction(0, {0xF4}, {0xF4});

    backends::UsbDevice dev(std::move(replay));
    core::SampleBatch final;
    dev.set_data_callback([&](const auto& batch){ final = batch; });
    ASSERT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll).has_value());
    ASSERT_TRUE(dev.open().has_value());
    ASSERT_TRUE(dev.start_acquisition(core::AcquisitionMode::Scan).has_value());
    ASSERT_EQ(started.wait_for(DRAIN_START_TIMEOUT), std::future_status::ready);
    auto stopped = std::async(std::launch::async, [&]{ return dev.stop_acquisition(); });
    wait_for_worker_exit(dev);
    tr.release_chunk.set_value();
    EXPECT_TRUE(stopped.get().has_value());
    const std::vector<core::RawSample> expected(15, 0x101);
    EXPECT_EQ(final.raw_channels[0], expected);
    EXPECT_EQ(final.raw_channels[1], expected);
    EXPECT_EQ(dev.unpublished_stream_bytes(), 2U);
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, StopDuringBankTransfer) {
    check_stop_during_bank_transfer(false);
    check_stop_during_bank_transfer(true);
}

TEST(UsbReplayTest, ConfigurationDeltas) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    tr.add_transaction(0, {0xA0, 4}, {0xA0});
    tr.add_transaction(0, {0xAA, 1,1,1,0,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xAA, 1,1,1,1,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
    tr.add_transaction(0, {0xA3, 0x11}, {0xA3});
    tr.add_transaction(0, {0xF4}, {0xF4});
    tr.add_transaction(0, {0xB0}, {0xB0});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA0, 4}, {0xA0});
    tr.add_transaction(0, {0xAA, 1,1,1,1,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xA3, 0x11}, {0xA3});
    tr.add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    ASSERT_TRUE(dev.open().has_value());
    core::ChannelConfig channel{};
    channel.enabled = true;
    channel.range = static_cast<core::VoltageRange>(0xff);
    const auto invalid_range = dev.configure_channel(0, channel);
    const auto invalid_rate = dev.configure_sample_rate(static_cast<core::SampleRateCode>(0x10));
    ASSERT_FALSE(invalid_range.has_value());
    EXPECT_EQ(invalid_range.error(), core::DeviceError::InvalidParameter);
    ASSERT_FALSE(invalid_rate.has_value());
    EXPECT_EQ(invalid_rate.error(), core::DeviceError::InvalidParameter);
    channel.range = core::VoltageRange::Range_20V;
    channel.name = "calibration";
    channel.offset_volts = 0.25;
    EXPECT_TRUE(dev.configure_channel(0, channel).has_value());
    EXPECT_TRUE(dev.configure_channel(2, channel).has_value());
    EXPECT_TRUE(dev.configure_channel(3, channel).has_value());
    channel.range = core::VoltageRange::Range_2V5;
    EXPECT_TRUE(dev.configure_channel(0, channel).has_value());
    EXPECT_TRUE(dev.configure_channel(0, channel).has_value());
    EXPECT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa).has_value());
    EXPECT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa).has_value());
    dev.close();
    ASSERT_TRUE(dev.open().has_value());
    EXPECT_TRUE(dev.configure_channel(0, channel).has_value());
    EXPECT_TRUE(dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa).has_value());
    dev.close();
    EXPECT_TRUE(tr.complete());
}

TEST(UsbReplayTest, FailedRangeAckRequiresReopen) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    const std::vector<uint8_t> ranges{0xA2, 2,3,3,3,3,3,3,3};
    tr.add_transaction(0, ranges, {0xA3});
    tr.add_transaction(0, {0xB0}, {0xB0});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA0, 2}, {0xA0});
    tr.add_transaction(0, {0xAA, 1,1,0,0,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xA3, 0x13}, {0xA3});
    tr.add_transaction(0, ranges, {0xA2});
    tr.add_transaction(0, {0xF4}, {0xF4});

    backends::UsbDevice dev(std::move(replay));
    const core::ChannelConfig config{.enabled = true, .range = core::VoltageRange::Range_2V5};
    ASSERT_TRUE(dev.open().has_value());
    const auto failed = dev.configure_channel(0, config);
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error(), core::DeviceError::CommunicationFailed);
    EXPECT_FALSE(dev.is_connected());
    EXPECT_EQ(dev.configure_channel(0, config), failed);
    dev.close();
    ASSERT_TRUE(dev.open().has_value());
    EXPECT_TRUE(dev.configure_channel(0, config).has_value());
    dev.close();
    EXPECT_TRUE(tr.complete());
}
