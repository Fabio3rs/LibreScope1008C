#pragma once
// Output of the digital pattern generator: the pattern being edited, what the
// device is known to be doing, and the operations that change it.
//
// Exposed to QML as scopeController.generator. Operations go to the local
// simulator or, while attached to the acquisition service, to ServiceLink;
// the controller supplies both and applies the service status that results.
#include "hantek/core/device.hpp"
#include "hantek/generator/pattern_editor.hpp"
#include "hantek/presentation/remote_view.hpp"

#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <vector>

namespace hantek::presentation {

class ServiceLink;

class GeneratorOutput : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running WRITE set_running NOTIFY stateChanged)
    Q_PROPERTY(bool outputUncertain READ output_uncertain NOTIFY stateChanged)
    Q_PROPERTY(bool configured READ configured NOTIFY stateChanged)
    Q_PROPERTY(QString stateOrigin READ state_origin NOTIFY stateChanged)
    Q_PROPERTY(bool requestPending READ request_pending NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ last_error NOTIFY stateChanged)
    Q_PROPERTY(bool hardwareReadbackSupported READ readback_supported NOTIFY stateChanged)
    Q_PROPERTY(int backendPoints READ backend_points NOTIFY stateChanged)
    Q_PROPERTY(double backendStepUs READ backend_step_us NOTIFY stateChanged)
public:
    // How commands reach the service while the controller is attached to it.
    struct Service {
        ServiceLink* link{nullptr};
        std::function<bool()> attached;                       // service mode is active
        std::function<void(const RemoteStatus&)> apply_status;
        std::function<void(const QString&)> report_failure;
    };

    explicit GeneratorOutput(QObject* parent = nullptr) : QObject(parent) {}
    void set_simulator(core::IDevice* device) { simulator_ = device; }
    void set_service(Service service) { service_ = std::move(service); }

    [[nodiscard]] generator::PatternEditor& editor() noexcept { return editor_; }
    [[nodiscard]] const generator::PatternEditor& editor() const noexcept { return editor_; }

    [[nodiscard]] bool running() const noexcept { return running_; }
    [[nodiscard]] bool output_uncertain() const noexcept { return output_uncertain_; }
    [[nodiscard]] bool configured() const noexcept { return configured_; }
    [[nodiscard]] QString state_origin() const { return origin_; }
    [[nodiscard]] bool request_pending() const noexcept { return request_pending_; }
    [[nodiscard]] QString last_error() const { return last_error_; }
    [[nodiscard]] bool readback_supported() const noexcept { return readback_supported_; }
    [[nodiscard]] int backend_points() const noexcept { return backend_points_; }
    [[nodiscard]] double backend_step_us() const noexcept { return backend_step_us_; }

    void set_running(bool running) { (void)(running ? start() : stop()); }
    Q_INVOKABLE bool start();
    Q_INVOKABLE bool stop();
    Q_INVOKABLE bool upload();
    Q_INVOKABLE bool readback();

    // The generator state the service reports.
    void apply_remote(const RemoteGenerator& state);
    // The service connection ended: a pending operation's result is unknown.
    void connection_lost();
    // Nothing is known about the output (connection failed, mode changed).
    void forget();
    // The output state is no longer confirmed (the service connection failed).
    void mark_unknown();
    // A restored session's configuration; restored output never runs.
    void restore(bool configured);
    // Shows an error such as a rejected .squ file; empty clears it.
    void report_error(const QString& error);

signals:
    void stateChanged();
    void patternChanged();

private:
    enum class Command { Start, Stop, Upload, Readback };
    bool remote(Command command, std::uint32_t period_us = 0, std::vector<std::uint8_t> positions = {});
    void local_failure(core::DeviceError error);
    void apply_readback(bool supported, const std::vector<std::uint8_t>& pattern);

    generator::PatternEditor editor_;
    core::IDevice* simulator_{nullptr};
    Service service_;
    bool running_{false};
    bool output_uncertain_{false};
    bool configured_{false};
    QString origin_{"unknown"};
    bool request_pending_{false};
    QString last_error_;
    bool readback_supported_{true};
    int backend_points_{0};
    double backend_step_us_{0.0};
};

} // namespace hantek::presentation
