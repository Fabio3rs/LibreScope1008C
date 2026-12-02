#include "hantek/presentation/generator_output.hpp"

#include "hantek/presentation/service_link.hpp"

namespace hantek::presentation {

namespace {
QString device_error_text(core::DeviceError error) {
    const auto text = core::to_string(error);
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}
} // namespace

void GeneratorOutput::local_failure(core::DeviceError error) {
    origin_ = "unknown";
    last_error_ = device_error_text(error);
    emit stateChanged();
}

bool GeneratorOutput::start() {
    if (service_.attached && service_.attached()) {
        return remote(Command::Start);
    }
    if (!simulator_) {
        return false;
    }
    if (!configured_) {
        (void)upload();
    }
    if (auto started = simulator_->start_generator(); !started) {
        local_failure(started.error());
        return false;
    }
    running_ = true;
    origin_ = "inferred_confirmed";
    last_error_.clear();
    emit stateChanged();
    return true;
}

bool GeneratorOutput::stop() {
    if (service_.attached && service_.attached()) {
        return remote(Command::Stop);
    }
    if (!simulator_) {
        return false;
    }
    if (!simulator_->stop_generator()) {
        return false;
    }
    running_ = false;
    origin_ = "inferred_confirmed";
    last_error_.clear();
    emit stateChanged();
    return true;
}

bool GeneratorOutput::upload() {
    auto [period_us, positions] = editor_.upload();
    if (positions.empty()) {
        return false;
    }
    if (service_.attached && service_.attached()) {
        return remote(Command::Upload, period_us, std::move(positions));
    }
    if (!simulator_) {
        return false;
    }
    if (auto configured = simulator_->configure_generator(period_us, positions); !configured) {
        local_failure(configured.error());
        return false;
    }
    backend_points_ = static_cast<int>(positions.size());
    backend_step_us_ = period_us;
    configured_ = true;
    origin_ = "inferred_confirmed";
    last_error_.clear();
    emit stateChanged();
    return true;
}

bool GeneratorOutput::readback() {
    if (service_.attached && service_.attached()) {
        return remote(Command::Readback);
    }
    if (!simulator_) {
        return false;
    }
    auto pattern = simulator_->readback_generator_pattern();
    if (!pattern) {
        if (pattern.error() == core::DeviceError::NotSupported) {
            readback_supported_ = false;
            emit stateChanged();
            return false;
        }
        local_failure(pattern.error());
        return false;
    }
    editor_.assign_points(*pattern);
    backend_points_ = static_cast<int>(pattern->size());
    origin_ = "device_reported";
    last_error_.clear();
    emit patternChanged();
    emit stateChanged();
    return true;
}

bool GeneratorOutput::remote(Command command, std::uint32_t period_us, std::vector<std::uint8_t> positions) {
    if (request_pending_) {
        return false;
    }
    if (!service_.link || !service_.link->ready()) {
        last_error_ = tr("Serviço desconectado");
        emit stateChanged();
        return false;
    }
    request_pending_ = true;
    last_error_.clear();
    const auto failed = [this](const QString &error) {
        if (service_.report_failure) {
            service_.report_failure(error);
        }
        last_error_ = error.isEmpty() ? tr("Resposta inválida do serviço") : error;
        origin_ = "unknown";
        request_pending_ = false;
        emit stateChanged();
    };
    const auto confirmed = [this, failed](ServiceLink::Outcome outcome) {
        if (!outcome) {
            return failed(outcome.error());
        }
        if (service_.apply_status) {
            service_.apply_status(*outcome);
        }
        request_pending_ = false;
        emit stateChanged();
    };
    switch (command) {
    case Command::Start: service_.link->start_generator(confirmed); break;
    case Command::Stop: service_.link->stop_generator(confirmed); break;
    case Command::Upload: service_.link->configure_generator(period_us, std::move(positions), confirmed); break;
    case Command::Readback:
        service_.link->read_generator([this, failed](auto reply) {
            if (!reply) {
                return failed(reply.error());
            }
            if (service_.apply_status) {
                service_.apply_status(reply->status);
            }
            apply_readback(reply->supported, reply->pattern);
            request_pending_ = false;
            emit stateChanged();
        });
        break;
    }
    emit stateChanged();
    return true;
}

void GeneratorOutput::apply_readback(bool supported, const std::vector<std::uint8_t>& points) {
    readback_supported_ = supported;
    if (!supported) {
        return;
    }
    if (points.empty() || points.size() > generator::DigitalPatternModel::kMaxPoints) {
        origin_ = "unknown";
        last_error_ = tr("Tabela de retorno do gerador inválida");
        return;
    }
    editor_.assign_points(points);
    emit patternChanged();
}

void GeneratorOutput::apply_remote(const RemoteGenerator& g) {
    const RemoteGenerator current{running_, configured_, output_uncertain_, origin_, last_error_, backend_points_,
                                  backend_step_us_};
    if (current == g) {
        return;
    }
    running_ = g.running;
    configured_ = g.configured;
    output_uncertain_ = g.output_uncertain;
    origin_ = g.origin;
    last_error_ = g.error;
    backend_points_ = g.points;
    backend_step_us_ = g.step_us;
    emit stateChanged();
}

void GeneratorOutput::connection_lost() {
    if (!request_pending_) {
        return;
    }
    request_pending_ = false;
    origin_ = "unknown";
    last_error_ = tr("Operação do gerador interrompida. Estado remoto desconhecido.");
    emit stateChanged();
}

void GeneratorOutput::forget() {
    output_uncertain_ = false;
    backend_points_ = 0;
    backend_step_us_ = 0;
    origin_ = "unknown";
    emit stateChanged();
}

void GeneratorOutput::mark_unknown() {
    origin_ = "unknown";
    emit stateChanged();
}

void GeneratorOutput::restore(bool configured) {
    configured_ = configured;
    running_ = false;
    emit stateChanged();
}

void GeneratorOutput::report_error(const QString& error) {
    if (last_error_ == error) {
        return;
    }
    last_error_ = error;
    emit stateChanged();
}

} // namespace hantek::presentation
