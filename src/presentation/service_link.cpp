#include "hantek/presentation/service_link.hpp"

namespace hantek::presentation {

namespace api = service::api;

ServiceLink::ServiceLink(QObject* parent) : QObject(parent) {
    connect(&client_, &AcquisitionClient::connected, this, [this] {
        connecting_ = false;
        emit connected();
    });
    connect(&client_, &AcquisitionClient::disconnected, this, [this](const QString& reason) {
        connecting_ = false;
        configuring_ = 0;
        configure_failed_ = false;
        deferred_.clear();
        subscribed_.reset();
        emit disconnected(reason);
    });
}

void ServiceLink::close(const QString& reason) {
    configuring_ = 0;
    configure_failed_ = false;
    deferred_.clear();
    subscribed_.reset();
    connecting_ = false;
    const QSignalBlocker blocker(&client_);
    client_.abort(reason);
}

void ServiceLink::configure(const api::AcquisitionConfig& config, StatusDone done) {
    ++configuring_;
    client_.call<api::Configure>(config, [this, done = std::move(done)](auto reply) {
        if (configuring_ > 0) --configuring_;
        if (!reply) {
            // Starts queued behind a rejected configuration are discarded.
            configure_failed_ = true;
            deferred_.clear();
        }
        done(reply);
        if (configuring_ == 0) {
            configure_failed_ = false;
            auto queued = std::move(deferred_);
            deferred_.clear();
            for (auto& entry : queued) start(entry.request, std::move(entry.done));
        }
    });
}

void ServiceLink::start(const api::StartRequest& request, StatusDone done) {
    if (configuring_ > 0) {
        deferred_.push_back({request, std::move(done)});
        return;
    }
    client_.call<api::Start>(request, std::move(done));
}

void ServiceLink::subscribe(const api::PreviewRequest& shape, std::uint32_t max_rate_hz, StatusDone done) {
    const api::SubscribeRequest request{shape, max_rate_hz};
    if (subscribed_ && subscribed_->shape == shape && subscribed_->max_rate_hz == max_rate_hz) return;
    subscribed_ = request;
    client_.call<api::Subscribe>(request, std::move(done));
}

} // namespace hantek::presentation
