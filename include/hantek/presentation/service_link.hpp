#pragma once
// Connection of the presentation layer to the acquisition service.
//
// Owns the RPC client, keeps acquisition requests ordered behind pending
// configurations and maintains the preview subscription. It knows nothing
// about channels, traces or QML; OscilloscopeController applies what it
// receives.
#include "hantek/presentation/acquisition_client.hpp"

#include <QObject>

#include <deque>
#include <functional>
#include <optional>

namespace hantek::presentation {

class ServiceLink : public QObject {
    Q_OBJECT
public:
    using StatusDone = std::function<void(rpc::Result<service::api::ServiceStatus>)>;

    explicit ServiceLink(QObject* parent = nullptr);

    void open(const QString& endpoint) {
        connecting_ = true;
        client_.connect_to(endpoint);
    }
    void close(const QString& reason = {});
    [[nodiscard]] bool ready() const { return client_.is_connected(); }
    [[nodiscard]] bool connecting() const { return connecting_; }
    AcquisitionClient& client() { return client_; }

    // Configurations are applied in order. A start requested while one is in
    // flight waits for it and is dropped if the service rejects it, so an
    // acquisition never runs with a configuration the user did not confirm.
    void configure(const service::api::AcquisitionConfig& config, StatusDone done);
    void start(const service::api::StartRequest& request, StatusDone done);
    // From a configure completion: discard the starts waiting behind it.
    void drop_deferred_starts() { deferred_.clear(); }

    template <class M> void call(const typename M::request_type& request,
                                 std::function<void(rpc::Result<typename M::response_type>)> done) {
        client_.call<M>(request, std::move(done));
    }

    // Subscribes (again) when the requested preview shape changed.
    void subscribe(const service::api::PreviewRequest& shape, std::uint32_t max_rate_hz, StatusDone done);
    void reset_subscription() { subscribed_.reset(); }

signals:
    void connected();
    void disconnected(const QString& reason);

private:
    struct DeferredStart {
        service::api::StartRequest request;
        StatusDone done;
    };
    AcquisitionClient client_;
    int configuring_{0};
    bool configure_failed_{false};
    bool connecting_{false};
    std::deque<DeferredStart> deferred_;
    std::optional<service::api::SubscribeRequest> subscribed_;
};

} // namespace hantek::presentation
