#pragma once
// Typed RPC contracts between librescope_acqd --serve and its clients.
//
// Requests, responses and events are plain structs described by WireFields.
// Samples travel as contiguous float32/uint16 blocks; there is no JSON or
// Base64 on this path. Field order is the wire order: append new fields only
// together with a protocol version change.
#include "hantek/calibration/probe_profile.hpp"
#include "hantek/core/errors.hpp"
#include "hantek/core/types.hpp"
#include "hantek/rpc/rpc.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// ---- domain enums on the wire ------------------------------------------------
namespace hantek::rpc {
template <> struct WireEnum<core::SignalSource> {
    static constexpr bool valid(core::SignalSource v) { return v <= core::SignalSource::MathChannel; }
};
template <> struct WireEnum<core::TimeQuality> {
    static constexpr bool valid(core::TimeQuality v) { return v <= core::TimeQuality::Unknown; }
};
template <> struct WireEnum<core::PhysicalUnit> {
    static constexpr bool valid(core::PhysicalUnit v) { return v <= core::PhysicalUnit::VoltsSquared; }
};
template <> struct WireEnum<core::VoltageRange> {
    static constexpr bool valid(core::VoltageRange v) {
        return v >= core::VoltageRange::Range_400mV && v <= core::VoltageRange::Range_20V;
    }
};
template <> struct WireEnum<core::AcquisitionMode> {
    static constexpr bool valid(core::AcquisitionMode v) {
        return v >= core::AcquisitionMode::Triggered && v <= core::AcquisitionMode::Scan;
    }
};
template <> struct WireEnum<calibration::ProbeType> {
    static constexpr bool valid(calibration::ProbeType v) { return v <= calibration::ProbeType::Custom; }
};
template <> struct WireEnum<core::DeviceError> {
    static constexpr bool valid(core::DeviceError v) {
        return v >= core::DeviceError::None && v <= core::DeviceError::DiskSpaceLow;
    }
};
} // namespace hantek::rpc

namespace hantek::service::api {

using rpc::field;

inline constexpr int ANALOG_CHANNEL_SLOTS = 8;

enum class Device : std::uint8_t { Sim = 0, Usb = 1 };
enum class Storage : std::uint8_t { Volts = 0, Raw = 1 };
enum class TriggerMode : std::uint8_t { Auto = 0, Normal = 1, Single = 2 };
enum class TriggerEdge : std::uint8_t { Rising = 0, Falling = 1 };
enum class QueuePolicy : std::uint8_t { Default = 0, Stop = 1, Drop = 2, Block = 3 };
enum class State : std::uint8_t { Idle = 0, Starting, Armed, Acquiring, Recording, Stopping, Finished, Error };
enum class GeneratorOrigin : std::uint8_t { Unknown = 0, DeviceReported = 1, InferredConfirmed = 2 };

[[nodiscard]] constexpr bool producing(State s) { return s == State::Recording || s == State::Acquiring; }
[[nodiscard]] constexpr bool active(State s) {
    return s == State::Starting || s == State::Recording || s == State::Stopping || s == State::Acquiring ||
           s == State::Armed;
}
[[nodiscard]] constexpr std::string_view to_string(State s) {
    constexpr std::array<std::string_view, 8> names{"idle", "starting", "armed", "acquiring",
                                                    "recording", "stopping", "finished", "error"};
    return names[static_cast<std::size_t>(s)];
}
// The coarse acquisition state shown by the UI.
[[nodiscard]] constexpr std::string_view acquisition_state(State s) {
    return s == State::Idle ? "ready" : s == State::Finished ? "completed" : to_string(s);
}
[[nodiscard]] constexpr std::string_view to_string(Device d) { return d == Device::Usb ? "usb" : "sim"; }
[[nodiscard]] constexpr std::string_view to_string(Storage s) { return s == Storage::Raw ? "raw" : "volts"; }
[[nodiscard]] constexpr std::string_view mode_name(core::AcquisitionMode m) {
    return m == core::AcquisitionMode::Roll ? "roll" : m == core::AcquisitionMode::Scan ? "scan" : "triggered";
}

struct TriggerSettings {
    static constexpr int MAX_PRE_TRIGGER_PERCENT = core::TriggerConfig::MAX_PRE_TRIGGER_PERCENT;

    TriggerMode mode{TriggerMode::Auto};
    TriggerEdge edge{TriggerEdge::Rising};
    std::uint8_t channel{0};             // 1..8; 0 selects the first active input
    double level_volts{0.0};
    std::uint8_t pre_trigger_percent{core::TriggerConfig::DEFAULT_PRE_TRIGGER_PERCENT};
    bool operator==(const TriggerSettings&) const = default;
};

// Complete desired acquisition configuration. The service validates it as a
// whole and keeps its previous configuration when any field is rejected.
struct AcquisitionConfig {
    static constexpr std::uint8_t DEFAULT_CHANNEL_MASK = 0x0f;

    Device device{Device::Sim};
    Storage storage{Storage::Volts};
    core::AcquisitionMode mode{core::AcquisitionMode::Triggered};
    std::uint8_t rate{3};                // index into core::selectable_sample_rates
    std::uint8_t channel_mask{DEFAULT_CHANNEL_MASK}; // bit N = CH(N+1)
    std::array<core::VoltageRange, ANALOG_CHANNEL_SLOTS> ranges{
        core::VoltageRange::Range_20V, core::VoltageRange::Range_20V, core::VoltageRange::Range_20V,
        core::VoltageRange::Range_20V, core::VoltageRange::Range_20V, core::VoltageRange::Range_20V,
        core::VoltageRange::Range_20V, core::VoltageRange::Range_20V};
    std::array<calibration::ProbeType, ANALOG_CHANNEL_SLOTS> probes{};
    std::uint8_t invert_mask{0};
    std::optional<TriggerSettings> trigger;   // USB triggered acquisition only
    std::optional<float> sim_ch1_hz;           // simulated CH1 frequency override
    std::optional<std::uint64_t> history_bytes;
    std::optional<bool> record;
    std::optional<bool> single;
    bool operator==(const AcquisitionConfig&) const = default;
};

struct RecordingOptions {
    std::optional<std::uint64_t> rotate_bytes;
    std::optional<std::uint64_t> rotate_seconds;
    std::optional<std::uint64_t> disk_reserve_bytes;
    bool sync_on_close{false};
    std::optional<std::uint32_t> queue_blocks;
    std::optional<std::uint32_t> flush_ms;
    QueuePolicy queue_policy{QueuePolicy::Default};
};

struct StartRequest {
    RecordingOptions recording;
    std::optional<bool> single;   // true arms one Single acquisition
    std::optional<bool> record;
};

struct StartInDirectoryRequest {
    StartRequest start;
    std::string directory;
};

struct HistoryStatus {
    std::uint64_t generation{};
    std::uint64_t bytes{};
    std::uint64_t retained_bytes{};
    std::uint64_t spare_bytes{};
    std::uint64_t detached_bytes{};
    std::uint64_t peak_bytes{};
    std::uint64_t budget_bytes{};
    std::uint64_t configured_budget_bytes{};
    std::uint64_t blocks{};
    std::uint64_t spare_pool_blocks{};
    std::uint64_t evicted{};
    std::uint64_t missed{};
    double duration_sec{};
    std::optional<std::uint64_t> first_sequence;
    std::optional<std::uint64_t> last_sequence;
    bool operator==(const HistoryStatus&) const = default;
};

struct UsbGapCause {
    core::DeviceError error{core::DeviceError::None};
    std::optional<std::uint8_t> opcode;
    bool inbound{false};
    bool operator==(const UsbGapCause&) const = default;
};

struct GapReport {
    std::optional<std::uint64_t> pending_sequence;    // acquisition interrupted here, not yet resumed
    bool recovering_usb{false};
    std::optional<std::uint64_t> expected_sequence;    // last completed gap
    std::optional<std::uint64_t> resumed_sequence;
    std::optional<std::uint64_t> host_recovery_ns;
    std::optional<UsbGapCause> usb_cause;
    bool operator==(const GapReport&) const = default;
};

struct GeneratorStatus {
    bool running{false};
    bool output_uncertain{false};
    bool configured{false};
    std::uint32_t points{0};
    std::uint32_t period_us{0};
    GeneratorOrigin origin{GeneratorOrigin::Unknown};
    std::string error;
    bool operator==(const GeneratorStatus&) const = default;
};

struct ServiceStatus {
    State state{State::Idle};
    AcquisitionConfig config;             // confirmed configuration
    double configured_channel_rate_hz{};
    std::string file;
    std::string manifest;
    bool sync_on_close{false};
    bool recording{false};
    bool single{false};
    std::uint64_t blocks{0};
    HistoryStatus history;
    std::string error;
    GapReport gaps;
    GeneratorStatus generator;
    bool operator==(const ServiceStatus&) const = default;
};

struct RecordingReport {
    ServiceStatus status;
    std::uint64_t peak_queue_blocks{};
    std::uint64_t rejected_blocks{};
    std::uint64_t abandoned_blocks{};
    std::uint64_t sequence_gaps{};
    std::uint64_t flagged_overruns{};
    std::uint64_t unpublished_usb_bytes{};
    std::uint64_t preview_dropped_frames{};
    std::uint64_t in_flight_bytes{};
    std::uint64_t peak_in_flight_bytes{};
    std::uint64_t retained_queue_bytes{};       // live queue; 0 after the worker joined
    std::uint64_t last_retained_queue_bytes{};  // final queue size once the worker joined
    std::uint64_t queue_capacity{};
    std::uint64_t max_write_ns{};
    std::uint64_t max_flush_ns{};
    std::uint32_t flush_ms{};
    std::uint64_t max_queue_wait_ns{};
    std::uint64_t max_rotation_ns{};
    std::uint64_t occupied_queue_blocks{};
    std::string overflow_policy;
    // Present once the session finished or failed.
    std::optional<std::uint64_t> writer_accepted_blocks;
    std::optional<std::uint64_t> unconfirmed_blocks;
    std::optional<std::uint64_t> cancelled_window_bytes;
};

// ---- waveforms -------------------------------------------------------------

struct ChannelTransform {
    core::PhysicalUnit unit{core::PhysicalUnit::Volts};
    double probe_attenuation{1.0};
    double cal_gain{1.0};
    double cal_zero{0.0};
    double v_per_lsb{0.0};
    double cal_offset{0.0};
    bool inverted{false};
    double channel_skew_ns{0.0};
};

struct ChannelMeasurement {
    std::uint32_t points{};
    core::PhysicalUnit unit{core::PhysicalUnit::Volts};
    double min{}, max{}, mean{}, rms{}, vpp{}, frequency{};
};

// One channel of a preview frame. The sample fields are owning vectors when
// decoded and views over the immutable snapshot when the service encodes.
template <class Floats, class Indexes, class Window = Floats> struct BasicChannelPreview {
    Floats display;                  // min/max envelope, at most display_points values
    Indexes positions;               // source sample index of each display value (when requested)
    std::uint32_t source_points{};   // samples in the preview window
    Window analysis;                 // complete analysis window (when requested)
    ChannelTransform transform;
    std::optional<ChannelMeasurement> measurement;
};

struct AnalysisWindow {
    std::uint32_t blocks{1};
    std::uint64_t generation{};
    std::uint64_t first_sequence{};
    std::string session_id;
    std::uint64_t configuration_segment{};
    bool gap_before{false};
    std::uint64_t gap_duration_ns{};
    core::TimeQuality time_quality{core::TimeQuality::Unknown};
    std::optional<std::uint64_t> host_time_ns;
    double time{};
};

template <class Floats, class Indexes, class Window = Floats> struct BasicPreviewFrame {
    std::optional<ServiceStatus> status;  // in request replies; stream frames rely on status events
    std::uint64_t revision{};
    bool has_data{false};                 // false: unchanged revision, empty preview or pending gap
    std::uint64_t sequence{};
    double time{};
    double sample_rate_hz{};
    core::SignalSource source{core::SignalSource::UsbHardware};
    std::optional<std::uint64_t> host_arrival_ns;
    std::optional<std::uint64_t> host_arrival_age_ns;
    std::optional<double> display_sample_rate_hz;
    std::optional<AnalysisWindow> analysis;
    std::array<BasicChannelPreview<Floats, Indexes, Window>, ANALOG_CHANNEL_SLOTS> channels;
};

using ChannelPreview = BasicChannelPreview<std::vector<float>, std::vector<std::uint32_t>>;
using PreviewFrame = BasicPreviewFrame<std::vector<float>, std::vector<std::uint32_t>>;
using ChannelPreviewView =
    BasicChannelPreview<rpc::ArrayView<float>, rpc::ArrayView<std::uint32_t>, rpc::ChunkedView<float>>;
using PreviewFrameView =
    BasicPreviewFrame<rpc::ArrayView<float>, rpc::ArrayView<std::uint32_t>, rpc::ChunkedView<float>>;

struct PreviewRequest {
    bool traces{true};              // display envelopes
    bool positions{false};          // per-value source indexes
    bool analysis{false};           // full analysis windows
    bool measurements{false};
    std::uint32_t analysis_blocks{1};   // Roll/Scan: join up to N contiguous blocks
    std::uint32_t analysis_points{0};   // 0 = Preview::measurement_points
    std::uint64_t if_revision{0};       // 0 = always send
    bool operator==(const PreviewRequest&) const = default;
};

struct SubscribeRequest {
    static constexpr int DEFAULT_PREVIEW_RATE_HZ = 20;

    PreviewRequest shape;
    std::uint32_t max_rate_hz{DEFAULT_PREVIEW_RATE_HZ};   // preview frames per second at most; 0 = status events only
};

// ---- history -----------------------------------------------------------------

enum class SpanAvailability : std::uint8_t { Available = 0, NotRetained = 1, ChannelAbsent = 2 };
enum class SpanBoundary : std::uint8_t {
    RangeStart = 0, UnavailableBefore, AcquisitionGap, SessionChange, ConfigurationChange,
    TriggeredWindow, Contiguous, ContinuityUnverified
};

struct HistoryPage {
    std::uint64_t sequence{};
    std::uint32_t offset{};
    std::uint64_t total_points{};
    std::uint64_t voltage_points{};
    std::uint64_t raw_points{};
    double sample_rate_hz{};
    double time{};
    double channel_skew_ns{};
    core::TimeQuality time_quality{core::TimeQuality::Unknown};
    core::PhysicalUnit unit{core::PhysicalUnit::Volts};
    core::SignalSource source{core::SignalSource::UsbHardware};
    std::uint64_t configuration_segment{};
    bool gap_before{false};
    std::string session_id;
    std::optional<std::uint64_t> trigger_sample_index;
    std::optional<std::uint64_t> gap_duration_ns;
    std::optional<std::uint64_t> utc_anchor_ns;
    std::optional<std::uint64_t> host_time_ns;
    std::optional<std::uint64_t> host_arrival_ns;
    std::vector<float> analysis;           // page of volts, starting at offset
    std::vector<std::uint16_t> raw16;      // page of ADC words, starting at offset
    std::vector<std::uint16_t> trailing_adc_words;
    std::uint8_t physical_scan_width{};
};

struct HistoryBlockRequest {
    std::uint64_t generation{};
    std::uint64_t sequence{};
    std::uint8_t channel{1};   // 1..8
    std::uint32_t offset{0};
};

struct HistoryRangeRequest {
    std::uint64_t generation{};
    std::uint64_t sequence{};
    std::uint8_t channel{1};
    std::uint32_t blocks{1};
    std::optional<std::uint32_t> page_points;   // default history_page_points
};

struct HistorySpan {
    std::uint64_t sequence{};
    SpanAvailability availability{SpanAvailability::Available};
    SpanBoundary boundary_before{SpanBoundary::RangeStart};
    std::optional<HistoryPage> page;
};

struct HistoryRange {
    std::uint64_t generation{};
    std::uint32_t page_points{};
    std::vector<HistorySpan> spans;
};

struct HistoryBudget {
    std::uint64_t bytes{};
};

inline constexpr std::uint32_t history_page_points = 4000;

// ---- generator ---------------------------------------------------------------

struct GeneratorConfig {
    std::uint32_t period_us{};
    std::vector<std::uint8_t> pattern;   // one D0..D7 byte per position
};

struct GeneratorReadback {
    ServiceStatus status;
    bool supported{false};
    std::vector<std::uint8_t> pattern;
};

// ---- handshake ---------------------------------------------------------------

struct HelloRequest {
    std::uint8_t min_version{rpc::protocol_version};
    std::uint8_t max_version{rpc::protocol_version};
    std::string client;
};

struct HelloReply {
    std::uint8_t version{rpc::protocol_version};
    std::string server;
    std::vector<std::uint32_t> methods;
    std::vector<std::uint32_t> events;
};

// ---- methods and events ------------------------------------------------------

using rpc::Empty;
using Hello = rpc::Method<"service.hello", HelloRequest, HelloReply>;
using GetStatus = rpc::Method<"service.status", Empty, ServiceStatus>;
using Configure = rpc::Method<"acquisition.configure", AcquisitionConfig, ServiceStatus>;
using SetUsbCalibration = rpc::Method<"acquisition.usb_calibration", std::string, ServiceStatus>;
struct UsbCalibrationRequest {
    std::string input;
    std::string output;
    std::uint8_t channel{}; // 1..8, zero means autozero
    std::uint8_t range{};
    double volts{};
    bool check_temperature{};
};
struct UsbCalibrationStatus {
    bool busy{};
    bool saved{};
    std::string error;
    std::string output;
};
using MeasureUsbCalibration = rpc::Method<"calibration.measure", UsbCalibrationRequest, UsbCalibrationStatus>;
using GetUsbCalibration = rpc::Method<"calibration.status", Empty, UsbCalibrationStatus>;
using CancelUsbCalibration = rpc::Method<"calibration.cancel", std::string, UsbCalibrationStatus>;
using PrepareUsbCalibration = rpc::Method<"acquisition.prepare_usb_calibration", Empty, ServiceStatus>;
using Start = rpc::Method<"acquisition.start", StartRequest, ServiceStatus>;
using StartInDirectory = rpc::Method<"recording.start_in_directory", StartInDirectoryRequest, ServiceStatus>;
using Stop = rpc::Method<"acquisition.stop", Empty, ServiceStatus>;
using Cancel = rpc::Method<"acquisition.cancel", Empty, ServiceStatus>;
using Reconnect = rpc::Method<"device.reconnect", Empty, ServiceStatus>;
using GetRecording = rpc::Method<"recording.report", Empty, RecordingReport>;
using GetPreview = rpc::Method<"preview.latest", PreviewRequest, PreviewFrame>;
using Subscribe = rpc::Method<"preview.subscribe", SubscribeRequest, ServiceStatus>;
using Unsubscribe = rpc::Method<"preview.unsubscribe", Empty, Empty>;
using ConfigureHistory = rpc::Method<"history.configure", HistoryBudget, ServiceStatus>;
using GetHistory = rpc::Method<"history.status", Empty, HistoryStatus>;
using GetHistoryBlock = rpc::Method<"history.block", HistoryBlockRequest, HistoryPage>;
using GetHistoryRange = rpc::Method<"history.range", HistoryRangeRequest, HistoryRange>;
using ConfigureGenerator = rpc::Method<"generator.configure", GeneratorConfig, ServiceStatus>;
using StartGenerator = rpc::Method<"generator.start", Empty, ServiceStatus>;
using StopGenerator = rpc::Method<"generator.stop", Empty, ServiceStatus>;
using ReadGenerator = rpc::Method<"generator.readback", Empty, GeneratorReadback>;

using StatusChanged = rpc::Event<"service.status_changed", ServiceStatus>;
using PreviewEvent = rpc::Event<"preview.frame", PreviewFrame>;

static_assert(rpc::unique_ids<Hello, GetStatus, Configure, Start, StartInDirectory, Stop, Cancel, Reconnect, GetRecording, GetPreview,
                              Subscribe, Unsubscribe, ConfigureHistory, GetHistory, GetHistoryBlock, GetHistoryRange,
                              ConfigureGenerator, StartGenerator, StopGenerator, ReadGenerator, StatusChanged,
                              PreviewEvent>(),
              "RPC contract identifiers collide");

} // namespace hantek::service::api

// ---- wire descriptions ---------------------------------------------------------
namespace hantek::rpc {
namespace api_detail = hantek::service::api;

template <> struct WireEnum<api_detail::Device> {
    static constexpr std::array names{"sim", "usb"};
    static constexpr bool valid(api_detail::Device v) { return v <= api_detail::Device::Usb; }
};
template <> struct WireEnum<api_detail::Storage> {
    static constexpr std::array names{"volts", "raw"};
    static constexpr bool valid(api_detail::Storage v) { return v <= api_detail::Storage::Raw; }
};
template <> struct WireEnum<api_detail::TriggerMode> {
    static constexpr std::array names{"auto", "normal", "single"};
    static constexpr bool valid(api_detail::TriggerMode v) { return v <= api_detail::TriggerMode::Single; }
};
template <> struct WireEnum<api_detail::TriggerEdge> {
    static constexpr std::array names{"rising", "falling"};
    static constexpr bool valid(api_detail::TriggerEdge v) { return v <= api_detail::TriggerEdge::Falling; }
};
template <> struct WireEnum<api_detail::QueuePolicy> {
    static constexpr std::array names{"default", "stop", "drop", "block"};
    static constexpr bool valid(api_detail::QueuePolicy v) { return v <= api_detail::QueuePolicy::Block; }
};
template <> struct WireEnum<api_detail::State> {
    static constexpr std::array names{"idle", "starting", "armed", "acquiring", "recording", "stopping", "finished", "error"};
    static constexpr bool valid(api_detail::State v) { return v <= api_detail::State::Error; }
};
template <> struct WireEnum<api_detail::GeneratorOrigin> {
    static constexpr std::array names{"unknown", "device_reported", "inferred_confirmed"};
    static constexpr bool valid(api_detail::GeneratorOrigin v) { return v <= api_detail::GeneratorOrigin::InferredConfirmed; }
};
template <> struct WireEnum<api_detail::SpanAvailability> {
    static constexpr std::array names{"available", "not_retained", "channel_absent"};
    static constexpr bool valid(api_detail::SpanAvailability v) { return v <= api_detail::SpanAvailability::ChannelAbsent; }
};
template <> struct WireEnum<api_detail::SpanBoundary> {
    static constexpr std::array names{"range_start", "unavailable_before", "acquisition_gap", "session_change", "configuration_change", "triggered_window", "contiguous", "continuity_unverified"};
    static constexpr bool valid(api_detail::SpanBoundary v) { return v <= api_detail::SpanBoundary::ContinuityUnverified; }
};

#define LIBRESCOPE_WIRE(Type, ...)                                                        \
    template <> struct WireFields<api_detail::Type> {                                      \
        using S = api_detail::Type;                                                        \
        static constexpr auto fields() { return std::tuple{__VA_ARGS__}; }                 \
    }
#define F(name) field(#name, &S::name)

LIBRESCOPE_WIRE(TriggerSettings, F(mode), F(edge), F(channel), F(level_volts), F(pre_trigger_percent));
LIBRESCOPE_WIRE(AcquisitionConfig, F(device), F(storage), F(mode), F(rate), F(channel_mask), F(ranges), F(probes),
                F(invert_mask), F(trigger), F(sim_ch1_hz), F(history_bytes), F(record), F(single));
LIBRESCOPE_WIRE(RecordingOptions, F(rotate_bytes), F(rotate_seconds), F(disk_reserve_bytes), F(sync_on_close),
                F(queue_blocks), F(flush_ms), F(queue_policy));
LIBRESCOPE_WIRE(StartRequest, F(recording), F(single), F(record));
LIBRESCOPE_WIRE(StartInDirectoryRequest, F(start), F(directory));
LIBRESCOPE_WIRE(HistoryStatus, F(generation), F(bytes), F(retained_bytes), F(spare_bytes), F(detached_bytes),
                F(peak_bytes), F(budget_bytes), F(configured_budget_bytes), F(blocks), F(spare_pool_blocks),
                F(evicted), F(missed), F(duration_sec), F(first_sequence), F(last_sequence));
LIBRESCOPE_WIRE(UsbGapCause, F(error), F(opcode), F(inbound));
LIBRESCOPE_WIRE(GapReport, F(pending_sequence), F(recovering_usb), F(expected_sequence), F(resumed_sequence),
                F(host_recovery_ns), F(usb_cause));
LIBRESCOPE_WIRE(GeneratorStatus, F(running), F(output_uncertain), F(configured), F(points), F(period_us), F(origin),
                F(error));
LIBRESCOPE_WIRE(UsbCalibrationRequest, F(input), F(output), F(channel), F(range), F(volts), F(check_temperature));
LIBRESCOPE_WIRE(UsbCalibrationStatus, F(busy), F(saved), F(error), F(output));
LIBRESCOPE_WIRE(ServiceStatus, F(state), F(config), F(configured_channel_rate_hz), F(file), F(manifest),
                F(sync_on_close), F(recording), F(single), F(blocks), F(history), F(error), F(gaps), F(generator));
LIBRESCOPE_WIRE(RecordingReport, F(status), F(peak_queue_blocks), F(rejected_blocks), F(abandoned_blocks),
                F(sequence_gaps), F(flagged_overruns), F(unpublished_usb_bytes), F(preview_dropped_frames),
                F(in_flight_bytes), F(peak_in_flight_bytes), F(retained_queue_bytes), F(last_retained_queue_bytes),
                F(queue_capacity), F(max_write_ns), F(max_flush_ns), F(flush_ms), F(max_queue_wait_ns),
                F(max_rotation_ns), F(occupied_queue_blocks), F(overflow_policy), F(writer_accepted_blocks),
                F(unconfirmed_blocks), F(cancelled_window_bytes));
LIBRESCOPE_WIRE(ChannelTransform, F(unit), F(probe_attenuation), F(cal_gain), F(cal_zero), F(v_per_lsb),
                F(cal_offset), F(inverted), F(channel_skew_ns));
LIBRESCOPE_WIRE(ChannelMeasurement, F(points), F(unit), F(min), F(max), F(mean), F(rms), F(vpp), F(frequency));
LIBRESCOPE_WIRE(AnalysisWindow, F(blocks), F(generation), F(first_sequence), F(session_id), F(configuration_segment),
                F(gap_before), F(gap_duration_ns), F(time_quality), F(host_time_ns), F(time));
LIBRESCOPE_WIRE(PreviewRequest, F(traces), F(positions), F(analysis), F(measurements), F(analysis_blocks),
                F(analysis_points), F(if_revision));
LIBRESCOPE_WIRE(SubscribeRequest, F(shape), F(max_rate_hz));
LIBRESCOPE_WIRE(HistoryPage, F(sequence), F(offset), F(total_points), F(voltage_points), F(raw_points),
                F(sample_rate_hz), F(time), F(channel_skew_ns), F(time_quality), F(unit), F(source),
                F(configuration_segment), F(gap_before), F(session_id), F(trigger_sample_index), F(gap_duration_ns),
                F(utc_anchor_ns), F(host_time_ns), F(host_arrival_ns), F(analysis), F(raw16), F(trailing_adc_words),
                F(physical_scan_width));
LIBRESCOPE_WIRE(HistoryBlockRequest, F(generation), F(sequence), F(channel), F(offset));
LIBRESCOPE_WIRE(HistoryRangeRequest, F(generation), F(sequence), F(channel), F(blocks), F(page_points));
LIBRESCOPE_WIRE(HistorySpan, F(sequence), F(availability), F(boundary_before), F(page));
LIBRESCOPE_WIRE(HistoryRange, F(generation), F(page_points), F(spans));
LIBRESCOPE_WIRE(HistoryBudget, F(bytes));
LIBRESCOPE_WIRE(GeneratorConfig, F(period_us), F(pattern));
LIBRESCOPE_WIRE(GeneratorReadback, F(status), F(supported), F(pattern));
LIBRESCOPE_WIRE(HelloRequest, F(min_version), F(max_version), F(client));
LIBRESCOPE_WIRE(HelloReply, F(version), F(server), F(methods), F(events));

#undef F
#undef LIBRESCOPE_WIRE

// Template structs share one description for owning and borrowed storage.
template <class Floats, class Indexes, class Window>
struct WireFields<api_detail::BasicChannelPreview<Floats, Indexes, Window>> {
    using S = api_detail::BasicChannelPreview<Floats, Indexes, Window>;
    static constexpr auto fields() {
        return std::tuple{field("display", &S::display), field("positions", &S::positions),
                          field("source_points", &S::source_points), field("analysis", &S::analysis),
                          field("transform", &S::transform), field("measurement", &S::measurement)};
    }
};
template <class Floats, class Indexes, class Window>
struct WireFields<api_detail::BasicPreviewFrame<Floats, Indexes, Window>> {
    using S = api_detail::BasicPreviewFrame<Floats, Indexes, Window>;
    static constexpr auto fields() {
        return std::tuple{field("status", &S::status), field("revision", &S::revision),
                          field("has_data", &S::has_data), field("sequence", &S::sequence), field("time", &S::time),
                          field("sample_rate_hz", &S::sample_rate_hz), field("source", &S::source),
                          field("host_arrival_ns", &S::host_arrival_ns),
                          field("host_arrival_age_ns", &S::host_arrival_age_ns),
                          field("display_sample_rate_hz", &S::display_sample_rate_hz),
                          field("analysis", &S::analysis), field("channels", &S::channels)};
    }
};

} // namespace hantek::rpc

namespace hantek::service {
// Decodes a payload by contract identifier; used by the fuzz target.
inline void rpc_contracts_fuzz_decode(std::uint32_t id, std::span<const std::uint8_t> payload) {
    namespace a = api;
    const auto attempt = [&]<class T>() {
        try { (void)rpc::decode<T>(payload); } catch (const rpc::WireError&) {}
    };
    switch (id) {
    case a::Hello::id: attempt.template operator()<a::HelloRequest>(); attempt.template operator()<a::HelloReply>(); break;
    case a::Configure::id: attempt.template operator()<a::AcquisitionConfig>(); break;
    case a::Start::id: attempt.template operator()<a::StartRequest>(); break;
    case a::GetRecording::id: attempt.template operator()<a::RecordingReport>(); break;
    case a::GetPreview::id: attempt.template operator()<a::PreviewRequest>(); attempt.template operator()<a::PreviewFrame>(); break;
    case a::Subscribe::id: attempt.template operator()<a::SubscribeRequest>(); break;
    case a::GetHistoryBlock::id: attempt.template operator()<a::HistoryBlockRequest>(); attempt.template operator()<a::HistoryPage>(); break;
    case a::GetHistoryRange::id: attempt.template operator()<a::HistoryRangeRequest>(); attempt.template operator()<a::HistoryRange>(); break;
    case a::ConfigureGenerator::id: attempt.template operator()<a::GeneratorConfig>(); break;
    case a::ReadGenerator::id: attempt.template operator()<a::GeneratorReadback>(); break;
    default: attempt.template operator()<a::ServiceStatus>(); break;
    }
}
} // namespace hantek::service
