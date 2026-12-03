#pragma once
// Translation between the service RPC contracts and the presentation layer.
//
// Incoming status and preview frames become RemoteStatus and RemoteFrame,
// which hold what the viewer shows (texts, flags, telemetry, display and
// analysis samples). QML settings objects convert to and from the typed
// acquisition configuration. The controller applies these views and never
// interprets contract fields itself.
#include "hantek/core/samples.hpp"
#include "hantek/service/rpc_contracts.hpp"

#include <QJsonObject>
#include <QString>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace hantek::presentation {

struct RemoteGenerator {
    bool running{false};
    bool configured{false};
    bool output_uncertain{false};
    QString origin{"unknown"};   // "unknown", "device_reported", "inferred_confirmed"
    QString error;
    int points{0};
    double step_us{0.0};         // 0 unless configured
    bool operator==(const RemoteGenerator&) const = default;
};

struct RemoteStatus {
    QString state;               // "idle", "recording", ...
    QString acquisition_state;   // "ready", "armed", "completed", ...
    QString error;               // acquisition error reported by the service
    bool active{false};          // a run is starting, armed, acquiring, recording or stopping
    bool recording{false};
    QString gap_text;            // USB interruption or gap notice; empty without one
    bool gap_pending{false};     // samples are not current until the gap resumes
    qint64 history_retained_bytes{0};
    qint64 history_budget_bytes{0};
    int history_blocks{0};
    double history_duration_sec{0.0};
    std::uint64_t capture_generation{0};
    QString device;              // "sim" or "usb"
    QString manifest;
    QString file;
    QJsonObject settings;        // confirmed configuration as QML reads it
    int channel_mask{0};
    RemoteGenerator generator;
};

struct RemoteFrame {
    core::SampleBatch batch;                         // analysis window, or metadata with measurements
    std::array<std::vector<float>, service::api::ANALOG_CHANNEL_SLOTS> display;   // envelopes to draw
    std::array<std::vector<double>, service::api::ANALOG_CHANNEL_SLOTS> positions; // normalized positions, may be empty
    std::array<double, service::api::ANALOG_CHANNEL_SLOTS> source_spans{};         // seconds per preview window
    double display_sample_rate_hz{0.0};
    bool has_analysis{false};
    // Service-side statistics, present when the frame carries no analysis window.
    std::optional<std::array<core::ChannelStatistics, service::api::ANALOG_CHANNEL_SLOTS>> measurements;
};

[[nodiscard]] RemoteStatus describe_status(const service::api::ServiceStatus& status);
// Validates and converts a frame; nullopt when it violates the contract.
[[nodiscard]] std::optional<RemoteFrame> describe_frame(service::api::PreviewFrame&& frame);

[[nodiscard]] QJsonObject settings_from(const service::api::AcquisitionConfig& config);
// nullopt for values QML cannot express on the wire (unknown names, out of range).
[[nodiscard]] std::optional<service::api::AcquisitionConfig> config_from(const QString& device,
                                                                         const QJsonObject& settings);

} // namespace hantek::presentation
