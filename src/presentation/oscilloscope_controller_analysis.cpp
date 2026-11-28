// OscilloscopeController: FFT, MATH, X-Y, cursors and reference traces computed from the displayed data.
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

// The spectrum is computed by SpectrumEngine from the channel window this
// controller currently displays.
void OscilloscopeController::setup_spectrum() {
    spectrum_.set_source([this](int channel, std::size_t points) -> std::expected<SpectrumEngine::Input, QString> {
        std::lock_guard lock(data_mutex_);
        if (channel < 0 || channel >= 8 || !latest_batch_.has_voltage_samples(channel))
            return std::unexpected(tr("Canal selecionado sem amostras para FFT."));
        if (!latest_batch_.is_sample_rate_valid()) return std::unexpected(tr("Taxa de amostragem indisponível para FFT."));
        const auto& samples = latest_batch_.channels[channel];
        if (samples.size() < 16)
            return std::unexpected(tr("FFT requer pelo menos 16 amostras. Trecho atual: %1.").arg(samples.size()));
        return SpectrumEngine::Input{
            std::vector<float>(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(std::min(samples.size(), points))),
            latest_batch_.sample_rate_hz};
    });
    // Deep Roll FFTs change what the service sends.
    connect(&spectrum_, &SpectrumEngine::configChanged, this, [this] { update_service_subscription(); });
}

void OscilloscopeController::refresh_replay_analysis() {
    int points;
    {
        std::lock_guard lock(data_mutex_);
        points = static_cast<int>(latest_batch_.max_voltage_sample_count());
    }
    if (analysis_window_points_ != points) {
        analysis_window_points_ = points;
        emit historyTelemetryChanged();
    }
    spectrum_.clear();
    spectrum_.request();
    trigger_math_calculation();
    trigger_xy_calculation();
    trigger_cursor_calculation();
}

void OscilloscopeController::trigger_fft_calculation(bool new_samples) {
    spectrum_.request(new_samples);
}

// The displayed window of a channel, for MATH and X-Y.
std::optional<ChannelWindow> OscilloscopeController::channel_window(int channel) const {
    std::lock_guard lock(data_mutex_);
    if (!latest_batch_.is_sample_rate_valid() || channel < 0 || channel >= 8 ||
        !latest_batch_.has_voltage_samples(channel))
        return std::nullopt;
    return ChannelWindow{latest_batch_.channels[channel], latest_batch_.sample_rate_hz,
                         latest_batch_.transforms[channel].unit};
}

// X-Y is computed by XyEngine from the same windows.
void OscilloscopeController::setup_xy() {
    xy_.set_source([this](int channel) { return channel_window(channel); });
}

// MATH is computed by MathEngine from the displayed channel windows.
void OscilloscopeController::setup_math() {
    math_.set_source([this](int channel) { return channel_window(channel); });
}







void OscilloscopeController::trigger_math_calculation() { math_.compute(); }





void OscilloscopeController::trigger_xy_calculation() { xy_.compute(); }

// Cursor readouts are computed by CursorEngine from the selected source.
void OscilloscopeController::setup_cursors() {
    cursors_.set_input([this](int source) -> std::optional<CursorEngine::Input> {
        if (source >= 0 && source < 8) {
            std::lock_guard lock(data_mutex_);
            if (!latest_batch_.has_voltage_samples(source)) return std::nullopt;
            const bool time_available = latest_batch_.is_sample_rate_valid();
            return CursorEngine::Input{latest_batch_.transforms[source].unit, latest_batch_.channels[source],
                                       latest_batch_.sample_rate_hz, time_available};
        }
        if (source == 8) {
            return math_.read([](const auto& r) -> std::optional<CursorEngine::Input> {
                if (!r.valid) return std::nullopt;
                return CursorEngine::Input{r.unit, r.samples, r.sample_rate_hz, true};
            });
        }
        if (source == 9) {
            return reference_.read([](const auto& ref) -> std::optional<CursorEngine::Input> {
                if (ref.empty()) return std::nullopt;
                const auto rate = ref.sample_rate_hz;
                return CursorEngine::Input{ref.unit, ref.samples, rate, std::isfinite(rate) && rate > 0.0};
            });
        }
        return std::nullopt;
    });
    connect(&cursors_, &CursorEngine::readoutsChanged, this, &OscilloscopeController::cursorReadoutsChanged);
}



void OscilloscopeController::trigger_cursor_calculation() { cursors_.compute(); }

// Reference trace (REF), held by ReferenceStore.
void OscilloscopeController::reference_replaced() {
    emit referenceChanged();
    if (cursors_.mode() > 0 && cursors_.source() == 9) trigger_cursor_calculation();
}

void OscilloscopeController::set_ref_enabled(bool enabled) {
    if (reference_.set_enabled(enabled)) reference_replaced();
}

QString OscilloscopeController::ref_name() const {
    return reference_.read([](const auto& r) { return QString::fromStdString(r.name); });
}
QString OscilloscopeController::ref_source_description() const {
    return reference_.read([](const auto& r) { return QString::fromStdString(r.source_description); });
}
int OscilloscopeController::ref_sample_count() const {
    return reference_.read([](const auto& r) { return static_cast<int>(r.samples.size()); });
}
double OscilloscopeController::ref_volt_div() const {
    return reference_.read([](const auto& r) { return r.display_volt_div; });
}
void OscilloscopeController::set_ref_volt_div(double vd) {
    if (vd <= 0.0) return;
    reference_.update([&](auto& r) { r.display_volt_div = vd; });
    emit referenceChanged();
}
double OscilloscopeController::ref_offset_volts() const {
    return reference_.read([](const auto& r) { return r.display_offset_volts; });
}
void OscilloscopeController::set_ref_offset_volts(double offset) {
    reference_.update([&](auto& r) { r.display_offset_volts = offset; });
    emit referenceChanged();
}
QString OscilloscopeController::ref_unit() const {
    return reference_.read([](const auto& r) { return QString::fromStdString(std::string(core::to_string(r.unit))); });
}
bool OscilloscopeController::ref_valid() const {
    return reference_.read([](const auto& r) { return !r.empty(); });
}
double OscilloscopeController::ref_sample_rate() const {
    return reference_.read([](const auto& r) { return r.sample_rate_hz; });
}

void OscilloscopeController::captureReference(int source_channel) {
    if (source_channel < 0 || source_channel >= 8) {
        set_ref_file_error("Canal de referência inválido.");
        return;
    }
    core::SampleBatch batch_copy;
    bool has_acquisition_metadata;
    {
        std::lock_guard lock(data_mutex_);
        batch_copy.copy_metadata_from(latest_batch_);
        batch_copy.channels[source_channel] = latest_batch_.channels[source_channel];
        has_acquisition_metadata = mode_ != 2 || service_analysis_has_transforms_;
    }
    auto ref = dsp::ReferenceManager::capture_from_channel(
        source_channel, batch_copy, batch_copy.transforms[source_channel], "REF");
    if (!has_acquisition_metadata) ref.acquisition.reset();
    if (ref.empty()) {
        set_ref_file_error("O canal selecionado ainda não tem amostras para capturar.");
        return;
    }
    ref.display_volt_div = channels_[source_channel].volt_div;
    ref.display_offset_volts = channels_[source_channel].offset_volts;
    reference_.set(std::move(ref));
    set_ref_file_error({});
    reference_replaced();
}

void OscilloscopeController::set_ref_file_error(QString error) {
    if (ref_file_error_ == error) return;
    ref_file_error_ = std::move(error);
    emit referenceFileErrorChanged();
}

static std::filesystem::path reference_path(const QString& path) {
    const QUrl url(path);
    return QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath();
}

bool OscilloscopeController::loadReferenceRfc(const QString& path, double sample_rate) {
    auto res = dsp::ReferenceManager::load_rfc_file(reference_path(path), core::VoltageRange::Range_20V, sample_rate);
    if (!res) {
        set_ref_file_error(QString::fromStdString(res.error()));
        return false;
    }
    reference_.set(std::move(*res));
    set_ref_file_error({});
    reference_replaced();
    return true;
}

bool OscilloscopeController::saveReferenceRfc(const QString& path) {
    auto res = dsp::ReferenceManager::save_rfc_file(reference_.snapshot(), reference_path(path));
    set_ref_file_error(res ? QString{} : QString::fromStdString(res.error()));
    return res.has_value();
}

bool OscilloscopeController::loadReferenceAmr(const QString& path, int channel, double sample_rate) {
    auto res = dsp::ReferenceManager::load_from_amr_file(reference_path(path), channel, sample_rate);
    if (!res) return false;
    reference_.set(std::move(*res));
    reference_replaced();
    return true;
}

void OscilloscopeController::clearReference() {
    reference_.clear();
    reference_replaced();
}

QList<double> OscilloscopeController::getReferenceSamples() const {
    return reference_.read([](const auto& r) {
        QList<double> list;
        list.reserve(static_cast<qsizetype>(r.samples.size()));
        for (float v : r.samples) list.append(static_cast<double>(v));
        return list;
    });
}

QString OscilloscopeController::getRefMeasurement(const QString& param) const {
    const auto ref = reference_.snapshot();
    if (ref.empty()) return "---";

    const auto& s = ref.statistics;
    const QString unit = QString::fromStdString(std::string(core::to_string(ref.unit)));
    const QString p = param.trimmed().toLower();

    auto format_time = [](float t_sec) -> QString {
        if (t_sec >= 1.0f) return QString::number(t_sec, 'f', 3) + " s";
        if (t_sec >= 1e-3f) return QString::number(t_sec * 1e3f, 'f', 2) + " ms";
        if (t_sec >= 1e-6f) return QString::number(t_sec * 1e6f, 'f', 1) + " µs";
        return QString::number(t_sec * 1e9f, 'f', 0) + " ns";
    };

    auto format_freq = [](float f_hz) -> QString {
        if (f_hz >= 1e6f) return QString::number(f_hz / 1e6f, 'f', 3) + " MHz";
        if (f_hz >= 1e3f) return QString::number(f_hz / 1e3f, 'f', 3) + " kHz";
        return QString::number(f_hz, 'f', 1) + " Hz";
    };

    // 12 Medidas de Nível
    if (p == "vpp" || p == "pp") return QString::number(s.vpp_volts, 'f', 2) + " " + unit;
    if (p == "vmax" || p == "max") return QString::number(s.max_volts, 'f', 2) + " " + unit;
    if (p == "vmin" || p == "min") return QString::number(s.min_volts, 'f', 2) + " " + unit;
    if (p == "vmean" || p == "mean") return QString::number(s.mean_volts, 'f', 2) + " " + unit;
    if (p == "vamp" || p == "amp") return QString::number(s.vamp_volts, 'f', 2) + " " + unit;
    if (p == "vtop" || p == "top") return QString::number(s.top_volts, 'f', 2) + " " + unit;
    if (p == "vbase" || p == "base") return QString::number(s.base_volts, 'f', 2) + " " + unit;
    if (p == "vmid" || p == "mid") return QString::number(s.mid_volts, 'f', 2) + " " + unit;
    if (p == "vrms" || p == "rms") return QString::number(s.rms_volts, 'f', 2) + " " + unit;
    if (p == "vcrms" || p == "crms" || p == "cycle_rms") {
        return s.cycle_rms_valid ? QString::number(s.cycle_rms_volts, 'f', 2) + " " + unit : "---";
    }
    if (p == "overshoot" || p == "+overshoot") {
        return s.overshoot_valid ? QString::number(s.overshoot_percent, 'f', 1) + " %" : "---";
    }
    if (p == "preshoot" || p == "-overshoot") {
        return s.overshoot_valid ? QString::number(s.preshoot_percent, 'f', 1) + " %" : "---";
    }

    // 8 Medidas Temporais
    if (p == "freq" || p == "frequency") {
        return s.freq_valid ? format_freq(s.estimated_freq_hz) : "---";
    }
    if (p == "period") {
        return s.freq_valid ? format_time(s.period_sec) : "---";
    }
    if (p == "rise" || p == "rise_time" || p == "risetime") {
        return s.rise_valid ? format_time(s.rise_time_sec) : "---";
    }
    if (p == "fall" || p == "fall_time" || p == "falltime") {
        return s.fall_valid ? format_time(s.fall_time_sec) : "---";
    }
    if (p == "pos_width" || p == "+width" || p == "pwidth") {
        return s.pulse_valid ? format_time(s.pos_width_sec) : "---";
    }
    if (p == "neg_width" || p == "-width" || p == "nwidth") {
        return s.pulse_valid ? format_time(s.neg_width_sec) : "---";
    }
    if (p == "pos_duty" || p == "+duty" || p == "duty") {
        return s.pulse_valid ? QString::number(s.pos_duty_cycle, 'f', 1) + " %" : "---";
    }
    if (p == "neg_duty" || p == "-duty") {
        return s.pulse_valid ? QString::number(s.neg_duty_cycle, 'f', 1) + " %" : "---";
    }

    return "---";
}

} // namespace hantek::presentation
