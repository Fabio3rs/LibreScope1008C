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

void OscilloscopeController::set_fft_enabled(bool enabled) {
    if (fft_enabled_ != enabled) {
        fft_enabled_ = enabled;
        update_service_subscription();
        emit fftEnabledChanged(enabled);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_channel(int ch) {
    if (fft_channel_ != ch && ch >= 0 && ch < 8) {
        fft_channel_ = ch;
        emit fftChannelChanged(ch);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_window(int win) {
    if (fft_window_ != win && win >= 0 && win <= 5) {
        fft_window_ = win;
        emit fftWindowChanged(win);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_scale(int sc) {
    if (fft_scale_ != sc && sc >= 0 && sc <= 3) {
        fft_scale_ = sc;
        emit fftScaleChanged(sc);
        trigger_fft_calculation();
    }
}

void OscilloscopeController::set_fft_size(int sz) {
    if (fft_size_ != sz && dsp::FftProcessor::valid_configured_size(sz)) {
        fft_size_ = sz;
        update_service_subscription();
        emit fftSizeChanged(sz);
        trigger_fft_calculation();
    }
}

double OscilloscopeController::fft_peak_frequency() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.peak_frequency;
}

double OscilloscopeController::fft_peak_magnitude() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.peak_magnitude;
}

double OscilloscopeController::fft_frequency_step() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.frequency_step;
}

double OscilloscopeController::fft_nyquist_frequency() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.nyquist_frequency;
}

double OscilloscopeController::fft_window_duration() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.window_duration;
}

bool OscilloscopeController::fft_valid() const {
    std::lock_guard lock(fft_mutex_);
    return latest_fft_.valid;
}

QVariantList OscilloscopeController::getFftMagnitudes() const {
    std::lock_guard lock(fft_mutex_);
    QVariantList list;
    list.reserve(static_cast<qsizetype>(latest_fft_.magnitudes.size()));
    for (double v : latest_fft_.magnitudes) {
        list.append(v);
    }
    return list;
}

QVariantList OscilloscopeController::getFftEnvelope(int columns) const {
    std::lock_guard lock(fft_mutex_);
    const auto& bins = latest_fft_.magnitudes;
    if (columns <= 0 || bins.size() < 2) return {};
    const auto buckets = std::min(bins.size(), static_cast<size_t>(std::min(columns, 4096)));
    if (fft_envelope_buckets_ == buckets && !fft_envelope_cache_.isEmpty())
        return fft_envelope_cache_;
    QVariantList points;
    points.reserve(static_cast<qsizetype>(2 * buckets + 2));
    const auto append = [&](size_t index) {
        const double x = static_cast<double>(index) / static_cast<double>(bins.size() - 1);
        points.append(QPointF(x, bins[index]));
    };
    append(0);
    for (size_t bucket = 0; bucket < buckets; ++bucket) {
        const auto begin = bins.begin() + bucket * bins.size() / buckets;
        const auto end = bins.begin() + (bucket + 1) * bins.size() / buckets;
        const auto [minimum, maximum] = std::minmax_element(begin, end);
        const auto [first, last] = std::minmax(minimum, maximum);
        if (first != bins.begin() && first != bins.end() - 1) append(first - bins.begin());
        if (last != first && last != bins.end() - 1) append(last - bins.begin());
    }
    append(bins.size() - 1);
    fft_envelope_buckets_ = buckets;
    fft_envelope_cache_ = std::move(points);
    return fft_envelope_cache_;
}

QVariantList OscilloscopeController::getFftPhases() const {
    std::lock_guard lock(fft_mutex_);
    QVariantList list;
    list.reserve(static_cast<qsizetype>(latest_fft_.phases.size()));
    for (double v : latest_fft_.phases) {
        list.append(v);
    }
    return list;
}

QVariantList OscilloscopeController::getFftFrequencies() const {
    std::lock_guard lock(fft_mutex_);
    QVariantList list;
    const size_t n = latest_fft_.magnitudes.size();
    list.reserve(static_cast<qsizetype>(n));
    for (size_t i = 0; i < n; ++i) {
        list.append(static_cast<double>(i) * latest_fft_.frequency_step);
    }
    return list;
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
    {
        std::lock_guard lock(fft_mutex_);
        latest_fft_ = {};
    }
    emit fftResultUpdated();
    trigger_fft_calculation();
    trigger_math_calculation();
    trigger_xy_calculation();
    trigger_cursor_calculation();
}

QString OscilloscopeController::fft_status_text() const {
    if (!fft_enabled_) return tr("FFT desativada.");
    if (fft_valid()) return {};
    {
        std::lock_guard lock(data_mutex_);
        if (fft_channel_ < 0 || fft_channel_ >= 8 || !latest_batch_.has_voltage_samples(fft_channel_))
            return tr("Canal selecionado sem amostras para FFT.");
        if (!latest_batch_.is_sample_rate_valid())
            return tr("Taxa de amostragem indisponível para FFT.");
        const auto count = latest_batch_.channels[fft_channel_].size();
        if (count < 16)
            return tr("FFT requer pelo menos 16 amostras. Trecho atual: %1.").arg(count);
    }
    if (fft_pending_) return tr("Calculando FFT…");
    return tr("Trecho atual sem espectro válido.");
}

void OscilloscopeController::trigger_fft_calculation(bool new_samples) {
    const auto request = ++fft_request_;
    if (!new_samples) {
        ++fft_configuration_revision_;
        bool invalidated = false;
        {
            std::lock_guard lock(fft_mutex_);
            invalidated = latest_fft_.valid;
            latest_fft_ = {};
        }
        if (invalidated) emit fftResultUpdated();
    }
    if (!fft_enabled_) {
        if (!new_samples) emit fftStatusChanged();
        return;
    }

    const size_t sz = static_cast<size_t>(fft_size_ > 0 ? fft_size_ : 1024);
    std::vector<float> samples;
    double rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (fft_channel_ >= 0 && fft_channel_ < 8 && latest_batch_.has_voltage_samples(fft_channel_) &&
            latest_batch_.is_sample_rate_valid()) {
            const auto& channel = latest_batch_.channels[fft_channel_];
            if (channel.size() >= 16) {
                if (fft_pending_) return;
                samples.assign(channel.begin(), channel.begin() + std::min(channel.size(), sz));
                rate = latest_batch_.sample_rate_hz;
            }
        }
    }

    if (samples.size() < 16 || rate <= 0.0) {
        ++fft_configuration_revision_;
        {
            std::lock_guard lock(fft_mutex_);
            latest_fft_ = {};
        }
        emit fftResultUpdated();
        emit fftStatusChanged();
        return;
    }

    const auto win = static_cast<dsp::FftWindowType>(std::clamp(fft_window_, 0, 5));
    const auto sc = static_cast<dsp::FftScaleType>(std::clamp(fft_scale_, 0, 3));
    const auto configuration = fft_configuration_revision_;
    fft_pending_ = true;
    auto* watcher = new QFutureWatcher<dsp::FftResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, configuration] {
        watcher->deleteLater();
        fft_pending_ = false;
        if (fft_enabled_ && configuration == fft_configuration_revision_) {
            {
                std::lock_guard lock(fft_mutex_);
                latest_fft_ = watcher->result();
                fft_envelope_cache_.clear();
            }
            emit fftResultUpdated();
            emit fftStatusChanged();
        }
        if (fft_enabled_ && request != fft_request_) trigger_fft_calculation(true);
    });
    watcher->setFuture(QtConcurrent::run([s = std::move(samples), rate, win, sc, sz] {
        return dsp::FftProcessor::compute(s, rate, win, sc, sz);
    }));
    if (!fft_valid()) emit fftStatusChanged();
}

void OscilloscopeController::set_math_enabled(bool enabled) {
    if (math_enabled_ != enabled) {
        math_enabled_ = enabled;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_operator(int op) {
    if (math_operator_ != op && op >= 0 && op <= 4) {
        math_operator_ = op;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_channel_a(int ch) {
    if (math_channel_a_ != ch && ch >= 0 && ch < 8) {
        math_channel_a_ = ch;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_channel_b(int ch) {
    if (math_channel_b_ != ch && ch >= 0 && ch < 8) {
        math_channel_b_ = ch;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_scalar_b(double val) {
    if (math_scalar_b_ != val) {
        math_scalar_b_ = val;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

void OscilloscopeController::set_math_use_scalar_b(bool use) {
    if (math_use_scalar_b_ != use) {
        math_use_scalar_b_ = use;
        emit mathConfigChanged();
        trigger_math_calculation();
    }
}

QString OscilloscopeController::math_unit() const {
    std::lock_guard lock(math_mutex_);
    return QString::fromUtf8(core::to_string(latest_math_.unit).data());
}

QString OscilloscopeController::math_status() const {
    std::lock_guard lock(math_mutex_);
    if (!latest_math_.error_message.empty()) {
        return QString::fromStdString(latest_math_.error_message);
    }
    return QString::fromUtf8(dsp::to_string(latest_math_.status).data());
}

bool OscilloscopeController::math_valid() const {
    std::lock_guard lock(math_mutex_);
    return latest_math_.valid;
}

QList<double> OscilloscopeController::getMathSamples() const {
    std::lock_guard lock(math_mutex_);
    QList<double> list;
    list.reserve(static_cast<qsizetype>(latest_math_.samples.size()));
    for (float v : latest_math_.samples) {
        list.append(static_cast<double>(v));
    }
    return list;
}

QString OscilloscopeController::getMathMeasurement(const QString& param) const {
    std::lock_guard lock(math_mutex_);
    if (!latest_math_.valid) return "---";
    const auto& s = latest_math_.statistics;
    const QString unit = QString::fromUtf8(core::to_string(latest_math_.unit).data());
    const QString p = param.toLower();

    auto format_time = [](float t_sec) -> QString {
        if (t_sec <= 0.0f) return "0.0 s";
        if (t_sec >= 1.0f) return QString::number(t_sec, 'f', 3) + " s";
        if (t_sec >= 1e-3f) return QString::number(t_sec * 1e3f, 'f', 3) + " ms";
        if (t_sec >= 1e-6f) return QString::number(t_sec * 1e6f, 'f', 3) + " us";
        return QString::number(t_sec * 1e9f, 'f', 1) + " ns";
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

void OscilloscopeController::trigger_math_calculation() {
    if (!math_enabled_) return;

    std::vector<float> samples_a, samples_b;
    double rate_a = 0.0, rate_b = 0.0;
    core::PhysicalUnit unit_a = core::PhysicalUnit::Volts;
    core::PhysicalUnit unit_b = core::PhysicalUnit::Volts;

    {
        std::lock_guard lock(data_mutex_);
        if (latest_batch_.is_sample_rate_valid() && math_channel_a_ >= 0 && math_channel_a_ < 8 &&
            latest_batch_.has_voltage_samples(math_channel_a_)) {
            samples_a = latest_batch_.channels[math_channel_a_];
            rate_a = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(math_channel_a_) < latest_batch_.transforms.size()) {
                unit_a = latest_batch_.transforms[math_channel_a_].unit;
            } else if (math_channel_a_ >= 0 && math_channel_a_ < 8) {
                unit_a = channels_[math_channel_a_].profile.probe.unit;
            }
        }
        if (latest_batch_.is_sample_rate_valid() && !math_use_scalar_b_ && math_channel_b_ >= 0 &&
            math_channel_b_ < 8 && latest_batch_.has_voltage_samples(math_channel_b_)) {
            samples_b = latest_batch_.channels[math_channel_b_];
            rate_b = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(math_channel_b_) < latest_batch_.transforms.size()) {
                unit_b = latest_batch_.transforms[math_channel_b_].unit;
            } else if (math_channel_b_ >= 0 && math_channel_b_ < 8) {
                unit_b = channels_[math_channel_b_].profile.probe.unit;
            }
        }
    }

    const auto op = static_cast<dsp::MathOperator>(std::clamp(math_operator_, 0, 4));
    dsp::MathResult res;
    if (math_use_scalar_b_) {
        res = dsp::MathProcessor::compute_scalar(
            op, samples_a, rate_a, unit_a, static_cast<float>(math_scalar_b_));
    } else {
        res = dsp::MathProcessor::compute(
            op, samples_a, rate_a, unit_a, samples_b, rate_b, unit_b);
    }

    {
        std::lock_guard lock(math_mutex_);
        latest_math_ = std::move(res);
    }
    emit mathResultUpdated();
}

void OscilloscopeController::set_xy_mode_enabled(bool enabled) {
    if (xy_mode_enabled_ != enabled) {
        xy_mode_enabled_ = enabled;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

void OscilloscopeController::set_xy_channel_x(int ch) {
    if (xy_channel_x_ != ch && ch >= 0 && ch < 8) {
        xy_channel_x_ = ch;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

void OscilloscopeController::set_xy_channel_y(int ch) {
    if (xy_channel_y_ != ch && ch >= 0 && ch < 8) {
        xy_channel_y_ = ch;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

void OscilloscopeController::set_xy_deskew_seconds(double s) {
    if (xy_deskew_seconds_ != s) {
        xy_deskew_seconds_ = s;
        emit xyConfigChanged();
        trigger_xy_calculation();
    }
}

double OscilloscopeController::xy_estimated_phase_deg() const {
    std::lock_guard lock(xy_mutex_);
    return latest_xy_.estimated_phase_deg;
}

bool OscilloscopeController::xy_phase_valid() const {
    std::lock_guard lock(xy_mutex_);
    return latest_xy_.phase_valid;
}

QString OscilloscopeController::xy_unit_x() const {
    std::lock_guard lock(xy_mutex_);
    return QString::fromUtf8(core::to_string(latest_xy_.unit_x).data());
}

QString OscilloscopeController::xy_unit_y() const {
    std::lock_guard lock(xy_mutex_);
    return QString::fromUtf8(core::to_string(latest_xy_.unit_y).data());
}

bool OscilloscopeController::xy_valid() const {
    std::lock_guard lock(xy_mutex_);
    return latest_xy_.valid;
}

QVariantList OscilloscopeController::getXyPoints() const {
    std::lock_guard lock(xy_mutex_);
    QVariantList list;
    list.reserve(static_cast<qsizetype>(latest_xy_.points.size()));
    for (const auto& pt : latest_xy_.points) {
        QVariantMap map;
        map["x"] = static_cast<double>(pt.x);
        map["y"] = static_cast<double>(pt.y);
        map["valid"] = pt.valid;
        list.append(map);
    }
    return list;
}

void OscilloscopeController::resetXyPlot() {
    {
        std::lock_guard lock(xy_mutex_);
        latest_xy_ = {};
    }
    emit xyDataUpdated();
}

void OscilloscopeController::trigger_xy_calculation() {
    if (!xy_mode_enabled_) return;

    std::vector<float> samples_x, samples_y;
    double rate_x = 0.0, rate_y = 0.0;
    core::PhysicalUnit unit_x = core::PhysicalUnit::Volts;
    core::PhysicalUnit unit_y = core::PhysicalUnit::Volts;

    {
        std::lock_guard lock(data_mutex_);
        if (latest_batch_.is_sample_rate_valid() && xy_channel_x_ >= 0 && xy_channel_x_ < 8 &&
            latest_batch_.has_voltage_samples(xy_channel_x_)) {
            samples_x = latest_batch_.channels[xy_channel_x_];
            rate_x = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(xy_channel_x_) < latest_batch_.transforms.size()) {
                unit_x = latest_batch_.transforms[xy_channel_x_].unit;
            } else if (xy_channel_x_ >= 0 && xy_channel_x_ < 8) {
                unit_x = channels_[xy_channel_x_].profile.probe.unit;
            }
        }
        if (latest_batch_.is_sample_rate_valid() && xy_channel_y_ >= 0 && xy_channel_y_ < 8 &&
            latest_batch_.has_voltage_samples(xy_channel_y_)) {
            samples_y = latest_batch_.channels[xy_channel_y_];
            rate_y = latest_batch_.sample_rate_hz;
            if (static_cast<size_t>(xy_channel_y_) < latest_batch_.transforms.size()) {
                unit_y = latest_batch_.transforms[xy_channel_y_].unit;
            } else if (xy_channel_y_ >= 0 && xy_channel_y_ < 8) {
                unit_y = channels_[xy_channel_y_].profile.probe.unit;
            }
        }
    }

    auto res = dsp::XyProcessor::compute(
        samples_x, rate_x, unit_x,
        samples_y, rate_y, unit_y,
        xy_deskew_seconds_);

    {
        std::lock_guard lock(xy_mutex_);
        latest_xy_ = std::move(res);
    }
    emit xyDataUpdated();
}

void OscilloscopeController::set_cursor_mode(int mode) {
    if (cursor_mode_ != mode && mode >= 0 && mode <= 4) {
        cursor_mode_ = mode;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor_source(int source) {
    if (cursor_source_ != source && source >= 0 && source <= 9) {
        cursor_source_ = source;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor1_time(double t) {
    if (cursor1_time_ != t) {
        cursor1_time_ = t;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor2_time(double t) {
    if (cursor2_time_ != t) {
        cursor2_time_ = t;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor1_voltage(double v) {
    if (cursor1_voltage_ != v) {
        cursor1_voltage_ = v;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::set_cursor2_voltage(double v) {
    if (cursor2_voltage_ != v) {
        cursor2_voltage_ = v;
        emit cursorConfigChanged();
        trigger_cursor_calculation();
    }
}

void OscilloscopeController::setCursor1Position(double time_s, double volt) {
    cursor1_time_ = time_s;
    cursor1_voltage_ = volt;
    emit cursorConfigChanged();
    trigger_cursor_calculation();
}

void OscilloscopeController::setCursor2Position(double time_s, double volt) {
    cursor2_time_ = time_s;
    cursor2_voltage_ = volt;
    emit cursorConfigChanged();
    trigger_cursor_calculation();
}

void OscilloscopeController::moveCursorDelta(int cursor_index, double dt_s, double dv) {
    if (cursor_index == 1) {
        cursor1_time_ += dt_s;
        cursor1_voltage_ += dv;
    } else if (cursor_index == 2) {
        cursor2_time_ += dt_s;
        cursor2_voltage_ += dv;
    } else {
        cursor1_time_ += dt_s;
        cursor1_voltage_ += dv;
        cursor2_time_ += dt_s;
        cursor2_voltage_ += dv;
    }
    emit cursorConfigChanged();
    trigger_cursor_calculation();
}

QString OscilloscopeController::cursor_time1_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_t1);
}

QString OscilloscopeController::cursor_time2_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_t2);
}

QString OscilloscopeController::cursor_delta_time() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_dt);
}

QString OscilloscopeController::cursor_inv_delta_time() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_inv_dt);
}

QString OscilloscopeController::cursor_volt1_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_v1);
}

QString OscilloscopeController::cursor_volt2_readout() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_v2);
}

QString OscilloscopeController::cursor_delta_voltage() const {
    std::lock_guard lock(cursor_mutex_);
    return QString::fromStdString(latest_cursors_.str_dv);
}

bool OscilloscopeController::cursor_valid() const {
    std::lock_guard lock(cursor_mutex_);
    if (latest_cursors_.mode == dsp::CursorMode::Vertical) return latest_cursors_.dt_valid;
    if (latest_cursors_.mode == dsp::CursorMode::Horizontal) return latest_cursors_.dv_valid;
    if (latest_cursors_.mode == dsp::CursorMode::Crosshair) return latest_cursors_.dt_valid && latest_cursors_.dv_valid;
    if (latest_cursors_.mode == dsp::CursorMode::Tracking) return latest_cursors_.dt_valid && latest_cursors_.v1_valid && latest_cursors_.v2_valid;
    return false;
}

void OscilloscopeController::trigger_cursor_calculation() {
    if (cursor_mode_ == 0) {
        {
            std::lock_guard lock(cursor_mutex_);
            latest_cursors_ = {};
        }
        emit cursorReadoutsChanged();
        return;
    }

    const auto mode = static_cast<dsp::CursorMode>(std::clamp(cursor_mode_, 0, 4));
    const auto readout = [&](core::PhysicalUnit unit, std::span<const float> samples = {},
                             double rate = 0.0, bool time_available = true) {
        const auto unavailable = std::numeric_limits<double>::quiet_NaN();
        return dsp::CursorSystem::update(mode, cursor_source_, unit,
                                         time_available ? cursor1_time_ : unavailable,
                                         time_available ? cursor2_time_ : unavailable,
                                         cursor1_voltage_, cursor2_voltage_,
                                         samples, rate);
    };
    auto res = [&] {
        if (cursor_source_ >= 0 && cursor_source_ < 8) {
            std::lock_guard lock(data_mutex_);
            if (latest_batch_.has_voltage_samples(cursor_source_)) {
                const auto unit = static_cast<size_t>(cursor_source_) < latest_batch_.transforms.size()
                    ? latest_batch_.transforms[cursor_source_].unit
                    : channels_[cursor_source_].profile.probe.unit;
                const bool time_available = latest_batch_.is_sample_rate_valid();
                return readout(unit, latest_batch_.channels[cursor_source_],
                               time_available ? latest_batch_.sample_rate_hz : 0.0, time_available);
            }
        } else if (cursor_source_ == 8) {
            std::lock_guard lock(math_mutex_);
            if (latest_math_.valid) {
                return readout(latest_math_.unit, latest_math_.samples, latest_math_.sample_rate_hz);
            }
        } else if (cursor_source_ == 9) {
            std::lock_guard lock(ref_mutex_);
            if (!latest_ref_.empty()) {
                const auto rate = latest_ref_.sample_rate_hz;
                const bool time_available = std::isfinite(rate) && rate > 0.0;
                return readout(latest_ref_.unit, latest_ref_.samples, rate, time_available);
            }
        }
        return readout(core::PhysicalUnit::Volts);
    }();

    {
        std::lock_guard lock(cursor_mutex_);
        latest_cursors_ = std::move(res);
    }
    emit cursorReadoutsChanged();
}

// Implementações do controle de Curva de Referência (G25)
void OscilloscopeController::set_ref_enabled(bool enabled) {
    if (ref_enabled_ != enabled) {
        ref_enabled_ = enabled;
        emit referenceChanged();
        if (cursor_mode_ > 0 && cursor_source_ == 9) {
            trigger_cursor_calculation();
        }
    }
}

QString OscilloscopeController::ref_name() const {
    std::lock_guard lock(ref_mutex_);
    return QString::fromStdString(latest_ref_.name);
}

QString OscilloscopeController::ref_source_description() const {
    std::lock_guard lock(ref_mutex_);
    return QString::fromStdString(latest_ref_.source_description);
}

int OscilloscopeController::ref_sample_count() const {
    std::lock_guard lock(ref_mutex_);
    return static_cast<int>(latest_ref_.samples.size());
}

double OscilloscopeController::ref_volt_div() const {
    std::lock_guard lock(ref_mutex_);
    return latest_ref_.display_volt_div;
}

void OscilloscopeController::set_ref_volt_div(double vd) {
    if (vd <= 0.0) return;
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_.display_volt_div = vd;
    }
    emit referenceChanged();
}

double OscilloscopeController::ref_offset_volts() const {
    std::lock_guard lock(ref_mutex_);
    return latest_ref_.display_offset_volts;
}

void OscilloscopeController::set_ref_offset_volts(double offset) {
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_.display_offset_volts = offset;
    }
    emit referenceChanged();
}

QString OscilloscopeController::ref_unit() const {
    std::lock_guard lock(ref_mutex_);
    return QString::fromStdString(std::string(core::to_string(latest_ref_.unit)));
}

bool OscilloscopeController::ref_valid() const {
    std::lock_guard lock(ref_mutex_);
    return !latest_ref_.empty();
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

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = std::move(ref);
        ref_enabled_ = true;
    }

    set_ref_file_error({});
    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
}

double OscilloscopeController::ref_sample_rate() const {
    std::lock_guard lock(ref_mutex_);
    return latest_ref_.sample_rate_hz;
}

void OscilloscopeController::set_ref_file_error(QString error) {
    if (ref_file_error_ == error) return;
    ref_file_error_ = std::move(error);
    emit referenceFileErrorChanged();
}

bool OscilloscopeController::loadReferenceRfc(const QString& path, double sample_rate) {
    const QUrl url(path);
    auto res = dsp::ReferenceManager::load_rfc_file(
        QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath(),
        core::VoltageRange::Range_20V, sample_rate);
    if (!res) {
        set_ref_file_error(QString::fromStdString(res.error()));
        return false;
    }

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = std::move(*res);
        ref_enabled_ = true;
    }

    set_ref_file_error({});
    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
    return true;
}

bool OscilloscopeController::saveReferenceRfc(const QString& path) {
    dsp::ReferenceTrace ref_copy;
    {
        std::lock_guard lock(ref_mutex_);
        ref_copy = latest_ref_;
    }

    const QUrl url(path);
    auto res = dsp::ReferenceManager::save_rfc_file(ref_copy, QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath());
    set_ref_file_error(res ? QString{} : QString::fromStdString(res.error()));
    return res.has_value();
}

bool OscilloscopeController::loadReferenceAmr(const QString& path, int channel, double sample_rate) {
    const QUrl url(path);
    auto res = dsp::ReferenceManager::load_from_amr_file(
        QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath(), channel, sample_rate);
    if (!res) {
        return false;
    }

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = std::move(*res);
        ref_enabled_ = true;
    }

    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
    return true;
}

void OscilloscopeController::clearReference() {
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = {};
        ref_enabled_ = false;
    }

    emit referenceChanged();
    if (cursor_mode_ > 0 && cursor_source_ == 9) {
        trigger_cursor_calculation();
    }
}

QList<double> OscilloscopeController::getReferenceSamples() const {
    std::lock_guard lock(ref_mutex_);
    QList<double> list;
    list.reserve(static_cast<qsizetype>(latest_ref_.samples.size()));
    for (float v : latest_ref_.samples) {
        list.append(static_cast<double>(v));
    }
    return list;
}

QString OscilloscopeController::getRefMeasurement(const QString& param) const {
    std::lock_guard lock(ref_mutex_);
    if (latest_ref_.empty()) return "---";

    const auto& s = latest_ref_.statistics;
    const QString unit = QString::fromStdString(std::string(core::to_string(latest_ref_.unit)));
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
