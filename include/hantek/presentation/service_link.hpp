#pragma once
// Connection of the presentation layer to the acquisition service.
//
// Commands are expressed in presentation terms (QML settings objects,
// recording options, generator patterns) and their outcome arrives as a
// RemoteStatus view, so callers never handle the RPC contracts. ServiceLink
// keeps acquisition starts ordered behind pending configurations, skips
// configurations the service already confirmed and maintains the preview
// subscription.
#include "hantek/presentation/acquisition_client.hpp"
#include "hantek/presentation/remote_view.hpp"

#include <QObject>

#include <deque>
#include <expected>
#include <functional>
#include <optional>
#include <vector>

namespace hantek::presentation {

class ServiceLink : public QObject {
    Q_OBJECT
public:
    // The confirmed status after a command, or the service's reason for refusing it.
    using Outcome = std::expected<RemoteStatus, QString>;
    using Done = std::function<void(Outcome)>;

    struct RecordingOptions {
        std::optional<std::uint64_t> rotate_bytes;
        std::optional<std::uint64_t> rotate_seconds;
        std::optional<std::uint64_t> disk_reserve_bytes;
        bool sync_on_close{false};
        std::optional<std::uint32_t> flush_ms;
        QString directory;
    };
    struct GeneratorPattern {
        RemoteStatus status;
        bool supported{false};
        std::vector<std::uint8_t> pattern;
    };

    explicit ServiceLink(QObject* parent = nullptr);

    void open(const QString& endpoint) {
        connecting_ = true;
        client_.connect_to(endpoint);
    }
    void close(const QString& reason = {});
    [[nodiscard]] bool ready() const { return client_.is_connected(); }
    [[nodiscard]] bool connecting() const { return connecting_; }
    AcquisitionClient& client() { return client_; }

    // Pushed by the service while subscribed. A frame that violates the
    // contract arrives as nullopt; the caller should drop the connection.
    std::function<void(const RemoteStatus&)> on_status;
    std::function<void(std::optional<RemoteFrame>)> on_frame;

    enum class Configure { Sent, Unchanged, Invalid };
    // Sends a QML settings object as the acquisition configuration. With
    // `exact`, done's second argument tells whether the service confirmed
    // what was asked (presets); otherwise an already confirmed configuration
    // is not resent. Starts requested while it is pending wait for it and are
    // dropped if it is refused or not confirmed exactly.
    Configure configure(const QString& device, const QJsonObject& settings, bool exact,
                        std::function<void(Outcome, bool confirmed)> done);
    // record=false observes the signal without creating a file: the recording
    // options are left out, since the service rejects them without recording.
    // record is always sent, because the service remembers the last choice.
    void start(const RecordingOptions& options, bool single, bool record, Done done);
    void stop(bool cancel, Done done);
    void set_history_budget(std::uint64_t bytes, Done done);
    // Preview frames for the Qt client; Roll joins blocks for deep FFTs.
    void subscribe_preview(bool roll, int fft_points, Done done, bool force = false);

    void start_generator(Done done);
    void stop_generator(Done done);
    void configure_generator(std::uint32_t period_us, std::vector<std::uint8_t> positions, Done done);
    void read_generator(std::function<void(std::expected<GeneratorPattern, QString>)> done);

signals:
    void connected();
    void disconnected(const QString& reason);

private:
    using RawDone = std::function<void(rpc::Result<service::api::ServiceStatus>)>;
    struct DeferredStart {
        service::api::StartRequest request;
        QString directory;
        RawDone done;
    };
    RawDone outcome(Done done);
    void send_start(const service::api::StartRequest& request, const QString& directory, RawDone done);
    void remember(const service::api::ServiceStatus& status) { confirmed_config_ = status.config; }

    AcquisitionClient client_;
    int configuring_{0};
    bool connecting_{false};
    std::deque<DeferredStart> deferred_;
    std::optional<service::api::SubscribeRequest> subscribed_;
    std::optional<service::api::AcquisitionConfig> confirmed_config_;
};

} // namespace hantek::presentation
