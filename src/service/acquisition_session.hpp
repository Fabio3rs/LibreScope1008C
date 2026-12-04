#pragma once
// Acquisition service state: confirmed configuration, acquisition worker,
// generator device and history queries. Independent of the RPC transport;
// every public method is thread safe.
#include "hantek/service/acquisition.hpp"
#include "hantek/service/rpc_contracts.hpp"
#include "hantek/calibration/usb_profile.hpp"

#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace hantek::core { class IDevice; }

namespace hantek::service {

class AcquisitionSession {
public:
    explicit AcquisitionSession(std::filesystem::path recording_directory);
    ~AcquisitionSession();
    AcquisitionSession(const AcquisitionSession&) = delete;
    AcquisitionSession& operator=(const AcquisitionSession&) = delete;

    [[nodiscard]] api::ServiceStatus status();
    rpc::Result<api::ServiceStatus> configure(const api::AcquisitionConfig& config);
    rpc::Result<api::ServiceStatus> set_usb_calibration(const std::string& path);
    rpc::Result<api::ServiceStatus> prepare_usb_calibration();
    rpc::Result<api::UsbCalibrationStatus> measure_usb_calibration(api::UsbCalibrationRequest request);
    api::UsbCalibrationStatus usb_calibration_status(const std::string& cancel_output = {});
    rpc::Result<api::ServiceStatus> start(const api::StartRequest& request, std::string_view directory = {});
    api::ServiceStatus stop();
    api::ServiceStatus cancel();
    rpc::Result<api::ServiceStatus> reconnect();
    rpc::Result<api::ServiceStatus> configure_history(std::uint64_t bytes);

    [[nodiscard]] api::HistoryStatus history_status();
    rpc::Result<api::HistoryPage> history_block(const api::HistoryBlockRequest& request);
    rpc::Result<api::HistoryRange> history_range(const api::HistoryRangeRequest& request);
    [[nodiscard]] api::RecordingReport recording_report();

    rpc::Result<api::ServiceStatus> configure_generator(const api::GeneratorConfig& config);
    rpc::Result<api::ServiceStatus> start_generator();
    rpc::Result<api::ServiceStatus> stop_generator();
    rpc::Result<api::GeneratorReadback> readback_generator();

    // What a preview frame needs, read under the session lock. Encoding
    // happens outside it, from the immutable snapshot.
    struct PreviewSource {
        Preview::Snapshot snapshot;
        bool triggered_history{false};
    };
    [[nodiscard]] PreviewSource preview_source();
    [[nodiscard]] Preview& preview() noexcept { return preview_; }

    // Stops the worker and closes the generator device. Returns the last
    // worker error, empty on success.
    std::string shutdown();

private:
    void refresh();
    void refresh_calibration();
    api::ServiceStatus status_locked(const Preview::GapStatus* gaps = nullptr) const;
    core::IDevice* generator_device(std::string& error);
    bool generator_may_be_active() const { return generator_.running || generator_.output_uncertain; }
    void release_generator_device();
    rpc::Result<api::ServiceStatus> start_worker(const api::RecordingOptions& options, const std::filesystem::path& directory);
    rpc::Result<api::ServiceStatus> generator_failure(std::string message);

    std::mutex mutex_;
    std::filesystem::path directory_;
    api::AcquisitionConfig config_;       // confirmed; record/single unused here
    double channel_rate_hz_;
    api::State state_{api::State::Idle};
    std::string file_, manifest_, last_error_;
    std::optional<calibration::UsbProfile> usb_calibration_;
    bool sync_on_close_{false};
    bool single_mode_{false};
    bool cancel_pending_{false};
    bool record_enabled_{true};
    std::size_t history_budget_{AcquisitionHistory::default_budget};
    bool history_triggered_{false};
    Preview preview_;
    std::atomic_bool done_{false};
    std::string worker_error_;   // written by the worker, read after join
    std::jthread worker_;
    api::UsbCalibrationStatus calibration_status_;
    std::future<std::string> calibration_result_;
    std::jthread calibration_worker_;

    api::GeneratorStatus generator_;
    std::vector<std::uint8_t> generator_pattern_;
    std::unique_ptr<core::IDevice> idle_device_;
};

} // namespace hantek::service
