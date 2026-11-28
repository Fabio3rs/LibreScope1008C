// OscilloscopeController: Digital pattern generator: pattern editing and simulated or service output.
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/dsp/measurements.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QFutureWatcher>
#include <QPromise>
#include <QUrl>
#include <QtConcurrentRun>
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/storage/scope_csv.hpp"
#include <QJsonDocument>
#include <QJsonArray>
#include "hantek/service/socket_name.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/protocol/packets.hpp"
#include <QLocale>
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include "hantek/storage/scope_set.hpp"
#include <cmath>
#include <filesystem>
#include <tuple>
#include "hantek/core/amr_parser.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/automotive/catalog.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"

namespace hantek::presentation {

bool OscilloscopeController::startGenerator() {
    if (mode_ == 2) {
        return request_service_generator<service::api::StartGenerator>({});
    }
    if (sim_device_) {
        if (!generator_configured_) {
            (void)uploadGeneratorPattern();
        }
        auto res = sim_device_->start_generator();
        if (res.has_value()) {
            generator_running_ = true;
            generator_state_origin_ = "inferred_confirmed";
            generator_last_error_.clear();
            emit generatorStateChanged();
            return true;
        } else {
            generator_state_origin_ = "unknown";
            const auto err_view = to_string(res.error());
            generator_last_error_ = QString::fromUtf8(err_view.data(), static_cast<qsizetype>(err_view.size()));
            emit generatorStateChanged();
            return false;
        }
    }
    return false;
}

bool OscilloscopeController::stopGenerator() {
    if (mode_ == 2) {
        return request_service_generator<service::api::StopGenerator>({});
    }
    if (sim_device_) {
        const auto res = sim_device_->stop_generator();
        if (!res) return false;
        generator_running_ = false;
        generator_state_origin_ = "inferred_confirmed";
        generator_last_error_.clear();
        emit generatorStateChanged();
        return true;
    }
    return false;
}

bool OscilloscopeController::uploadGeneratorPattern() {
    auto [period_us, positions] = generator_editor_.upload();
    if (positions.empty()) return false;

    if (mode_ == 2) {
        return request_service_generator<service::api::ConfigureGenerator>(
            service::api::GeneratorConfig{period_us, std::move(positions)});
    }
    if (sim_device_) {
        auto res = sim_device_->configure_generator(period_us, positions);
        if (res.has_value()) {
            generator_backend_points_ = static_cast<int>(positions.size());
            generator_backend_step_us_ = period_us;
            generator_configured_ = true;
            generator_state_origin_ = "inferred_confirmed";
            generator_last_error_.clear();
            emit generatorStateChanged();
            return true;
        } else {
            generator_state_origin_ = "unknown";
            const auto err_view = to_string(res.error());
            generator_last_error_ = QString::fromUtf8(err_view.data(), static_cast<qsizetype>(err_view.size()));
            emit generatorStateChanged();
            return false;
        }
    }
    return false;
}

bool OscilloscopeController::readbackGeneratorPattern() {
    if (mode_ == 2) {
        return request_service_generator<service::api::ReadGenerator>({});
    }
    if (sim_device_) {
        auto res = sim_device_->readback_generator_pattern();
        if (res.has_value()) {
            generator_editor_.assign_points(*res);
            generator_backend_points_ = static_cast<int>(res->size());
            generator_state_origin_ = "device_reported";
            generator_last_error_.clear();
            emit generatorPatternChanged();
            emit generatorStateChanged();
            return true;
        } else {
            if (res.error() == core::DeviceError::NotSupported) {
                generator_readback_supported_ = false;
                emit generatorStateChanged();
                return false;
            }
            generator_state_origin_ = "unknown";
            const auto err_view = to_string(res.error());
            generator_last_error_ = QString::fromUtf8(err_view.data(), static_cast<qsizetype>(err_view.size()));
            emit generatorStateChanged();
            return false;
        }
    }
    return false;
}

void OscilloscopeController::set_generator_running(bool running) {
    if (running) {
        (void)startGenerator();
    } else {
        (void)stopGenerator();
    }
}

generator::DigitalPatternModel OscilloscopeController::generator_pattern_snapshot() const {
    return generator_editor_.snapshot();
}

void OscilloscopeController::report_generator_error(const QString& error) {
    if (generator_last_error_ == error) return;
    generator_last_error_ = error;
    emit generatorStateChanged();
}

// ============================================================================
// Persistência de Sessões, Configurações e Preferências (G32)
// ============================================================================

void OscilloscopeController::set_theme(const QString& t) {
    if (theme_ != t) {
        theme_ = t;
        emit preferencesChanged();
        emit channelConfigChanged(-1);
    }
}

void OscilloscopeController::set_grid_style(const QString& s) {
    if (grid_style_ != s) {
        grid_style_ = s;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_grid_intensity(double i) {
    i = std::clamp(i, 0.05, 1.0);
    if (std::abs(grid_intensity_ - i) > 1e-4) {
        grid_intensity_ = i;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_grid(bool show) {
    if (show_grid_ != show) {
        show_grid_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_sidebar(bool show) {
    if (show_sidebar_ != show) {
        show_sidebar_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_measurements(bool show) {
    if (show_measurements_ != show) {
        show_measurements_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_language(const QString& lang) {
    if (language_ != lang) {
        language_ = lang;
        emit preferencesChanged();
        emit measurementsUpdated();
    }
}

} // namespace hantek::presentation
