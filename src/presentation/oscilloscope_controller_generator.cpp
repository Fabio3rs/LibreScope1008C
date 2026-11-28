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
    uint32_t period_us = 50;
    std::vector<uint8_t> positions;
    {
        std::lock_guard lock(generator_mutex_);
        period_us = static_cast<uint32_t>(std::clamp(std::round(generator_pattern_.step_us()), 1.0, 30000000.0));
        positions = generator_pattern_.to_byte_positions();
    }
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
            {
                std::lock_guard lock(generator_mutex_);
                generator_pattern_.set_point_count(res->size());
                for (size_t i = 0; i < res->size(); ++i) {
                    generator_pattern_.set_point_mask(i, (*res)[i]);
                }
            }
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

int OscilloscopeController::generator_point_count() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return static_cast<int>(generator_pattern_.point_count());
}

int OscilloscopeController::generator_track_count() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return static_cast<int>(generator_pattern_.track_count());
}

double OscilloscopeController::generator_step_us() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.step_us();
}

double OscilloscopeController::generator_frequency_hz() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.frequency_hz();
}

double OscilloscopeController::generator_rpm() const noexcept {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.rpm(true);
}

QString OscilloscopeController::generator_preset_name() const {
    std::lock_guard lock(generator_mutex_);
    return QString::fromStdString(generator_pattern_.name());
}

bool OscilloscopeController::loadGeneratorSqu(const QString& path) {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    auto res = generator::DigitalPatternModel::load_squ_file(QFileInfo(local).filesystemFilePath());
    if (!res.has_value()) {
        generator_last_error_ = QString::fromStdString(res.error());
        emit generatorStateChanged();
        return false;
    }
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_ = std::move(*res);
    }
    generator_last_error_.clear();
    emit generatorPatternChanged();
    emit generatorStateChanged();
    return true;
}

bool OscilloscopeController::saveGeneratorSqu(const QString& path) const {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    std::lock_guard lock(generator_mutex_);
    auto res = generator_pattern_.save_squ_file(QFileInfo(local).filesystemFilePath());
    return res.has_value();
}

bool OscilloscopeController::applyGeneratorPreset(const QString& presetName) {
    {
        std::lock_guard lock(generator_mutex_);
        if (presetName == "Default" || presetName == "Padrao") {
            generator_pattern_ = generator::DigitalPatternModel::make_default();
        } else if (presetName == "SquareWave" || presetName == "OndaQuadrada") {
            generator_pattern_ = generator::DigitalPatternModel::make_square_wave(1000.0, 40, 0.5);
        } else if (presetName == "CKP_60_2" || presetName == "CKP60_2") {
            generator_pattern_ = generator::DigitalPatternModel::make_ckp_60_2(1000.0, 720, true, 1, 90.0);
        } else if (presetName == "CKP_36_1" || presetName == "CKP36_1") {
            generator_pattern_ = generator::DigitalPatternModel::make_ckp_36_1(1000.0, 720, true, 1, 90.0);
        } else if (presetName == "StepperFull" || presetName == "PassoFull") {
            generator_pattern_ = generator::DigitalPatternModel::make_stepper_motor(200.0, generator::StepperMode::FullStep, 10);
        } else if (presetName == "StepperWave" || presetName == "PassoWave") {
            generator_pattern_ = generator::DigitalPatternModel::make_stepper_motor(200.0, generator::StepperMode::WaveDrive, 10);
        } else if (presetName == "StepperHalf" || presetName == "PassoHalf") {
            generator_pattern_ = generator::DigitalPatternModel::make_stepper_motor(400.0, generator::StepperMode::HalfStep, 10);
        } else {
            return false;
        }
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorPointCount(int points) {
    if (points <= 0 || points > 1440) return false;
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_point_count(static_cast<size_t>(points))) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorStepUs(double stepUs) {
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_step_us(stepUs)) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorFrequency(double freqHz) {
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_frequency_hz(freqHz)) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorRpm(double rpm, bool degrees720) {
    {
        std::lock_guard lock(generator_mutex_);
        if (!generator_pattern_.set_rpm(rpm, degrees720)) return false;
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::setGeneratorBit(int point, int track, bool high) {
    bool ok = false;
    {
        std::lock_guard lock(generator_mutex_);
        ok = generator_pattern_.set_bit(static_cast<size_t>(point), static_cast<size_t>(track), high);
    }
    if (ok) emit generatorPatternChanged();
    return ok;
}

bool OscilloscopeController::setGeneratorRange(int first, int last, int track, bool high) {
    {
        std::lock_guard lock(generator_mutex_);
        if (first < 0 || last < first || last >= static_cast<int>(generator_pattern_.point_count()) ||
            track < 0 || track >= generator_pattern_.track_count()) {
            return false;
        }
        generator_pattern_.set_track_pulse(track, first, last - first + 1, high);
    }
    emit generatorPatternChanged();
    return true;
}

bool OscilloscopeController::toggleGeneratorBit(int point, int track) {
    bool ok = false;
    {
        std::lock_guard lock(generator_mutex_);
        ok = generator_pattern_.toggle_bit(static_cast<size_t>(point), static_cast<size_t>(track));
    }
    if (ok) emit generatorPatternChanged();
    return ok;
}

void OscilloscopeController::invertGeneratorTrack(int track) {
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_.invert_track(static_cast<size_t>(track));
    }
    emit generatorPatternChanged();
}

void OscilloscopeController::clearGeneratorPattern() {
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_.clear_all();
    }
    emit generatorPatternChanged();
}

int OscilloscopeController::getGeneratorPointMask(int point) const {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_.get_point_mask(static_cast<size_t>(point));
}

QList<int> OscilloscopeController::getGeneratorTrackSamples(int track) const {
    std::vector<uint8_t> raw;
    {
        std::lock_guard lock(generator_mutex_);
        raw = generator_pattern_.get_track_samples(static_cast<size_t>(track));
    }
    QList<int> result;
    result.reserve(static_cast<qsizetype>(raw.size()));
    for (uint8_t v : raw) {
        result.append(v ? 1 : 0);
    }
    return result;
}

generator::DigitalPatternModel OscilloscopeController::generator_pattern_snapshot() const {
    std::lock_guard lock(generator_mutex_);
    return generator_pattern_;
}

QVariantMap OscilloscopeController::getGeneratorSummary() const {
    std::lock_guard lock(generator_mutex_);
    QVariantMap map;
    map["name"] = QString::fromStdString(generator_pattern_.name());
    map["running"] = generator_running_;
    map["points"] = static_cast<qulonglong>(generator_pattern_.point_count());
    map["tracks"] = static_cast<int>(generator_pattern_.track_count());
    map["step_us"] = generator_pattern_.step_us();
    map["period_us"] = generator_pattern_.total_period_us();
    map["frequency_hz"] = generator_pattern_.frequency_hz();
    map["rpm"] = generator_pattern_.rpm(true);
    map["valid"] = generator_pattern_.is_valid();
    map["error"] = QString::fromStdString(generator_pattern_.validation_error());
    return map;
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
