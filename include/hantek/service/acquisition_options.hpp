#pragma once
// Typed options of one acquisition run. The headless CLI parses them from its
// arguments; the local service fills them from its confirmed configuration.
#include "hantek/core/types.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace hantek::service {

struct AcquisitionOptions {
    std::string device_type = "sim";             // "sim" or "usb"
    std::string output_path = "capture.lsrec";
    double duration_sec = 5.0;                   // 0 = until stopped
    uint64_t max_samples = 0;
    bool rate_specified = false;
    core::SampleRateCode rate_code = core::SampleRateCode::Rate_200kSa;
    int channel_count = 4;
    bool count_specified = false;
    uint8_t channel_mask = 0;                    // 0 = first channel_count inputs
    std::array<core::ChannelConfig, 8> channel_settings{};
    std::array<core::PhysicalUnit, 8> probe_units{};
    uint8_t ranges_specified = 0;
    uint8_t inverted_channels_mask = 0;
    std::string acq_mode_str = "triggered";      // "triggered", "roll" or "scan"
    std::string trigger;                         // "", "auto" or "normal"
    std::optional<core::TriggerSlope> trigger_edge;
    std::optional<unsigned> trigger_channel;     // 1..8
    std::optional<float> trigger_level;
    std::optional<unsigned> pre_trigger;
    recording::SampleStorageFormat storage = recording::SampleStorageFormat::Float32_Volts;
    bool verify_after_run = false;
    recording::CaptureCreation creation = recording::CaptureCreation::Exclusive;
    bool describe_rate = false;
    bool usb_timing = false;
    bool single_mode = false;
    bool record = true;
    bool write_trailer = true;
    bool sync_on_close = false;
    uint64_t rotate_bytes = 0;
    uint64_t rotate_seconds = 0;
    std::optional<uint64_t> disk_reserve_bytes;
    std::optional<float> sim_ch1_hz;
    recording::QueueOverflowPolicy queue_policy = recording::QueueOverflowPolicy::StopOnOverflow;
    uint64_t queue_blocks = recording::RecordingQueue::default_capacity;
    uint64_t flush_ms = static_cast<uint64_t>(recording::RecordingQueue::default_flush_interval.count());
};

} // namespace hantek::service
