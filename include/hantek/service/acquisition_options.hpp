#pragma once
// Typed options of one acquisition run. The headless CLI parses them from its
// arguments; the local service fills them from its confirmed configuration.
#include "hantek/core/types.hpp"
#include "hantek/calibration/usb_profile.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <array>
#include <charconv>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>

namespace hantek::service {

struct AcquisitionOptions {
    static constexpr int CHANNEL_SLOTS = static_cast<int>(core::SampleBatch::CHANNEL_SLOTS);
    static constexpr int MAX_RECORDING_FLUSH_MS = 60'000;
    static constexpr double DEFAULT_DURATION_S = 5.0;

    std::string device_type = "sim";             // "sim" or "usb"
    std::string output_path = "capture.lsrec";
    std::optional<calibration::UsbProfile> usb_calibration;
    double duration_sec = DEFAULT_DURATION_S;    // 0 = until stopped
    uint64_t max_samples = 0;
    bool rate_specified = false;
    core::SampleRateCode rate_code = core::SampleRateCode::Rate_200kSa;
    int channel_count = 4;
    bool count_specified = false;
    uint8_t channel_mask = 0;                    // 0 = first channel_count inputs
    std::array<core::ChannelConfig, CHANNEL_SLOTS> channel_settings{};
    std::array<core::PhysicalUnit, CHANNEL_SLOTS> probe_units{};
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
    // Bytes the recording queue may hold; nullopt picks 5% of the available RAM
    // (16 MiB..512 MiB), 0 leaves only the block count as the limit.
    std::optional<uint64_t> queue_memory_bytes;
    uint64_t flush_ms = static_cast<uint64_t>(recording::RecordingQueue::default_flush_interval.count());
    uint64_t status_interval_s = 0; // 0: live line every 500 ms; N: one status line every N s
};

// Strict decimal parsing for CLI values: the whole text must be a number.
template<typename T>
inline bool parse_number(std::string_view text, T& number) {
    if (text.starts_with('+')) {
        text.remove_prefix(1);
        if (text.starts_with('-')) {
            return false;
        }
    }
    if (text.empty()) {
        return false;
    }
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end;
}

template<typename T>
inline bool parse_nonnegative(std::string_view text, T& number) {
    return !text.starts_with('-') && parse_number(text, number);
}

// What a run derives from its options once they are known to be consistent.
struct AcquisitionPlan {
    core::AcquisitionMode mode{core::AcquisitionMode::Triggered};
    bool continuous_usb{false};
    bool rotating{false};       // segment rotation or disk reserve requested
    double sample_rate{};       // aggregate (USB continuous modes: words per second)
    double channel_rate{};      // nominal per-channel rate
    uint8_t first_channel{};
    uint8_t trigger_source{};
    bool trigger_inverted{false};
};

// Validates the combination of options and derives the plan; completes the
// channel mask, channel count and rate defaults in `o`. Prints why and returns
// nullopt when the run cannot start.
std::optional<AcquisitionPlan> plan_acquisition(AcquisitionOptions& o, std::ostream& errors);
// The --describe-rate report (JSON) for a planned run.
std::string rate_description(const AcquisitionOptions& o, const AcquisitionPlan& plan);

// Fills `o` from the headless CLI arguments. Returns an exit code when the run
// must not start (invalid arguments or --help).
std::optional<int> parse_acquisition_options(int argc, char** argv, AcquisitionOptions& o, std::ostream& errors);

} // namespace hantek::service
