#include "hantek/presentation/service_link.hpp"

#include "hantek/service/ipc_limits.hpp"

namespace hantek::presentation {

namespace api = service::api;

namespace {
QString message(const rpc::RpcError& error) { return QString::fromStdString(error.message); }

// The configuration as the service reports it back, for comparisons.
api::AcquisitionConfig comparable(api::AcquisitionConfig config) {
    config.record.reset();
    config.single.reset();
    config.history_bytes.reset();
    return config;
}
} // namespace

ServiceLink::ServiceLink(QObject* parent) : QObject(parent) {
    connect(&client_, &AcquisitionClient::connected, this, [this] {
        connecting_ = false;
        emit connected();
    });
    connect(&client_, &AcquisitionClient::disconnected, this, [this](const QString& reason) {
        connecting_ = false;
        configuring_ = 0;
        deferred_.clear();
        subscribed_.reset();
        confirmed_config_.reset();
        emit disconnected(reason);
    });
    client_.on_status = [this](const api::ServiceStatus& status) {
        remember(status);
        if (on_status) {
            on_status(describe_status(status));
        }
    };
    client_.on_preview = [this](api::PreviewFrame &&frame) {
        if (!frame.has_data || !on_frame) {
            return;
        }
        on_frame(describe_frame(std::move(frame)));
    };
}

void ServiceLink::close(const QString& reason) {
    configuring_ = 0;
    deferred_.clear();
    subscribed_.reset();
    confirmed_config_.reset();
    connecting_ = false;
    const QSignalBlocker blocker(&client_);
    client_.abort(reason);
}

ServiceLink::RawDone ServiceLink::outcome(Done done) {
    return
        [this, done = std::move(done)](rpc::Result<api::ServiceStatus> reply) {
            if (!reply) {
                return done(std::unexpected(message(reply.error())));
            }
            remember(*reply);
            done(describe_status(*reply));
        };
}

ServiceLink::Configure ServiceLink::configure(const QString& device, const QJsonObject& settings, bool exact,
                                              std::function<void(Outcome, bool)> done) {
    const auto config = config_from(device, settings);
    if (!config) {
        return Configure::Invalid;
    }
    // An unchanged configuration is not resent: the service would only echo it.
    if (!exact && confirmed_config_ && client_.pending() == 0 &&
        comparable(*confirmed_config_) == *config) {
        return Configure::Unchanged;
    }
    ++configuring_;
    client_.call<api::Configure>(*config, [this, requested = *config, exact,
                                           done = std::move(done)](auto reply) {
        if (configuring_ > 0) {
            --configuring_;
        }
        bool confirmed = false;
        if (reply) {
            remember(*reply);
            auto applied = comparable(reply->config);
            auto expected = requested;
            // The service fills in trigger defaults; compare what was asked for.
            if (!expected.trigger) {
                applied.trigger.reset();
            }
            confirmed = applied == expected;
        }
        // Starts queued behind a refused or (for presets) unconfirmed configuration are dropped.
        if (!reply || (exact && !confirmed)) {
            deferred_.clear();
        }
        done(reply ? Outcome(describe_status(*reply)) : Outcome(std::unexpected(message(reply.error()))), confirmed);
        if (configuring_ == 0) {
            auto queued = std::move(deferred_);
            deferred_.clear();
            for (auto &entry : queued) {
                send_start(entry.request, entry.directory,
                           std::move(entry.done));
            }
        }
    });
    return Configure::Sent;
}

void ServiceLink::send_start(const api::StartRequest& request, const QString& directory, RawDone done) {
    if (configuring_ > 0) {
        deferred_.push_back({request, directory, std::move(done)});
        return;
    }
    if (directory.isEmpty()) {
        client_.call<api::Start>(request, std::move(done));
    } else {
        client_.call<api::StartInDirectory>(
            {request, directory.toStdString()},
            [done = std::move(done)](rpc::Result<api::ServiceStatus> reply) {
                if (!reply &&
                    reply.error().code == rpc::ErrorCode::UnknownMethod) {
                    reply.error().message =
                        "O serviço instalado não aceita escolher a pasta. Atualize o LibreScope ou use a pasta padrão.";
                }
                done(std::move(reply));
            });
    }
}

void ServiceLink::start(const RecordingOptions& options, bool single, bool record, Done done) {
    api::StartRequest request;
    if (single) {
        request.single = true;
    }
    request.record = record;
    if (!record) {
        send_start(request, {}, outcome(std::move(done)));
        return;
    }
    request.recording.rotate_bytes = options.rotate_bytes;
    request.recording.rotate_seconds = options.rotate_seconds;
    request.recording.disk_reserve_bytes = options.disk_reserve_bytes;
    request.recording.sync_on_close = options.sync_on_close;
    request.recording.flush_ms = options.flush_ms;
    send_start(request, options.directory, outcome(std::move(done)));
}

void ServiceLink::stop(bool cancel, Done done) {
    if (cancel) {
        client_.call<api::Cancel>({}, outcome(std::move(done)));
    } else {
        client_.call<api::Stop>({}, outcome(std::move(done)));
    }
}

void ServiceLink::set_history_budget(std::uint64_t bytes, Done done) {
    client_.call<api::ConfigureHistory>(api::HistoryBudget{bytes}, outcome(std::move(done)));
}

void ServiceLink::subscribe_preview(bool roll, int fft_points, Done done, bool force) {
    api::PreviewRequest shape;
    shape.positions = true;
    shape.analysis = true;
    if (roll) {
        shape.analysis_blocks = fft_points ? service::max_analysis_blocks : 4;
    }
    shape.analysis_points = static_cast<std::uint32_t>(fft_points);
    const api::SubscribeRequest request{shape, 20};
    if (force) {
        subscribed_.reset();
    }
    if (subscribed_ && subscribed_->shape == shape &&
        subscribed_->max_rate_hz == request.max_rate_hz) {
        return;
    }
    subscribed_ = request;
    client_.call<api::Subscribe>(request, outcome(std::move(done)));
}

void ServiceLink::start_generator(Done done) { client_.call<api::StartGenerator>({}, outcome(std::move(done))); }
void ServiceLink::stop_generator(Done done) { client_.call<api::StopGenerator>({}, outcome(std::move(done))); }
void ServiceLink::configure_generator(std::uint32_t period_us, std::vector<std::uint8_t> positions, Done done) {
    client_.call<api::ConfigureGenerator>(api::GeneratorConfig{period_us, std::move(positions)}, outcome(std::move(done)));
}

void ServiceLink::read_generator(std::function<void(std::expected<GeneratorPattern, QString>)> done) {
    client_.call<api::ReadGenerator>({}, [this,
                                          done = std::move(done)](auto reply) {
        if (!reply) {
            return done(std::unexpected(message(reply.error())));
        }
        remember(reply->status);
        done(GeneratorPattern{describe_status(reply->status), reply->supported, std::move(reply->pattern)});
    });
}

} // namespace hantek::presentation
