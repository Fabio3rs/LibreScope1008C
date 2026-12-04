#include "hantek/backends/usb_device.hpp"
#include "hantek/protocol/digital_pattern.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace hantek::backends {
using core::AcquisitionMode;
using core::DeviceError;
using namespace std::chrono_literals;

namespace {
constexpr auto KEEPALIVE_INTERVAL = 30ms;
constexpr int GENERATOR_OUTPUT_TRACKS = protocol::DigitalPattern::TRACK_SLOTS;
constexpr auto CALIBRATION_RATE = core::SampleRateCode::Rate_800kSa;
constexpr std::array CALIBRATION_RANGES{core::VoltageRange::Range_400mV,
    core::VoltageRange::Range_2V5, core::VoltageRange::Range_20V};
constexpr int CALIBRATION_POINTS_PER_CHANNEL = 500;

// A data callback may request a stop without joining its own thread.
thread_local UsbDevice* delivering_device = nullptr;

#if defined(_WIN32) && defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
struct FirstPollTimer {
    HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                            SYNCHRONIZE | TIMER_MODIFY_STATE);
    ~FirstPollTimer() {
        if (handle) {
            CloseHandle(handle);
        }
    }

    bool wait() const {
        LARGE_INTEGER due{};
        constexpr int RELATIVE_FIRST_POLL_DUE_100NS = -50'000; // 5 ms.
        due.QuadPart = RELATIVE_FIRST_POLL_DUE_100NS;
        return handle && SetWaitableTimer(handle, &due, 0, nullptr, nullptr, FALSE) &&
               WaitForSingleObject(handle, INFINITE) == WAIT_OBJECT_0;
    }
};
#endif
}

UsbDevice::UsbDevice(Samples samples, AcquisitionMode initial_mode)
    : UsbDevice(std::make_unique<UsbTransport>(), samples, initial_mode) {}

UsbDevice::UsbDevice(std::unique_ptr<protocol::ITransport> transport, Samples samples, AcquisitionMode initial_mode)
    : transport_(std::move(transport)), samples_(samples) {
    configuration_mode_ = initial_mode;
    for (size_t i = 0; i < channels_config_.size(); ++i) {
        channels_config_[i].enabled = i < 2;
        channels_config_[i].range = core::VoltageRange::Range_20V;
        channels_config_[i].name = "CH" + std::to_string(i + 1);
    }
}

UsbDevice::~UsbDevice() { UsbDevice::close(); }

void UsbDevice::note_error(DeviceError error) {
    auto expected = DeviceError::None;
    session_error_.compare_exchange_strong(expected, error);
    acquiring_ = false;
    wake_.notify_all();
}

std::expected<size_t, DeviceError> UsbDevice::exchange(std::span<const uint8_t> command,
        std::span<uint8_t> reply, size_t minimum_size, uint32_t timeout_ms) {
    // After a failed OUT/IN exchange an old response may still be pending.
    // Require reopening instead of consuming that response as the next ACK.
    if (const auto error = session_error_.load(); error != DeviceError::None) {
        return std::unexpected(error);
    }
    const bool measure_range = usb_timing_enabled_ && !command.empty() &&
        command.front() == static_cast<uint8_t>(protocol::CommandOpcode::SetChannelVolt);
    const auto note_duration = [](std::chrono::steady_clock::time_point began, std::atomic<uint64_t>& maximum) {
        const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - began).count());
        if (elapsed > maximum.load(std::memory_order_relaxed)) {
            maximum.store(elapsed, std::memory_order_relaxed);
        }
    };
    const auto out_began = measure_range ? std::chrono::steady_clock::now() :
        std::chrono::steady_clock::time_point{};
    auto written = transport_->write_bulk(command, timeout_ms);
    if (measure_range) {
        note_duration(out_began, max_range_out_ns_);
        range_attempts_.fetch_add(1, std::memory_order_relaxed);
    }
    if (!written) {
        if (!command.empty()) {
            failed_exchange_ = FAILED_EXCHANGE_OUT_FLAG | command.front();
        }
        note_error(written.error());
        return std::unexpected(written.error());
    }
    const auto in_began = measure_range ? std::chrono::steady_clock::now() :
        std::chrono::steady_clock::time_point{};
    auto read = transport_->read_bulk(reply, timeout_ms);
    if (measure_range) {
        note_duration(in_began, max_range_in_ns_);
    }
    if (!read || *read < minimum_size || *read > reply.size()) {
        const auto error = read ? DeviceError::CommunicationFailed : read.error();
        if (!command.empty()) {
            failed_exchange_ = FAILED_EXCHANGE_IN_FLAG | command.front();
        }
        note_error(error);
        return std::unexpected(error);
    }
    return *read;
}

UsbDevice::Result UsbDevice::acknowledge(std::span<const uint8_t> command) {
    std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
    auto read = exchange(command, reply, 1);
    if (!read) {
        return std::unexpected(read.error());
    }
    if (*read != 1 || reply[0] != command[0]) {
        note_error(DeviceError::CommunicationFailed);
        return std::unexpected(DeviceError::CommunicationFailed);
    }
    return {};
}

UsbDevice::Result UsbDevice::open() { return open_session(true); }

UsbDevice::Result UsbDevice::open_for_diagnostics() { return open_session(false); }

UsbDevice::Result UsbDevice::open_session(bool apply_configuration) {
    if (delivering_device == this) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    std::scoped_lock lifecycle(lifecycle_mutex_);
    if (connected_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    // Reap workers left by a callback-initiated close before taking the I/O lock.
    watchdog_.request_stop();
    if (watchdog_.joinable()) {
        watchdog_.join();
    }
    join_acquisition();
    std::scoped_lock io(io_mutex_);

    auto* usb = dynamic_cast<UsbTransport*>(transport_.get());
    if (usb) {
        auto result = usb->open();
        if (!result) {
            return result;
        }
    }
    session_error_ = DeviceError::None;
    applied_.reset();
    applied_trigger_level_.reset();
    applied_trigger_info_.reset();
    applied_position_.reset();
    firmware_version_.clear();
    auto result = acknowledge(protocol::encode_init());
    if (result) {
        result = acknowledge(protocol::encode_watchdog_ping());
    }
    if (result && (ground_unconfirmed_ || (usb && apply_configuration))) {
        // A prior process could have lost the connection after entering GND.
        // Confirm the external input path before making acquisition available.
        ground_unconfirmed_ = true;
        result = acknowledge(protocol::encode_exit_gnd());
        if (result) {
            ground_unconfirmed_ = false;
        }
    }
    if (result && calibration_) {
        const auto identity = calibration_identity(calibration_->device_id.starts_with("factory:"));
        if (!identity || *identity != calibration_->device_id) {
            result = std::unexpected(identity ? DeviceError::DeviceNotFound : identity.error());
        }
    }
    if (result && apply_configuration) {
        result = sync_hardware_configuration();
    }
    if (!result) {
        if (usb) {
            usb->close();
        }
        return result;
    }
    next_keepalive_ = transport_->monotonic_now() + KEEPALIVE_INTERVAL;
    connected_ = true;
    watchdog_ = std::jthread([this](std::stop_token stop) { watchdog_loop(stop); });
    return {};
}

void UsbDevice::watchdog_loop(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::chrono::steady_clock::duration remaining;
        {
            std::scoped_lock io(io_mutex_);
            if (!connected_ || stop.stop_requested() || !keepalive_if_due()) {
                return;
            }
            remaining = next_keepalive_ - transport_->monotonic_now();
        }
        std::unique_lock wait_lock(wait_mutex_);
        wake_.wait_for(wait_lock, stop, remaining, [this]{
            return !connected_ || session_error_ != DeviceError::None;
        });
        if (!is_connected()) {
            return;
        }
    }
}

UsbDevice::Result UsbDevice::keepalive_if_due() {
    if (auto error = session_error_.load(); error != DeviceError::None) {
        return std::unexpected(error);
    }
    if (transport_->monotonic_now() < next_keepalive_) {
        return {};
    }
    return ping();
}

UsbDevice::Result UsbDevice::ping() {
    auto result = acknowledge(protocol::encode_watchdog_ping());
    if (result) {
        next_keepalive_ = transport_->monotonic_now() + KEEPALIVE_INTERVAL;
    }
    return result;
}

void UsbDevice::join_acquisition() {
    acquiring_ = false;
    if (worker_thread_.joinable()) {
        worker_thread_.request_stop();
        worker_thread_.join();
    }
}

void UsbDevice::close() {
    generator_running_ = false;
    generator_configured_ = false;
    if (delivering_device == this) {
        acquiring_ = false;
        // Allow the active callback to close without joining itself.
        std::scoped_lock io(io_mutex_);
        if (connected_.exchange(false)) {
            (void)acknowledge(protocol::encode_end_watch());
            if (auto *usb = dynamic_cast<UsbTransport *>(transport_.get())) {
                usb->close();
            }
        }
        return;
    }
    std::scoped_lock lifecycle(lifecycle_mutex_);
    watchdog_.request_stop();
    wake_.notify_all();
    join_acquisition();
    if (watchdog_.joinable()) {
        watchdog_.join();
    }
    std::scoped_lock io(io_mutex_);
    if (!connected_.exchange(false)) {
        return;
    }
    (void)acknowledge(protocol::encode_end_watch());
    if (auto *usb = dynamic_cast<UsbTransport *>(transport_.get())) {
        usb->close();
    }
}

bool UsbDevice::is_connected() const noexcept { return connected_ && session_error_ == DeviceError::None; }

std::expected<core::DeviceInfo, DeviceError> UsbDevice::get_device_info() const {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }
    core::DeviceInfo info{};
    info.product = "1008C USB Automotive Oscilloscope";
    info.firmware_version = firmware_version_;
    if (const auto *usb =
            dynamic_cast<const UsbTransport *>(transport_.get())) {
        info.serial_number = usb->serial_number();
    }
    return info;
}

UsbDevice::Result UsbDevice::configure_channel(uint8_t ch, const core::ChannelConfig& config) {
    if (ch >= channels_config_.size() ||
        config.range < core::VoltageRange::Range_400mV ||
        config.range > core::VoltageRange::Range_20V) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    std::scoped_lock io(io_mutex_);
    if (acquiring_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    channels_config_[ch] = config;
    if (connected_) {
        return sync_hardware_configuration();
    }
    return {};
}

UsbDevice::Result UsbDevice::configure_sample_rate(core::SampleRateCode rate) {
    if (std::ranges::find(core::selectable_sample_rates, rate) ==
        core::selectable_sample_rates.end()) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    std::scoped_lock io(io_mutex_);
    if (acquiring_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    sample_rate_ = rate;
    if (connected_) {
        return sync_hardware_configuration();
    }
    return {};
}

UsbDevice::Result UsbDevice::configure_trigger(const core::TriggerConfig& trigger) {
    if (trigger.channel >= protocol::ANALOG_INPUT_CHANNELS ||
        trigger.pre_trigger_percent > core::TriggerConfig::MAX_PRE_TRIGGER_PERCENT ||
        (trigger.slope != core::TriggerSlope::Rising &&
         trigger.slope != core::TriggerSlope::Falling)) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    std::scoped_lock io(io_mutex_);
    if (acquiring_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    trigger_config_ = trigger;
    return {};
}

void UsbDevice::set_data_callback(DataCallback callback) {
    std::scoped_lock lock(config_mutex_);
    data_callback_ = std::move(callback);
}

UsbDevice::Result UsbDevice::sync_hardware_configuration() {
    uint8_t active_count = 0;
    std::array<bool, protocol::ANALOG_INPUT_CHANNELS> mask{};
    std::array<core::VoltageRange, protocol::ANALOG_INPUT_CHANNELS> ranges{};
    for (size_t i = 0; i < mask.size(); ++i) {
        mask[i] = channels_config_[i].enabled;
        ranges[i] = channels_config_[i].range;
        if (mask[i]) {
            ++active_count;
        }
    }
    if (!active_count) {
        active_count = 1;
        mask[0] = true;
    }
    if (auto error = session_error_.load(); error != DeviceError::None) {
        return std::unexpected(error);
    }
    HardwareConfiguration desired{
        protocol::encode_set_channel_count(active_count, sample_rate_, configuration_mode_), protocol::encode_set_channel_open(mask),
        protocol::encode_set_sample_rate(sample_rate_), protocol::encode_set_channel_volt(ranges)
    };
    if (applied_) {
        // A2 writes all channel ranges. Preserve the acknowledged bytes for
        // inactive inputs until their requested ranges are needed again.
        for (size_t ch = 0; ch < mask.size(); ++ch) {
            if (!mask[ch]) {
                desired.ranges[ch + 1] = applied_->ranges[ch + 1];
            }
        }
    }
    Result result{};
    auto apply = [&](auto field) {
        if (result && (!applied_ || (*applied_).*field != desired.*field)) {
            result = acknowledge(desired.*field);
        }
    };
    apply(&HardwareConfiguration::count);
    apply(&HardwareConfiguration::mask);
    apply(&HardwareConfiguration::rate);
    apply(&HardwareConfiguration::ranges);
    if (result) {
        applied_ = desired;
    }
    return result;
}

UsbDevice::Result UsbDevice::start_acquisition(AcquisitionMode mode) {
    return start_acquisition(mode, 0);
}

UsbDevice::Result UsbDevice::start_acquisition(AcquisitionMode mode, uint64_t first_sequence) {
    if (delivering_device == this) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    std::scoped_lock lifecycle(lifecycle_mutex_);
    if (!connected_) {
        return std::unexpected(DeviceError::InvalidState);
    }
    if (auto error = session_error_.load(); error != DeviceError::None) {
        return std::unexpected(error);
    }
    if (acquiring_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }

    join_acquisition();
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }
    if (!protocol::supports_usb_rate(mode, sample_rate_)) {
        return std::unexpected(DeviceError::NotSupported);
    }
    if (std::ranges::none_of(channels_config_,
                             [](const auto &ch) { return ch.enabled; })) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    if (mode == AcquisitionMode::Triggered &&
        (!channels_config_[trigger_config_.channel].enabled ||
         (sample_rate_ == core::SampleRateCode::Rate_2_4MSa &&
          trigger_config_.pre_trigger_percent != protocol::PEAK_RATE_PRE_TRIGGER_PERCENT))) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    if (!applied_ || mode != configuration_mode_) {
        configuration_mode_ = mode;
        if (auto result = sync_hardware_configuration(); !result) {
            return result;
        }
    }
    if (mode == AcquisitionMode::Triggered) {
        const auto& ch = channels_config_[trigger_config_.channel];
        const auto code = calibration_
            ? protocol::trigger_level_code(calibrated_transform(trigger_config_.channel), trigger_config_.level_volts, trigger_config_.slope)
            : protocol::trigger_level_code(ch, trigger_config_.level_volts);
        if (!code) {
            return std::unexpected(DeviceError::InvalidParameter);
        }
        const auto channels = std::count_if(channels_config_.begin(), channels_config_.end(),
                                            [](const auto& config){ return config.enabled; });
        if (auto result = apply_position(protocol::triggered_position(
                sample_rate_, channels, trigger_config_.pre_trigger_percent));
            !result) {
            return result;
        }
        const auto info = protocol::encode_set_trigger_info(trigger_config_.channel,
            static_cast<uint8_t>(trigger_config_.slope));
        if (applied_trigger_info_ != info) {
            if (auto result = acknowledge(info); !result) {
                return result;
            }
            applied_trigger_info_ = info;
        }
        if (applied_trigger_level_ != code) {
            if (auto result =
                    acknowledge(protocol::encode_set_trigger_level(*code));
                !result) {
                return result;
            }
            applied_trigger_level_ = code;
        }
    }
    unpublished_stream_bytes_ = 0;
    failed_exchange_ = 0;
    cancelled_window_bytes_ = 0;
    quarantined_scan_packets_ = 0;
    discarded_windows_ = 0;
    continuous_queries_ = 0;
    continuous_drains_ = 0;
    max_continuous_query_ns_ = 0;
    max_continuous_drain_ns_ = 0;
    first_nonzero_scan_count_ = 0;
    last_oversize_scan_count_ = 0;
    acquiring_ = true;
    worker_thread_ = std::jthread([this, mode, first_sequence](std::stop_token stop) {
        auto result = mode == AcquisitionMode::Triggered ? triggered_acquisition_loop(stop, first_sequence) :
            continuous_acquisition_loop(mode, stop, first_sequence);
        if (!result) {
            // Let any in-flight diagnostic or keepalive record a transport
            // failure before deciding whether the session is synchronized.
            std::scoped_lock io(io_mutex_);
            note_error(result.error());
        }
        acquiring_ = false;
    });
    return {};
}

UsbDevice::Result UsbDevice::stop_acquisition() {
    if (delivering_device == this) {
        acquiring_ = false;
        return {};
    }
    std::scoped_lock lifecycle(lifecycle_mutex_);
    join_acquisition();
    if (auto error = session_error_.load(); error != DeviceError::None) {
        return std::unexpected(error);
    }
    return {};
}

bool UsbDevice::is_acquiring() const noexcept { return acquiring_; }

UsbDevice::Result UsbDevice::configure_generator(uint32_t period_us, std::span<const uint8_t> pattern) {
    if (period_us == 0 || pattern.empty() || pattern.size() > protocol::DigitalPattern::editor_position_limit) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }

    const bool same_pattern = generator_configured_ && std::ranges::equal(generator_pattern_, pattern);
    if (same_pattern && generator_period_us_ == period_us) {
        return {};
    }

    auto timing = protocol::encode_generator_time(static_cast<double>(period_us), GENERATOR_OUTPUT_TRACKS);
    if (!timing) {
        return std::unexpected(timing.error());
    }
    // Scope uses B9 alone for a timing change within the long-interval mode.
    if (same_pattern && generator_period_us_ >= protocol::B9_LONG_INTERVAL_MIN_US &&
        period_us >= protocol::B9_LONG_INTERVAL_MIN_US) {
        generator_configured_ = false;
        if (const auto ack = acknowledge(*timing); !ack) {
            return ack;
        }
        generator_period_us_ = period_us;
        generator_configured_ = true;
        return {};
    }
    auto encoded = protocol::encode_digital_pattern(protocol::DigitalPattern{.positions = pattern});
    if (!encoded) {
        return std::unexpected(encoded.error());
    }
    std::vector<uint8_t> new_pattern(pattern.begin(), pattern.end());
    generator_configured_ = false;

    // 1. Seleciona slot 0
    auto slot_ack = acknowledge(protocol::encode_generator_slot(0));
    if (!slot_ack) {
        return std::unexpected(slot_ack.error());
    }

    // 2. Anuncia comprimento BF
    auto len_ack = acknowledge(encoded->length);
    if (!len_ack) {
        return std::unexpected(len_ack.error());
    }

    // 3. Transfere blocos B8
    for (const auto& chunk : encoded->chunks) {
        auto chunk_ack = acknowledge(chunk);
        if (!chunk_ack) {
            return std::unexpected(chunk_ack.error());
        }
    }

    // 4. Ajusta temporização B9
    auto timing_ack = acknowledge(*timing);
    if (!timing_ack) {
        return std::unexpected(timing_ack.error());
    }

    generator_period_us_ = period_us;
    generator_pattern_ = std::move(new_pattern);
    generator_configured_ = true;
    return {};
}

UsbDevice::Result UsbDevice::start_generator() {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }

    // 1. Seleciona slot 0
    auto slot_ack = acknowledge(protocol::encode_generator_slot(0));
    if (!slot_ack) {
        return std::unexpected(slot_ack.error());
    }

    // 2. Habilita saída no hardware (8 trilhas, enable = true)
    auto out_ack = acknowledge(protocol::encode_generator_output(GENERATOR_OUTPUT_TRACKS, true));
    if (!out_ack) {
        return std::unexpected(out_ack.error());
    }

    generator_running_ = true;
    return {};
}

UsbDevice::Result UsbDevice::stop_generator() {
    std::scoped_lock io(io_mutex_);
    if (!connected_) {
        return std::unexpected(DeviceError::InvalidState);
    }
    if (const auto error = session_error_.load(); error != DeviceError::None) {
        return std::unexpected(error);
    }

    auto slot_ack = acknowledge(protocol::encode_generator_slot(0));
    if (!slot_ack) {
        return std::unexpected(slot_ack.error());
    }

    auto out_ack = acknowledge(protocol::encode_generator_output(GENERATOR_OUTPUT_TRACKS, false));
    if (!out_ack) {
        return std::unexpected(out_ack.error());
    }
    generator_running_ = false;
    return {};
}

bool UsbDevice::is_generator_running() const noexcept {
    return generator_running_.load();
}

std::expected<std::vector<uint8_t>, core::DeviceError> UsbDevice::readback_generator_pattern() {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }

    // 1. Seleciona slot 0
    auto slot_ack = acknowledge(protocol::encode_generator_slot(0));
    if (!slot_ack) {
        return std::unexpected(slot_ack.error());
    }

    // 2. Consulta readback BA
    std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> first_reply{};
    auto query = protocol::encode_generator_readback_query();
    auto ex_res = exchange(query, first_reply, protocol::GENERATOR_READBACK_COUNT_BYTES);
    if (!ex_res) {
        return std::unexpected(ex_res.error());
    }

    const size_t count = first_reply[0] | (size_t{first_reply[1]} << 8);
    if (count == 0 || count > protocol::DigitalPattern::editor_position_limit ||
        *ex_res < protocol::GENERATOR_READBACK_COUNT_BYTES +
            std::min(count, protocol::GENERATOR_FIRST_REPLY_POSITIONS)) {
        note_error(DeviceError::CommunicationFailed);
        return std::unexpected(DeviceError::CommunicationFailed);
    }

    std::vector<std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES>> replies;
    replies.push_back(first_reply);

    const size_t first_count = std::min(count, protocol::GENERATOR_FIRST_REPLY_POSITIONS);
    const size_t remaining = count - first_count;
    const size_t continuation_chunks = (remaining + protocol::USB_BULK_PACKET_BYTES - 1) / protocol::USB_BULK_PACKET_BYTES;

    // Some firmware waits for another BA instead of streaming the next packet.
    // Once the fallback works, use that mode for the rest of this readback.
    constexpr int STREAMED_READBACK_TIMEOUT_MS = 500;
    bool request_continuation = false;
    for (size_t i = 0; i < continuation_chunks; ++i) {
        std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> continuation{};
        const auto required = std::min(remaining - i * protocol::USB_BULK_PACKET_BYTES, protocol::USB_BULK_PACKET_BYTES);
        auto read = request_continuation ? exchange(query, continuation, required)
                                         : transport_->read_bulk(continuation, STREAMED_READBACK_TIMEOUT_MS);
        if (!request_continuation && (!read || *read < 1)) {
            read = exchange(query, continuation, required);
            request_continuation = true;
        }
        if (!read) {
            return std::unexpected(read.error());
        }
        if (*read < required) {
            note_error(DeviceError::CommunicationFailed);
            return std::unexpected(DeviceError::CommunicationFailed);
        }
        replies.push_back(continuation);
    }

    auto decoded = protocol::decode_digital_pattern(replies);
    if (!decoded) {
        return std::unexpected(decoded.error());
    }
    if (!std::ranges::equal(generator_pattern_, *decoded)) {
        generator_configured_ = false;
    }
    return std::move(*decoded);
}

std::expected<bool, core::DeviceError> UsbDevice::append_bank(
        uint8_t bank, std::vector<uint8_t>& bytes, std::stop_token stop) {
    std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
    auto n = exchange(protocol::encode_query_bank_length(bank), reply, 2);
    if (!n) {
        return std::unexpected(n.error());
    }
    if (*n != 2) {
        return std::unexpected(DeviceError::CommunicationFailed);
    }
    const size_t length = protocol::decode_bank_length_response(reply);
    const size_t end = bytes.size() + length;
    bytes.reserve(end);
    while (bytes.size() < end && !stop.stop_requested()) {
        const size_t wanted = std::min(reply.size(), end - bytes.size());
        const auto command = protocol::encode_read_bank_chunk(bank);
        n = exchange(command, reply, 0);
        if (!n) {
            return std::unexpected(n.error());
        }
        const size_t received = std::min(*n, wanted);
        bytes.insert(bytes.end(), reply.begin(), reply.begin() + received);
        if (received < wanted) {
            failed_exchange_ = FAILED_EXCHANGE_IN_FLAG | command.front();
            note_error(DeviceError::CommunicationFailed);
            return std::unexpected(DeviceError::CommunicationFailed);
        }
    }
    return bytes.size() == end;
}

UsbDevice::Result UsbDevice::triggered_acquisition_loop(std::stop_token stop, uint64_t sequence) {
#if defined(_WIN32) && defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
    FirstPollTimer timer;
#endif
    std::vector<uint8_t> bytes;
    const auto start = std::chrono::steady_clock::now();
    while (!stop.stop_requested() && acquiring_) {
        {
            std::scoped_lock io(io_mutex_);
            auto result = acknowledge(protocol::encode_start_capture(AcquisitionMode::Triggered));
            if (result) {
                result = acknowledge(protocol::encode_trigger_enable());
            }
            if (!result) {
                return result;
            }
        }
        constexpr auto AUTO_TRIGGER_DELAY = 500ms;
        constexpr auto TRIGGER_POLL_INTERVAL = 5ms;
        constexpr int TRIGGER_POLL_TIMEOUT_MS = 200;
        const auto auto_deadline = transport_->monotonic_now() + AUTO_TRIGGER_DELAY;
        bool force_sent = false;
#if defined(_WIN32) && defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
        bool first_wait = true;
#endif
        while (!stop.stop_requested() && acquiring_) {
            std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
            {
                std::scoped_lock io(io_mutex_);
                if (auto ping = keepalive_if_due(); !ping) {
                    return ping;
                }
                auto size = exchange(protocol::encode_poll_capture(), reply, protocol::CAPTURE_POLL_REPLY_BYTES, TRIGGER_POLL_TIMEOUT_MS);
                if (!size) {
                    return std::unexpected(size.error());
                }
                if (*size != protocol::CAPTURE_POLL_REPLY_BYTES ||
                    reply[0] != static_cast<uint8_t>(protocol::CommandOpcode::PollCapture)) {
                    return std::unexpected(DeviceError::CommunicationFailed);
                }
                if (reply[1] == 0 && trigger_config_.auto_trigger && !force_sent &&
                    transport_->monotonic_now() >= auto_deadline && !stop.stop_requested() && acquiring_) {
                    if (auto forced =
                            acknowledge(protocol::encode_force_trigger());
                        !forced) {
                        return forced;
                    }
                    force_sent = true;
                }
            }
            if (protocol::decode_poll_capture_response(
                    std::span(reply).first(protocol::CAPTURE_POLL_REPLY_BYTES))) {
                break;
            }
#if defined(_WIN32) && defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
            // Recheck a prompt trigger without increasing the sustained idle polling rate.
            if (std::exchange(first_wait, false) && timer.wait()) {
                continue;
            }
#endif
            std::this_thread::sleep_for(TRIGGER_POLL_INTERVAL);
        }
        if (stop.stop_requested() || !acquiring_) {
            break;
        }
        bytes.clear();
        unsigned complete_banks = 0;
        {
            // The physical trace drains both bank cursors without intervening commands.
            std::scoped_lock io(io_mutex_);
            for (uint8_t bank : {2, 3}) {
                if (stop.stop_requested()) {
                    break;
                }
                auto result = append_bank(bank, bytes, stop);
                if (!result) {
                    unpublished_stream_bytes_ = bytes.size();
                    return std::unexpected(result.error());
                }
                if (!*result) {
                    break;
                }
                ++complete_banks;
            }
        }
        if (complete_banks != 2 || session_error_ != DeviceError::None) {
            if (session_error_ != DeviceError::None) {
                unpublished_stream_bytes_ = bytes.size();
            } else {
                cancelled_window_bytes_ = bytes.size();
            }
            break;
        }
        auto result = publish(bytes, sequence++, AcquisitionMode::Triggered, start);
        if (!result) {
            // Both bank replies have been consumed. A bad window can be
            // skipped without losing sync with the next arm command.
            if (result.error() == DeviceError::InvalidAdcData || result.error() == DeviceError::CommunicationFailed) {
                last_discarded_sequence_ = sequence - 1;
                ++discarded_windows_;
                continue;
            }
            unpublished_stream_bytes_ = bytes.size();
            return result;
        }
    }
    return {};
}

UsbDevice::Result UsbDevice::apply_position(const std::array<uint8_t, protocol::HORIZONTAL_TRIGGER_COMMAND_BYTES>& position) {
    if (applied_position_ == position) {
        return {};
    }
    auto result = acknowledge(position);
    if (result) {
        applied_position_ = position;
    }
    return result;
}

UsbDevice::Result UsbDevice::start_continuous(AcquisitionMode mode, std::stop_token stop) {
    const bool scan = mode == AcquisitionMode::Scan;
    std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
    {
        std::scoped_lock io(io_mutex_);
        Result result{};
        if (scan) {
            result = apply_position(protocol::encode_set_h_trig_pos(0, 1, 1));
        }
        if (!scan) {
            constexpr auto ROLL_STARTUP_SETTLE = 10ms;
            std::this_thread::sleep_for(ROLL_STARTUP_SETTLE);
        }
        if (result) {
            result = ping();
        }
        if (result) {
            result = acknowledge(protocol::encode_start_capture(mode));
        }
        if (result && scan) {
            result = acknowledge(protocol::encode_start_temperature());
            if (result) {
                auto n = exchange(protocol::encode_read_temperature(), reply, protocol::TEMPERATURE_REPLY_BYTES);
                if (!n) {
                    return std::unexpected(n.error());
                }
                if (*n != protocol::TEMPERATURE_REPLY_BYTES) {
                    return std::unexpected(DeviceError::CommunicationFailed);
                }
            }
        }
        if (result) {
            result = acknowledge(protocol::encode_trigger_enable());
        }
        if (!result) {
            return result;
        }
    }
    if (scan) {
        // The original sends C2 about 1.87 s after C0 even when A5 still
        // reports zero. See the Scan startup trace in usb-protocol.md.
        constexpr auto SCAN_FORCE_TRIGGER_DELAY = 1870ms;
        constexpr auto SCAN_STARTUP_POLL_INTERVAL = 10ms;
        const auto deadline = std::chrono::steady_clock::now() + SCAN_FORCE_TRIGGER_DELAY;
        while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
            {
                std::scoped_lock io(io_mutex_);
                if (auto result = ping(); !result) {
                    return result;
                }
                auto n = exchange(protocol::encode_poll_capture(), reply, protocol::CAPTURE_POLL_REPLY_BYTES);
                if (!n) {
                    return std::unexpected(n.error());
                }
                if (*n != protocol::CAPTURE_POLL_REPLY_BYTES ||
                    reply[0] != static_cast<uint8_t>(protocol::CommandOpcode::PollCapture)) {
                    return std::unexpected(DeviceError::CommunicationFailed);
                }
            }
            std::this_thread::sleep_for(SCAN_STARTUP_POLL_INTERVAL);
        }
    }
    if (stop.stop_requested()) {
        return {};
    }
    std::scoped_lock io(io_mutex_);
    return acknowledge(protocol::encode_force_trigger());
}

UsbDevice::Result UsbDevice::continuous_acquisition_loop(AcquisitionMode mode, std::stop_token stop, uint64_t first_sequence) {
    const auto started = start_continuous(mode, stop);
    if (!started) {
        return started;
    }
    const bool scan = mode == AcquisitionMode::Scan;
    const auto query = scan ? protocol::encode_query_scan_count() : protocol::encode_query_roll_count();
    const auto drain = scan ? protocol::encode_drain_scan_chunk() : protocol::encode_drain_roll_chunk();
    const auto start = std::chrono::steady_clock::now();
    constexpr int CONTINUOUS_TRANSFER_TIMEOUT_MS = 200;
    const auto measure_exchange = [&](auto command, auto &reply, size_t minimum,
                                      std::atomic<uint64_t> &count,
                                      std::atomic<uint64_t> &maximum) {
        if (!usb_timing_enabled_) {
            return exchange(command, reply, minimum, CONTINUOUS_TRANSFER_TIMEOUT_MS);
        }
        const auto began = std::chrono::steady_clock::now();
        auto result = exchange(command, reply, minimum, CONTINUOUS_TRANSFER_TIMEOUT_MS);
        const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - began).count());
        if (elapsed > maximum.load(std::memory_order_relaxed)) {
            maximum.store(elapsed, std::memory_order_relaxed);
        }
        count.fetch_add(1, std::memory_order_relaxed);
        return result;
    };
    size_t row_width;
    {
        std::scoped_lock io(io_mutex_);
        const auto lanes = std::count_if(channels_config_.begin(), channels_config_.end(),
                                         [](const auto& ch) { return ch.enabled; });
        row_width = 2 * protocol::continuous_row_words(mode, lanes);
    }
    if (row_width == 0) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    std::vector<uint8_t> bytes;
    uint64_t sequence = first_sequence;
    bool scan_has_data = false;
    while (!stop.stop_requested() && acquiring_) {
        size_t announced = 0;
        {
            std::scoped_lock io(io_mutex_);
            std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
            if (auto result = ping(); !result) {
                return result;
            }
            if (scan && !scan_has_data) {
                auto n = exchange(protocol::encode_poll_capture(), reply, protocol::CAPTURE_POLL_REPLY_BYTES, CONTINUOUS_TRANSFER_TIMEOUT_MS);
                if (!n) {
                    return std::unexpected(n.error());
                }
                if (*n != protocol::CAPTURE_POLL_REPLY_BYTES ||
                    reply[0] != static_cast<uint8_t>(protocol::CommandOpcode::PollCapture)) {
                    return std::unexpected(DeviceError::CommunicationFailed);
                }
            }
            auto n = measure_exchange(query, reply, 2, continuous_queries_, max_continuous_query_ns_);
            if (!n) {
                return std::unexpected(n.error());
            }
            if (*n != 2) {
                return std::unexpected(DeviceError::CommunicationFailed);
            }
            size_t remaining = protocol::decode_roll_count_response(reply);
            if (scan && remaining && !first_nonzero_scan_count_.load()) {
                first_nonzero_scan_count_ = static_cast<uint16_t>(remaining);
            }
            if (scan && remaining > reply.size()) {
                last_oversize_scan_count_ = static_cast<uint16_t>(remaining);
                // The vendor DLL bounds a Scan window at 8000 bytes.
                constexpr int MAX_SCAN_WINDOW_BYTES = 8000;
                if (remaining > MAX_SCAN_WINDOW_BYTES) {
                    return std::unexpected(DeviceError::BufferOverflow);
                }
                // The observed 0x0BB0 startup indication cleared on one CA.
                // Its first packet has not been established as acquired samples.
                if (remaining == 0x0BB0 && !scan_has_data && bytes.empty()) {
                    n = measure_exchange(drain, reply, reply.size(), continuous_drains_, max_continuous_drain_ns_);
                    if (!n) {
                        return std::unexpected(n.error());
                    }
                    if (quarantined_scan_packets_.fetch_add(1)) {
                        return std::unexpected(DeviceError::BufferOverflow);
                    }
                    last_discarded_sequence_ = sequence++;
                    ++discarded_windows_;
                    remaining = 0;
                }
            }
            announced = remaining;
            // On stop, finish a partial row using this announced window.
            // Stop at an aligned packet boundary or the end of this count.
            while (remaining && (!stop.stop_requested() || bytes.size() % row_width != 0)) {
                const size_t wanted = std::min(remaining, reply.size());
                n = measure_exchange(drain, reply, reply.size(), continuous_drains_, max_continuous_drain_ns_);
                // exchange latches the error and stops acquisition. Publish
                // validated rows from earlier replies before exiting the worker.
                if (!n) {
                    break;
                }
                bytes.insert(bytes.end(), reply.begin(), reply.begin() + wanted);
                unpublished_stream_bytes_ = bytes.size();
                remaining -= wanted;
            }
        }
        // A stop may arrive during the final USB read. Deliver complete rows
        // already received before the worker joins and the recorder drains.
        const size_t complete = bytes.size() - bytes.size() % row_width;
        if (complete) {
            auto result = publish(std::span(bytes).first(complete), sequence++, mode, start);
            if (!result) {
                return result;
            }
            scan_has_data = scan;
            bytes.erase(bytes.begin(), bytes.begin() + complete);
            unpublished_stream_bytes_ = bytes.size();
        }
        // Let the Scan FIFO accumulate rows even after a successful read.
        // Polling immediately in that case repeatedly publishes tiny blocks.
        // In Roll, a count that fit in one packet means the FIFO fills slower
        // than we poll. Waiting 30 ms before the next poll halved CPU and USB
        // round trips on a Pi 4 (indexes 8-10) with identical delivered rates.
        // Larger counts are drained back to back so a fast stream never waits.
        constexpr auto SCAN_OR_EMPTY_STREAM_POLL_INTERVAL = 10ms;
        constexpr auto ROLL_LOW_BACKLOG_POLL_INTERVAL = 30ms;
        if ((scan || !complete) && !stop.stop_requested() && acquiring_) {
            std::this_thread::sleep_for(SCAN_OR_EMPTY_STREAM_POLL_INTERVAL);
        } else if (announced <= protocol::USB_BULK_PACKET_BYTES && !stop.stop_requested() && acquiring_) {
            std::this_thread::sleep_for(ROLL_LOW_BACKLOG_POLL_INTERVAL);
        }
    }
    return {};
}

UsbDevice::Result UsbDevice::publish(std::span<const uint8_t> bytes, uint64_t sequence,
        AcquisitionMode mode, std::chrono::steady_clock::time_point start) {
    const auto arrival = std::chrono::steady_clock::now();
    core::SampleBatch batch{};
    std::array<uint8_t, protocol::ANALOG_INPUT_CHANNELS> active_indices{};
    size_t active_count = 0;
    std::array<core::ChannelTransform, protocol::ANALOG_INPUT_CHANNELS> transforms;
    core::SampleRateCode rate;
    {
        std::scoped_lock io(io_mutex_);
        rate = sample_rate_;
        for (uint8_t ch = 0; ch < channels_config_.size(); ++ch) {
            if (channels_config_[ch].enabled) {
                active_indices[active_count++] = ch;
                transforms[ch] = calibrated_transform(ch);
            }
        }
    }
    const auto active = std::span<const uint8_t>(active_indices).first(active_count);
    if (active.empty()) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    if (mode == AcquisitionMode::Triggered) {
        const auto width = protocol::triggered_scan_width(rate, static_cast<uint8_t>(active.size()));
        if (bytes.size() < static_cast<unsigned>(protocol::ADC_SAMPLE_WORD_BYTES) * width ||
            bytes.size() % protocol::ADC_SAMPLE_WORD_BYTES) {
            return std::unexpected(DeviceError::CommunicationFailed);
        }
        // In peak-rate six-lane captures, stale bank contents can include
        // non-ADC words. Check the wire data before decoding masks those bits.
        if (width == 6 && rate == core::SampleRateCode::Rate_2_4MSa) {
            for (size_t i = 1; i < bytes.size(); i += protocol::ADC_SAMPLE_WORD_BYTES) {
                if (bytes[i] & 0xf0) {
                    return std::unexpected(DeviceError::InvalidAdcData);
                }
            }
        }
        const size_t complete_bytes = bytes.size() - bytes.size() % (protocol::ADC_SAMPLE_WORD_BYTES * width);
        // At 0x12 and 0x13, full windows with four or more lanes end with stale scans.
        const size_t decoded_bytes = complete_bytes - protocol::ADC_SAMPLE_WORD_BYTES * width *
            protocol::triggered_stale_final_scans(rate, width, bytes.size());
        protocol::deinterleave_triggered_samples(bytes.first(decoded_bytes), active, batch.raw_channels, rate);
        if (complete_bytes < bytes.size()) {
            batch.physical_scan_width = width;
        }
        // A 4000-word capture with six physical lanes ends four words into the final scan.
        for (size_t i = complete_bytes; i < bytes.size(); i += protocol::ADC_SAMPLE_WORD_BYTES) {
            batch.trailing_adc_words.push_back(
                (bytes[i] | (bytes[i + 1] << 8)) & protocol::ADC_SAMPLE_WORD_MASK);
        }
        batch.sample_rate_hz = protocol::triggered_channel_rate_hz(rate, static_cast<uint8_t>(active.size()));
    } else {
        protocol::deinterleave_continuous_samples(mode, bytes, active, batch.raw_channels);
        batch.sample_rate_hz = protocol::continuous_channel_rate_hz(mode, rate, active.size());
        // Roll/Scan report bytes ready, without a hardware timestamp for the first row.
        batch.time_quality = core::TimeQuality::HostMonotonic;
    }
    batch.sequence_id = sequence;
    batch.timestamp_seconds = std::chrono::duration<double>(arrival - start).count();
    batch.host_arrival_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        arrival.time_since_epoch()).count();
    for (uint8_t ch : active) {
        batch.transforms[ch] = transforms[ch];
        if (samples_ == Samples::RawOnly) {
            continue;
        }
        core::convert_adc_to_physical(batch.raw_channels[ch], batch.transforms[ch], batch.channels[ch]);
        if (samples_ == Samples::VoltsOnly) {
            batch.raw_channels[ch].clear();
        }
    }
    DataCallback callback;
    {
        std::scoped_lock lock(config_mutex_);
        callback = data_callback_;
    }
    if (callback) {
        delivering_device = this;
        try { callback(batch); }
        catch (...) {
            delivering_device = nullptr;
            return std::unexpected(DeviceError::IoError);
        }
        delivering_device = nullptr;
    }
    return {};
}

core::ChannelTransform UsbDevice::channel_transform(uint8_t channel) const {
    std::scoped_lock io(io_mutex_);
    return calibrated_transform(channel);
}

core::ChannelTransform UsbDevice::calibrated_transform(uint8_t channel) const {
    const auto& config = channels_config_.at(channel);
    return calibration_ ? calibration_->transform(config, channel) : core::ChannelTransform::from_config(config);
}

UsbDevice::Result UsbDevice::set_calibration(const Calibration& profile) {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }
    if (acquiring_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    for (size_t range = 0; range < profile.zero.size(); ++range) {
        for (size_t channel = 0; channel < profile.zero[range].size(); ++channel) {
            const float zero = profile.zero[range][channel];
            const float gain = profile.gain[range][channel];
            if (!(zero >= Calibration::minimum_zero && zero <= Calibration::maximum_zero &&
                  gain >= Calibration::minimum_gain && gain <= Calibration::maximum_gain) ||
                !profile.curves[range][channel].valid()) {
                return std::unexpected(DeviceError::InvalidParameter);
            }
        }
    }
    const auto identity = calibration_identity(profile.device_id.starts_with("factory:"));
    if (!identity || *identity != profile.device_id) {
        return std::unexpected(identity ? DeviceError::DeviceNotFound : identity.error());
    }
    calibration_ = profile;
    applied_trigger_level_.reset();
    return {};
}

std::expected<UsbDevice::Calibration, DeviceError> UsbDevice::calibrate_zero(std::stop_token stop) {
    Calibration profile;
    const auto measured = measure_calibration(CALIBRATION_RANGES, true, profile.device_id, stop);
    if (!measured) {
        return std::unexpected(measured.error());
    }
    for (size_t range = 0; range < profile.zero.size(); ++range) {
        for (size_t channel = 0; channel < profile.zero[range].size(); ++channel) {
            const auto zero = std::trunc((*measured)[range].mean[channel]);
            if (zero < Calibration::minimum_zero || zero > Calibration::maximum_zero) {
                return std::unexpected(DeviceError::InvalidAdcData);
            }
            profile.zero[range][channel] = zero;
        }
        profile.gain[range].fill(1.0F);
    }
    return profile;
}

UsbDevice::Result UsbDevice::calibrate_point(Calibration& profile, uint8_t channel,
        core::VoltageRange range, double reference_volts, std::stop_token stop) {
    if (channel >= protocol::ANALOG_INPUT_CHANNELS || profile.device_id.empty() ||
        std::ranges::find(CALIBRATION_RANGES, range) == CALIBRATION_RANGES.end() ||
        !std::isfinite(reference_volts) || reference_volts == 0.0 ||
        std::abs(reference_volts) >= core::range_span_volts(range) / 2) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    const auto ranges = std::span(&range, 1);
    const auto ground = measure_calibration(ranges, true, profile.device_id, stop);
    if (!ground) {
        return std::unexpected(ground.error());
    }
    const auto signal = measure_calibration(ranges, false, profile.device_id, stop);
    if (!signal) {
        return std::unexpected(signal.error());
    }
    const auto& window = signal->front();
    const auto zero = std::trunc(ground->front().mean[channel]);
    const auto counts = static_cast<float>(window.mean[channel] - zero);
    constexpr float MIN_REFERENCE_DISTANCE_CODES = 32;
    constexpr float MIN_SIGNAL_TO_SPREAD = 4;
    if (!(zero >= Calibration::minimum_zero && zero <= Calibration::maximum_zero) ||
        window.minimum[channel] == 0 || window.maximum[channel] >= core::MAX_RAW_ADC_CODE ||
        std::abs(counts) < MIN_REFERENCE_DISTANCE_CODES ||
        std::abs(counts) < MIN_SIGNAL_TO_SPREAD * (window.maximum[channel] - window.minimum[channel])) {
        return std::unexpected(DeviceError::InvalidAdcData);
    }
    auto& saved = profile.curves[static_cast<uint8_t>(range) - 1U][channel];
    auto candidate = saved;
    if (candidate.size == 0) {
        candidate.points[candidate.size++] = {};
    }
    const auto end = candidate.points.begin() + candidate.size;
    auto point = std::lower_bound(candidate.points.begin(), end, static_cast<float>(reference_volts),
        [](const core::VoltageCurve::Point& entry, float volts) { return entry.volts < volts; });
    if (point == end || point->volts != static_cast<float>(reference_volts)) {
        if (candidate.size == candidate.capacity) {
            return std::unexpected(DeviceError::InvalidParameter);
        }
        std::move_backward(point, end, end + 1);
        ++candidate.size;
    }
    *point = {counts, static_cast<float>(reference_volts)};
    if (!candidate.valid()) {
        return std::unexpected(DeviceError::InvalidAdcData);
    }
    saved = candidate;
    return {};
}

UsbDevice::Result UsbDevice::calibrate_amplitude(Calibration& profile, uint8_t channel,
        core::VoltageRange range, double reference_volts, std::stop_token stop) {
    if (channel >= protocol::ANALOG_INPUT_CHANNELS || std::ranges::find(CALIBRATION_RANGES, range) == CALIBRATION_RANGES.end() ||
        !std::isfinite(reference_volts) || reference_volts == 0 ||
        std::abs(reference_volts) >= core::range_span_volts(range) / 2) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    if (profile.device_id.empty()) {
        return std::unexpected(DeviceError::InvalidParameter);
    }
    const auto measured = measure_calibration(std::span(&range, 1), false, profile.device_id, stop);
    if (!measured) {
        return std::unexpected(measured.error());
    }
    const auto range_index = static_cast<uint8_t>(range) - 1U;
    const auto& window = measured->front();
    const double delta = window.mean[channel] - profile.zero[range_index][channel];
    constexpr double MIN_REFERENCE_DISTANCE_CODES = 32;
    constexpr double MIN_SIGNAL_TO_SPREAD = 4;
    if (window.minimum[channel] <= 0 || window.maximum[channel] >= core::MAX_RAW_ADC_CODE ||
        std::abs(delta) < MIN_REFERENCE_DISTANCE_CODES ||
        std::abs(delta) < MIN_SIGNAL_TO_SPREAD * (window.maximum[channel] - window.minimum[channel])) {
        return std::unexpected(DeviceError::InvalidAdcData);
    }
    const auto gain = reference_volts / (delta * core::volts_per_lsb(range));
    if (!(gain >= Calibration::minimum_gain && gain <= Calibration::maximum_gain)) {
        return std::unexpected(DeviceError::InvalidAdcData);
    }
    profile.gain[range_index][channel] = static_cast<float>(gain);
    return {};
}

std::expected<UsbDevice::CalibrationWindows, DeviceError> UsbDevice::measure_calibration(
        std::span<const core::VoltageRange> ranges, bool grounded, std::string& identity, std::stop_token stop) {
    if (delivering_device == this) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    std::scoped_lock lifecycle(lifecycle_mutex_);
    if (acquiring_ || generator_running_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    join_acquisition();
    std::scoped_lock io(io_mutex_);
    if (!is_connected() || !applied_) {
        return std::unexpected(DeviceError::InvalidState);
    }
    if (stop.stop_requested()) {
        return std::unexpected(DeviceError::OperationCancelled);
    }
    auto actual = calibration_identity(identity.starts_with("factory:"));
    if (!actual || (!identity.empty() && identity != *actual)) {
        return std::unexpected(actual ? DeviceError::DeviceNotFound : actual.error());
    }
    identity = std::move(*actual);

    const auto previous = *applied_;
    const auto previous_position = applied_position_;
    const auto previous_trigger_info = applied_trigger_info_;
    const auto count = protocol::encode_set_channel_count(protocol::ANALOG_INPUT_CHANNELS, CALIBRATION_RATE);
    std::array<bool, protocol::ANALOG_INPUT_CHANNELS> all{};
    all.fill(true);
    const auto mask = protocol::encode_set_channel_open(all);
    const auto rate = protocol::encode_set_sample_rate(CALIBRATION_RATE);
    const auto trigger = protocol::encode_set_trigger_info(0, 0);
    const auto position = protocol::triggered_position(CALIBRATION_RATE, protocol::ANALOG_INPUT_CHANNELS, 50);
    applied_.reset();
    applied_position_.reset();
    applied_trigger_info_.reset();
    applied_trigger_level_.reset();

    const auto measure = [&]() -> std::expected<CalibrationWindows, DeviceError> {
        if (grounded) {
            ground_unconfirmed_ = true;
            if (const auto result = acknowledge(protocol::encode_set_gnd()); !result) {
                return std::unexpected(result.error());
            }
        }
        for (const auto command : std::array<std::span<const uint8_t>, 5>{count, mask, rate, trigger, position}) {
            if (const auto result = acknowledge(command); !result) {
                return std::unexpected(result.error());
            }
        }
        CalibrationWindows windows{};
        for (size_t index = 0; index < ranges.size(); ++index) {
            if (stop.stop_requested()) {
                return std::unexpected(DeviceError::OperationCancelled);
            }
            std::array<core::VoltageRange, protocol::ANALOG_INPUT_CHANNELS> channel_ranges{};
            channel_ranges.fill(ranges[index]);
            if (const auto result = ping(); !result) {
                return std::unexpected(result.error());
            }
            if (const auto result = acknowledge(protocol::encode_set_channel_volt(channel_ranges)); !result) {
                return std::unexpected(result.error());
            }
            auto window = capture_calibration_window(stop);
            if (!window) {
                return std::unexpected(window.error());
            }
            windows[index] = *window;
        }
        return windows;
    };

    auto windows = measure();
    if (grounded) {
        const auto exit_gnd = protocol::encode_exit_gnd();
        if (session_error_ != DeviceError::None) {
            // A pending reply prevents validation of another exchange. Attempt to
            // release GND, then keep the transport invalid until it is reopened.
            (void)transport_->write_bulk(exit_gnd, DEFAULT_COMMAND_TIMEOUT_MS);
            return std::unexpected(session_error_.load());
        }
        if (const auto result = acknowledge(exit_gnd); !result) {
            return std::unexpected(result.error());
        }
        ground_unconfirmed_ = false;
    }
    for (const auto command : std::array<std::span<const uint8_t>, 4>{
             previous.count, previous.mask, previous.rate, previous.ranges}) {
        if (const auto result = acknowledge(command); !result) {
            return std::unexpected(result.error());
        }
    }
    if (previous_position) {
        if (const auto result = apply_position(*previous_position); !result) {
            return std::unexpected(result.error());
        }
    }
    if (previous_trigger_info) {
        if (const auto result = acknowledge(*previous_trigger_info); !result) {
            return std::unexpected(result.error());
        }
        applied_trigger_info_ = previous_trigger_info;
    }
    applied_ = previous;
    return windows;
}

std::expected<UsbDevice::CalibrationWindow, DeviceError> UsbDevice::capture_calibration_window(std::stop_token stop) {
    if (const auto result = acknowledge(protocol::encode_start_capture(AcquisitionMode::Triggered)); !result) {
        return std::unexpected(result.error());
    }
    std::this_thread::sleep_for(5ms);
    if (const auto result = acknowledge(protocol::encode_trigger_enable()); !result) {
        return std::unexpected(result.error());
    }
    std::this_thread::sleep_for(5ms);
    if (const auto result = acknowledge(protocol::encode_force_trigger()); !result) {
        return std::unexpected(result.error());
    }
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    for (;;) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return std::unexpected(DeviceError::Timeout);
        }
        if (const auto result = keepalive_if_due(); !result) {
            return std::unexpected(result.error());
        }
        std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
        auto size = exchange(protocol::encode_poll_capture(), reply, protocol::CAPTURE_POLL_REPLY_BYTES);
        if (!size) {
            return std::unexpected(size.error());
        }
        if (*size != protocol::CAPTURE_POLL_REPLY_BYTES ||
            reply[0] != static_cast<uint8_t>(protocol::CommandOpcode::PollCapture)) {
            return std::unexpected(DeviceError::CommunicationFailed);
        }
        if (protocol::decode_poll_capture_response(std::span(reply).first(*size))) {
            break;
        }
        if (stop.stop_requested()) {
            return std::unexpected(DeviceError::OperationCancelled);
        }
        std::this_thread::sleep_for(5ms);
    }
    // Consume both banks once ready, even when cancellation arrives mid-window.
    std::vector<uint8_t> bytes;
    for (uint8_t bank : {2, 3}) {
        const auto received = append_bank(bank, bytes, {});
        if (!received || !*received) {
            return std::unexpected(received ? DeviceError::CommunicationFailed : received.error());
        }
    }
    if (stop.stop_requested()) {
        return std::unexpected(DeviceError::OperationCancelled);
    }
    constexpr size_t CHANNELS = protocol::ANALOG_INPUT_CHANNELS;
    constexpr size_t BYTES_PER_WORD = sizeof(core::RawSample);
    if (bytes.size() != CHANNELS * CALIBRATION_POINTS_PER_CHANNEL * BYTES_PER_WORD) {
        return std::unexpected(DeviceError::InvalidAdcData);
    }
    CalibrationWindow window{};
    window.minimum.fill(core::MAX_RAW_ADC_CODE);
    for (size_t sample = 0; sample < CALIBRATION_POINTS_PER_CHANNEL; ++sample) {
        for (size_t channel = 0; channel < CHANNELS; ++channel) {
            const auto at = (sample * CHANNELS + channel) * BYTES_PER_WORD;
            const auto code = static_cast<float>(bytes[at] | (bytes[at + 1] << 8));
            if (code > core::MAX_RAW_ADC_CODE) {
                return std::unexpected(DeviceError::InvalidAdcData);
            }
            window.mean[channel] += code;
            window.minimum[channel] = std::min(window.minimum[channel], code);
            window.maximum[channel] = std::max(window.maximum[channel], code);
        }
    }
    for (auto& mean : window.mean) {
        mean /= CALIBRATION_POINTS_PER_CHANNEL;
    }
    return window;
}

std::expected<UsbDevice::FactoryCalibration, DeviceError> UsbDevice::read_factory_calibration() {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }
    if (acquiring_) {
        return std::unexpected(DeviceError::DeviceBusy);
    }
    return read_factory_calibration_locked();
}

std::expected<std::string, DeviceError> UsbDevice::calibration_identity(bool use_factory_tables) {
    if (const auto* usb = dynamic_cast<const UsbTransport*>(transport_.get()); usb && !use_factory_tables) {
        const auto serial = usb->serial_number();
        if (!serial.empty()) {
            return "serial:" + serial;
        }
    }
    const auto tables = read_factory_calibration_locked();
    if (!tables) {
        return std::unexpected(tables.error());
    }
    std::string identity = "factory:";
    constexpr std::string_view HEX = "0123456789abcdef";
    for (const auto bank : {std::span<const uint8_t>(tables->offset_bytes),
                            std::span<const uint8_t>(tables->amplitude_bytes)}) {
        for (const auto byte : bank) {
            identity += HEX[byte >> 4];
            identity += HEX[byte & 0x0f];
        }
    }
    return identity;
}

std::expected<UsbDevice::FactoryCalibration, DeviceError> UsbDevice::read_factory_calibration_locked() {
    FactoryCalibration calibration;
    const auto offsets = std::span(calibration.offset_bytes);
    const auto amplitude = std::span(calibration.amplitude_bytes);
    using protocol::CommandOpcode;
    constexpr std::array commands{
        static_cast<uint8_t>(CommandOpcode::ReadCalDataBank1),
        static_cast<uint8_t>(CommandOpcode::ReadCalDataBank2),
        static_cast<uint8_t>(CommandOpcode::ReadAmpCalBank1),
        static_cast<uint8_t>(CommandOpcode::ReadAmpCalBank2),
        static_cast<uint8_t>(CommandOpcode::ReadAmpCalBank3),
    };
    constexpr auto PACKET_BYTES = protocol::USB_BULK_PACKET_BYTES;
    const std::array<std::span<uint8_t>, commands.size()> blocks{
        offsets.first<PACKET_BYTES>(), offsets.last<PACKET_BYTES>(), amplitude.first<PACKET_BYTES>(),
        amplitude.subspan<PACKET_BYTES, PACKET_BYTES>(), amplitude.last<protocol::AMPLITUDE_TAIL_READ_BYTES>()
    };
    for (size_t index = 0; index < commands.size(); ++index) {
        const auto result = exchange(std::span(commands).subspan(index, 1), blocks[index], blocks[index].size());
        if (!result) {
            return std::unexpected(result.error());
        }
    }
    return calibration;
}

std::expected<double, DeviceError> UsbDevice::read_temperature() {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }
    auto ack = acknowledge(protocol::encode_start_temperature());
    if (!ack) {
        return std::unexpected(ack.error());
    }
    std::array<uint8_t, protocol::TEMPERATURE_REPLY_BYTES> reply{};
    auto n = exchange(protocol::encode_read_temperature(), reply, reply.size());
    if (!n) {
        return std::unexpected(n.error());
    }
    return protocol::decode_temperature_response(reply);
}

std::expected<protocol::ArmVersion, DeviceError> UsbDevice::read_arm_version() {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }
    std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
    auto n = exchange(protocol::encode_get_arm_version(), reply, protocol::ARM_VERSION_REPLY_BYTES);
    if (!n) {
        return std::unexpected(n.error());
    }
    auto result = protocol::decode_arm_version_response(std::span(reply).first(*n));
    if (!result) {
        note_error(result.error());
    }
    if (result) {
        firmware_version_ =
            std::to_string(result->major) + "." + std::to_string(result->minor);
    }
    return result;
}

std::expected<uint16_t, DeviceError> UsbDevice::read_cal_temperature() {
    std::scoped_lock io(io_mutex_);
    if (!is_connected()) {
        return std::unexpected(DeviceError::InvalidState);
    }
    std::array<uint8_t, 2> reply{};
    auto n = exchange(protocol::encode_get_cal_temperature(), reply, reply.size());
    if (!n) {
        return std::unexpected(n.error());
    }
    return protocol::decode_cal_temperature_response(reply);
}
} // namespace hantek::backends
