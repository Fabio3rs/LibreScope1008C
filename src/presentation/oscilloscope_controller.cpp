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

#include "oscilloscope_controller_colors.hpp"

namespace hantek::presentation {


static const QStringList TIMEBASE_LABELS = {
    "2.4 MSa/s (500 ns/div)",
    "800 kSa/s (1.25 µs/div)",
    "400 kSa/s (2.5 µs/div)",
    "200 kSa/s (5 µs/div)",
    "80 kSa/s (12.5 µs/div)",
    "40 kSa/s (25 µs/div)",
    "20 kSa/s (50 µs/div)",
    "8 kSa/s (125 µs/div)",
    "4 kSa/s (250 µs/div)",
    "2 kSa/s (500 µs/div)"
};

OscilloscopeController::OscilloscopeController(QObject* parent)
    : QObject(parent)
{
    for (size_t i = 0; i < 8; ++i) {
        channels_[i].active = (i < 4); // Primeiros 4 canais ativos por padrão
        channels_[i].volt_div = 1.0;
        channels_[i].offset_volts = 0.0;
        channels_[i].color = OFFICIAL_CHANNEL_COLORS[i];
        channels_[i].probe_type = calibration::ProbeType::Voltage1X;
        channels_[i].profile = calibration::CalibrationProfile::make_nominal(
            static_cast<uint8_t>(i), core::VoltageRange::Range_20V);
        channels_[i].inverted = false;
    }

    sim_device_ = std::make_unique<backends::SimulatedDevice>();
    (void)sim_device_->open();

    sim_device_->set_data_callback([this](const core::SampleBatch& batch) {
        std::lock_guard<std::mutex> lock(data_mutex_);
        latest_batch_ = batch;
    });

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &OscilloscopeController::on_timer_tick);

    setup_service();
    setup_spectrum();
    setup_math();
    setup_xy();
    setup_cursors();
    start();
}

OscilloscopeController::~OscilloscopeController() {
    replay_.stop.request_stop();
    cancel_replay_index();
    if (replay_.export_cancel) replay_.export_cancel->store(true);
    if (mode_ == 2) detach_service();
    else stop();
}

void OscilloscopeController::start() {
    if (replay_.index_cancel || replay_.scope_csv_loaded || replay_.drc) return;
    if (can_export_replay()) {
        if (replay_.gap_neighbor && replay_.gap_neighbor->showing_before) showGapNeighbor();
        if (replay_.eof) {
            if (replay_.index) {
                replay_.block = 0;
                replay_.eof = false;
            } else if (!loadLsrecFile(replay_.path)) return;
        }
        is_running_ = true;
        timer_->start(100);
        emit runningChanged(true);
        advance_replay();
        return;
    }
    if (mode_ == 2) {
        if (!service_ready()) attach_service();
        else request_service_acquisition(false);
        return;
    }
    if (!sim_device_) return;
    if (!sim_device_->is_acquiring()) {
        sync_synthetic_channels();
        (void)sim_device_->start_acquisition(core::AcquisitionMode::Triggered);
    }
    is_running_ = true;
    timer_->start(33); // ~30 FPS refresh rate
    emit runningChanged(true);
}

void OscilloscopeController::stop() {
    if (mode_ == 2) { request_service_stop(false); return; }
    if (sim_device_ && sim_device_->is_acquiring()) {
        (void)sim_device_->stop_acquisition();
    }
    is_running_ = false;
    timer_->stop();
    emit runningChanged(false);
}

double OscilloscopeController::usbChannelRate(const QString& mode, int rate, int mask) const {
    if (mask < 1 || mask > 255 || rate < 0 || size_t(rate) >= core::selectable_sample_rates.size()) return 0;
    const auto acquisition = mode == "scan" ? core::AcquisitionMode::Scan :
        mode == "roll" ? core::AcquisitionMode::Roll : core::AcquisitionMode::Triggered;
    const auto code = core::selectable_sample_rates[rate];
    if (!protocol::supports_usb_rate(acquisition, code)) return 0;
    return service::configured_channel_rate_hz("usb", acquisition, code, std::popcount(static_cast<unsigned>(mask)));
}

QVariantList OscilloscopeController::serviceRateOptions(const QString& device, const QString& mode, int preTrigger) const {
    const bool usb = device == "usb";
    const auto acquisition = mode == "scan" ? core::AcquisitionMode::Scan :
        mode == "roll" ? core::AcquisitionMode::Roll : core::AcquisitionMode::Triggered;
    QVariantList options;
    if (preTrigger < 0)
        preTrigger = device == service_device_ && mode == service_mode() ? service_config_.value("pre_trigger_percent").toInt(50) : 50;
    for (size_t i = 0; i < core::selectable_sample_rates.size(); ++i) {
        const auto code = core::selectable_sample_rates[i];
        if (usb ? !protocol::supports_usb_rate(acquisition, code)
                : (mode == "scan" || code == core::SampleRateCode::Rate_Roll)) continue;
        if (i == 0 && usb && preTrigger != 50) continue;
        const bool words = usb && mode != "triggered";
        const double hz = words ? protocol::continuous_word_rate_hz(acquisition, code) :
            usb ? protocol::triggered_aggregate_rate_hz(code) : core::aggregate_sample_rate_hz(code);
        const double scale = words ? 1 : hz >= 1e6 ? 1e6 : hz >= 1000 ? 1000 : 1;
        const QString unit = words ? tr(" palavras/s") : scale == 1e6 ? " MSa/s" : scale == 1000 ? " kSa/s" : " Sa/s";
        options.append(QVariantMap{{"id", static_cast<int>(i)}, {"hz", hz},
            {"label", QLocale().toString(hz / scale, 'g', 6) + unit}});
    }
    return options;
}

void OscilloscopeController::single() {
    if (replay_.index_cancel || replay_.scope_csv_loaded || replay_.drc) return;
    if (mode_ == 2) {
        request_service_acquisition(true);
        return;
    }
    if (can_export_replay()) {
        stop();
        if (replay_.gap_neighbor && replay_.gap_neighbor->showing_before) showGapNeighbor();
        else advance_replay();
        return;
    }
    if (sim_device_) {
        sync_synthetic_channels();
        sim_device_->set_single_shot(true);
        (void)sim_device_->start_acquisition(core::AcquisitionMode::Triggered);
        is_running_ = true;
        acquisition_state_ = "armed";
        emit runningChanged(true);
        emit acquisitionStateChanged(acquisition_state_);
    }
}

void OscilloscopeController::cancelAcquisition() {
    if (mode_ == 2) {
        request_service_stop(true);
    } else {
        stop();
    }
    acquisition_state_ = "ready";
    emit acquisitionStateChanged(acquisition_state_);
}

void OscilloscopeController::set_mode(int mode) {
    if (mode_ == mode || mode < 0 || mode > 2) return;
    if (mode_ == 2) detach_service();
    else stop();
    {
        std::lock_guard lock(data_mutex_);
        latest_batch_ = {}; local_history_last_.reset();
        service_display_ = {};
        service_analysis_has_transforms_ = false;
        service_display_positions_ = {};
        service_source_span_ = {};
    }
    mode_ = mode;
    replay_.scope_csv_loaded = false;
    generator_output_uncertain_ = false;
    generator_backend_points_ = 0;
    generator_backend_step_us_ = 0;
    generator_state_origin_ = "unknown";
    emit generatorStateChanged();
    display_sample_rate_hz_ = 0.0;
    refresh_replay_analysis();
    replay_.stop.request_stop();
    cancel_replay_index();
    replay_.reader.reset();
    replay_.index.reset();
    replay_.drc.reset();
    emit replayOverviewChanged();
    replay_.gap_neighbor.reset();
    replay_.position.clear();
    emit replayPositionChanged();
    service_config_ = {};
    service_gap_pending_ = false;
    service_hidden_mask_ = 0;
    emit triggerConfigChanged();
    for (int ch = 0; ch < 8; ++ch) emit channelConfigChanged(ch);

    if (mode_ == 0) {
        // Sintético
        sim_device_->use_synthetic_mode(true);
        current_preset_name_ = "Padrão (Senoides Sintéticas)";
        current_amr_file_ = "";
        emit currentPresetNameChanged(current_preset_name_);
        emit currentAmrFileChanged(current_amr_file_);
        start();
    } else if (mode_ == 1) {
        // Modo Replay (aguarda arquivo)
    } else if (mode_ == 2) {
        start(); // attach to the existing session; only an explicit start begins recording
    }

    emit modeChanged(mode_);
}

void OscilloscopeController::set_timebase_index(int index) {
    if (index < 0 || index >= TIMEBASE_LABELS.size()) return;
    timebase_index_ = index;
    if (sim_device_ && mode_ != 2) {
        auto rate = core::selectable_sample_rates[index];
        (void)sim_device_->configure_sample_rate(rate);
    }
    emit timebaseIndexChanged(timebase_index_);
}

QString OscilloscopeController::timebase_string() const {
    if (timebase_index_ >= 0 && timebase_index_ < TIMEBASE_LABELS.size()) {
        return TIMEBASE_LABELS[timebase_index_];
    }
    return "Desconhecido";
}

int OscilloscopeController::trigger_channel() const {
    if (mode_ != 2) return trigger_channel_;
    const auto mask = static_cast<unsigned>(service_channel_mask());
    if (!mask || !service_config_.contains("trigger")) return -1;
    return service_config_.value("trigger_channel").toInt(std::countr_zero(mask) + 1) - 1;
}

double OscilloscopeController::trigger_level() const {
    return mode_ == 2 ? service_config_.value("trigger_level_volts").toDouble() : trigger_level_;
}

int OscilloscopeController::trigger_slope() const {
    return mode_ == 2 ? int(service_config_.value("trigger_edge") == "falling") : trigger_slope_;
}

void OscilloscopeController::set_trigger_channel(int ch) {
    if (mode_ != 2 && ch >= 0 && ch < 8 && ch != trigger_channel_) {
        trigger_channel_ = ch;
        emit triggerConfigChanged();
    }
}

void OscilloscopeController::set_trigger_level(double level) {
    if (mode_ == 2 || !std::isfinite(level) || level == trigger_level_) return;
    trigger_level_ = level;
    emit triggerConfigChanged();
}

void OscilloscopeController::set_trigger_slope(int slope) {
    if (mode_ == 2 || slope == trigger_slope_) return;
    trigger_slope_ = slope;
    emit triggerConfigChanged();
}

bool OscilloscopeController::isChannelActive(int ch) const {
    if (mode_ == 2 && ch >= 0 && ch < 8)
        return (service_channel_mask() & ~service_hidden_mask_ & (1 << ch)) != 0;
    if (ch >= 0 && ch < 8) return channels_[ch].active;
    return false;
}

void OscilloscopeController::setChannelActive(int ch, bool active) {
    if (mode_ == 2) {
        if (ch >= 0 && ch < 8 && (service_channel_mask() & (1 << ch)) && isChannelActive(ch) != active) {
            if (active) service_hidden_mask_ &= ~(1 << ch);
            else service_hidden_mask_ |= 1 << ch;
            emit channelConfigChanged(ch);
        }
        return;
    }
    if (ch >= 0 && ch < 8 && channels_[ch].active != active) {
        channels_[ch].active = active;
        sync_synthetic_channels();
        emit channelConfigChanged(ch);
    }
}

void OscilloscopeController::sync_synthetic_channels() {
    if (mode_ != 0 || !sim_device_) return;
    uint8_t mask = 0;
    for (size_t ch = 0; ch < channels_.size(); ++ch)
        if (channels_[ch].active) mask |= 1u << ch;
    sim_device_->set_enabled_channels(mask);
}

double OscilloscopeController::getChannelVoltDiv(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].volt_div;
    return 1.0;
}

void OscilloscopeController::setChannelVoltDiv(int ch, double voltDiv) {
    if (ch >= 0 && ch < 8 && std::isfinite(voltDiv) && voltDiv > 0.0) {
        channels_[ch].volt_div = voltDiv;
        emit channelConfigChanged(ch);
    }
}

double OscilloscopeController::getChannelOffset(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].offset_volts;
    return 0.0;
}

void OscilloscopeController::setChannelOffset(int ch, double offset) {
    if (ch >= 0 && ch < 8 && std::isfinite(offset)) {
        channels_[ch].offset_volts = offset;
        emit channelConfigChanged(ch);
    }
}

QString OscilloscopeController::getChannelProbe(int ch) const {
    if (ch >= 0 && ch < 8) return QString::fromStdString(channels_[ch].profile.probe.name);
    return "1X (Direta)";
}

void OscilloscopeController::setChannelProbe(int ch, const QString& probeName) {
    if (ch < 0 || ch >= 8) return;
    auto ptype = calibration::probe_type_from_string(probeName.toStdString());
    if (!ptype) return;
    auto spec = calibration::get_standard_probe(*ptype);
    channels_[ch].probe_type = *ptype;
    channels_[ch].profile.probe = spec;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].probe_attenuation = spec.scale_factor;
            latest_batch_.transforms[ch].unit = spec.unit;
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
}

bool OscilloscopeController::isChannelInverted(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].inverted;
    return false;
}

void OscilloscopeController::setChannelInverted(int ch, bool inverted) {
    if (ch < 0 || ch >= 8 || channels_[ch].inverted == inverted) return;
    channels_[ch].inverted = inverted;
    channels_[ch].profile.inverted = inverted;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].inverted = inverted;
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
}

QString OscilloscopeController::getChannelUnit(int ch) const {
    if (ch >= 0 && ch < 8) {
        std::lock_guard lock(data_mutex_);
        const bool use_batch_unit = (mode_ == 2 && stats_[ch].valid) ||
            (latest_batch_.source == core::SignalSource::RecordingReplay && latest_batch_.has_voltage_samples(ch));
        const auto unit = use_batch_unit
            ? latest_batch_.transforms[ch].unit : channels_[ch].profile.probe.unit;
        const auto symbol = core::to_string(unit);
        return QString::fromUtf8(symbol.data(), symbol.size());
    }
    return "V";
}

QVariantList OscilloscopeController::getAvailableProbes() const {
    QVariantList list;
    for (const auto& probe : calibration::standard_probes()) {
        QJsonObject obj;
        obj["name"] = QString::fromStdString(probe.name);
        obj["type"] = QString::fromLatin1(calibration::to_string(probe.type).data());
        obj["scale"] = probe.scale_factor;
        obj["unit"] = QString::fromUtf8(core::to_string(probe.unit).data());
        obj["is_current_clamp"] = probe.is_current_clamp;
        list.append(obj);
    }
    return list;
}

void OscilloscopeController::tareChannel(int ch) {
    if (ch < 0 || ch >= 8) return;
    const float current_mean = stats_[ch].mean_volts;
    channels_[ch].profile.user_zero_offset -= current_mean;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].cal_offset -= current_mean;
        }
    }
    emit channelConfigChanged(ch);
}

QJsonObject OscilloscopeController::getChannelCalibrationProfile(int ch) const {
    if (ch < 0 || ch >= 8) return {};
    auto j11 = channels_[ch].profile.to_json();
    return QJsonDocument::fromJson(QByteArray::fromStdString(j11.dump())).object();
}

bool OscilloscopeController::applyChannelCalibrationProfile(int ch, const QJsonObject& profileJson) {
    if (ch < 0 || ch >= 8) return false;
    std::string err;
    const auto j11 = json11::Json::parse(QJsonDocument(profileJson).toJson(QJsonDocument::Compact).toStdString(), err);
    if (!err.empty() || !j11.is_object()) return false;
    auto parsed = calibration::CalibrationProfile::from_json(j11);
    if (!parsed) return false;

    channels_[ch].profile = *parsed;
    channels_[ch].inverted = parsed->inverted;
    channels_[ch].probe_type = parsed->probe.type;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch] = parsed->to_transform();
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
    return true;
}

void OscilloscopeController::setChannelCustomProbe(int ch, const QString& name, double scale, const QString& unit, double userOffset) {
    if (ch < 0 || ch >= 8 || scale <= 0.0) return;
    calibration::ProbeSpec spec;
    spec.type = calibration::ProbeType::Custom;
    spec.name = name.toStdString();
    spec.scale_factor = static_cast<float>(scale);
    spec.unit = (unit == "A" || unit == "mA") ? core::PhysicalUnit::Amperes : core::PhysicalUnit::Volts;
    spec.is_current_clamp = (unit == "A" || unit == "mA");
    spec.max_physical_range = 1000.0f;

    channels_[ch].profile.probe = spec;
    channels_[ch].profile.user_zero_offset = static_cast<float>(userOffset);
    channels_[ch].probe_type = calibration::ProbeType::Custom;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (mode_ != 2 && latest_batch_.source != core::SignalSource::RecordingReplay) {
            latest_batch_.transforms[ch].probe_attenuation = spec.scale_factor;
            latest_batch_.transforms[ch].unit = spec.unit;
            latest_batch_.transforms[ch].cal_offset = static_cast<float>(userOffset);
        }
    }
    emit channelConfigChanged(ch);
    emit triggerConfigChanged();
}

QColor OscilloscopeController::getChannelColor(int ch) const {
    if (ch < 0 || ch >= 8) return QColor(Qt::white);

    // Paletas temáticas adaptativas para bancada ensolarada ou alto contraste
    if (theme_ == "light") {
        static const std::array<QColor, 8> light_palette = {
            QColor("#B45309"), QColor("#0284C7"), QColor("#BE185D"), QColor("#15803D"),
            QColor("#C2410C"), QColor("#1D4ED8"), QColor("#7E22CE"), QColor("#334155")
        };
        return light_palette[ch];
    }
    if (theme_ == "high_contrast") {
        static const std::array<QColor, 8> hc_palette = {
            QColor("#FFFF00"), QColor("#00FFFF"), QColor("#FF00FF"), QColor("#00FF00"),
            QColor("#FF8000"), QColor("#0080FF"), QColor("#C000FF"), QColor("#FFFFFF")
        };
        return hc_palette[ch];
    }
    return channels_[ch].color;
}

QString OscilloscopeController::getMeasurement(int ch, const QString& param) const {
    if (ch < 0 || ch >= 8) return "---";
    const auto& s = stats_[ch];
    if (!s.valid) return "---";
    const QString unit = getChannelUnit(ch);
    const QString p = param.toLower();

    const QLocale loc = (language_ == "en-US") ? QLocale(QLocale::English, QLocale::UnitedStates)
                                               : (language_ == "es-ES" ? QLocale(QLocale::Spanish, QLocale::Spain)
                                                                       : QLocale(QLocale::Portuguese, QLocale::Brazil));

    auto format_time = [&loc](float t_sec) -> QString {
        if (t_sec <= 0.0f) return loc.toString(0.0, 'f', 1) + " s";
        if (t_sec >= 1.0f) return loc.toString(t_sec, 'f', 3) + " s";
        if (t_sec >= 1e-3f) return loc.toString(t_sec * 1e3f, 'f', 3) + " ms";
        if (t_sec >= 1e-6f) return loc.toString(t_sec * 1e6f, 'f', 3) + " us";
        return loc.toString(t_sec * 1e9f, 'f', 1) + " ns";
    };

    auto format_freq = [&loc](float f_hz) -> QString {
        if (f_hz >= 1e6f) return loc.toString(f_hz / 1e6f, 'f', 3) + " MHz";
        if (f_hz >= 1e3f) return loc.toString(f_hz / 1e3f, 'f', 3) + " kHz";
        return loc.toString(f_hz, 'f', 1) + " Hz";
    };

    // 12 Medidas de Nível / Tensão
    const auto format_level = [&loc, &unit](double value) -> QString {
        return std::isfinite(value) ? loc.toString(value, 'f', 2) + " " + unit : "---";
    };
    if (p == "vpp") return format_level(s.vpp_volts);
    if (p == "vmax") return format_level(s.max_volts);
    if (p == "vmin") return format_level(s.min_volts);
    if (p == "vmean") return format_level(s.mean_volts);
    if (p == "vamp") return format_level(s.vamp_volts);
    if (p == "vtop") return format_level(s.top_volts);
    if (p == "vbase") return format_level(s.base_volts);
    if (p == "vmid") return format_level(s.mid_volts);
    if (p == "vrms") return format_level(s.rms_volts);
    if (p == "vcrms" || p == "crms" || p == "cycle_rms") {
        return s.cycle_rms_valid ? loc.toString(s.cycle_rms_volts, 'f', 2) + " " + unit : "---";
    }
    if (p == "overshoot" || p == "+overshoot") {
        return s.overshoot_valid ? loc.toString(s.overshoot_percent, 'f', 1) + " %" : "---";
    }
    if (p == "preshoot" || p == "-overshoot") {
        return s.overshoot_valid ? loc.toString(s.preshoot_percent, 'f', 1) + " %" : "---";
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
        return s.pulse_valid ? loc.toString(s.pos_duty_cycle, 'f', 1) + " %" : "---";
    }
    if (p == "neg_duty" || p == "-duty") {
        return s.pulse_valid ? loc.toString(s.neg_duty_cycle, 'f', 1) + " %" : "---";
    }

    return "---";
}

bool OscilloscopeController::applyPreset(const QString& presetId) {
    return mode_ == 2 ? request_service_preset(presetId) : apply_confirmed_preset(presetId);
}

bool OscilloscopeController::apply_confirmed_preset(const QString& presetId) {
    auto p = automotive::PresetDatabase::find_by_id(presetId.toStdString());
    if (!p.has_value()) return false;

    // 1. Snapshot para rollback transacional em caso de erro
    const auto backup_channels = channels_;
    const auto backup_timebase = timebase_index_;
    const auto backup_trig_ch = trigger_channel_;
    const auto backup_trig_lvl = trigger_level_;
    const auto backup_trig_slope = trigger_slope_;
    const auto backup_preset_name = current_preset_name_;
    const auto backup_diag = diagnostic_text_;

    try {
        // Service acquisition controls come from the acknowledged remote settings.
        // Preserve the local simulator and replay settings when changing a service preset.
        if (mode_ != 2) {
            // 2. Aplicar configurações de canais individuais
            const size_t preset_ch_count = p->channel_configs.size();
            for (size_t i = 0; i < 8; ++i) {
                if (i < preset_ch_count) {
                    const auto& cfg = p->channel_configs[i];
                    channels_[i].active = cfg.enabled;
                    channels_[i].volt_div = cfg.volt_div;
                    channels_[i].offset_volts = cfg.offset_volts;
                    channels_[i].probe_type = cfg.probe_type;
                    channels_[i].inverted = cfg.inverted;
                    channels_[i].profile.probe = calibration::get_standard_probe(cfg.probe_type);

                    // Atualizar escala e unidade do canal no lote sob mutex
                    {
                        std::lock_guard<std::mutex> lock(data_mutex_);
                        if (latest_batch_.source != core::SignalSource::RecordingReplay) {
                            latest_batch_.transforms[i].probe_attenuation = channels_[i].profile.probe.scale_factor;
                            latest_batch_.transforms[i].unit = channels_[i].profile.probe.unit;
                        }
                    }
                } else {
                    channels_[i].active = false;
                }
                emit channelConfigChanged(static_cast<int>(i));
            }

            // 3. Aplicar taxa de amostragem / base de tempo
            int target_tb_index = 3; // 200 kSa/s default
            for (size_t tb = 0; tb < core::selectable_sample_rates.size(); ++tb) {
                if (core::selectable_sample_rates[tb] == p->sample_rate) {
                    target_tb_index = static_cast<int>(tb);
                    break;
                }
            }
            set_timebase_index(target_tb_index);

            // 4. Aplicar trigger
            trigger_channel_ = p->trigger.channel;
            trigger_level_ = p->trigger.level_volts;
            trigger_slope_ = (p->trigger.slope == core::TriggerSlope::Rising) ? 0 : 1;
            emit triggerConfigChanged();

            // 5. Configurar hardware ou simulador
            if (sim_device_) {
                (void)sim_device_->configure_sample_rate(p->sample_rate);
                for (size_t i = 0; i < 8; ++i) {
                    core::ChannelConfig ch_cfg;
                    ch_cfg.enabled = channels_[i].active;
                    ch_cfg.range = (i < preset_ch_count) ? p->channel_configs[i].range : core::VoltageRange::Range_20V;
                    ch_cfg.probe_attenuation = channels_[i].profile.probe.scale_factor;
                    ch_cfg.offset_volts = static_cast<float>(channels_[i].offset_volts);
                    (void)sim_device_->configure_channel(static_cast<uint8_t>(i), ch_cfg);
                }
            }
        }

        // 6. Separar sobreposição de referência (G25/G26) sem interromper aquisição viva
        if (!p->reference_wfm_path.empty()) {
            auto resolved_path = automotive::PresetDatabase::resolve_reference_path(p->reference_wfm_path);
            if (resolved_path.has_value()) {
                loadReferenceAmr(QString::fromStdString(*resolved_path), 0);
            } else {
                clearReference();
            }
        } else {
            clearReference();
        }

        // 7. Atualizar identificadores e diagnóstico
        current_preset_name_ = QString::fromStdString(p->name);
        diagnostic_text_ = QString::fromStdString(p->description + "\n\nProcedimento: " + p->help_procedure);
        emit currentPresetNameChanged(current_preset_name_);
        emit diagnosticTextChanged(diagnostic_text_);

        return true;
    } catch (...) {
        // Rollback transacional
        channels_ = backup_channels;
        timebase_index_ = backup_timebase;
        trigger_channel_ = backup_trig_ch;
        trigger_level_ = backup_trig_lvl;
        trigger_slope_ = backup_trig_slope;
        current_preset_name_ = backup_preset_name;
        diagnostic_text_ = backup_diag;
        for (int i = 0; i < 8; ++i) emit channelConfigChanged(i);
        emit timebaseIndexChanged(timebase_index_);
        emit triggerConfigChanged();
        emit currentPresetNameChanged(current_preset_name_);
        emit diagnosticTextChanged(diagnostic_text_);
        return false;
    }
}

QVariantList OscilloscopeController::getPresetCategories() const {
    return QVariantList{
        "Todas as Categorias",
        "Ignição (Primária & Secundária)",
        "Atuadores e Injetores",
        "Sensores do Motor",
        "Redes de Comunicação (CAN/LIN)",
        "Carga e Partida"
    };
}

QVariantList OscilloscopeController::getPresetsForCategory(int categoryIndex) const {
    QVariantList list;
    const auto& presets = automotive::PresetDatabase::get_all_presets();

    for (const auto& p : presets) {
        bool match = (categoryIndex == 0);
        if (categoryIndex == 1 && p.category == automotive::DiagnosticCategory::Ignition) match = true;
        if (categoryIndex == 2 && p.category == automotive::DiagnosticCategory::Actuators) match = true;
        if (categoryIndex == 3 && p.category == automotive::DiagnosticCategory::Sensors) match = true;
        if (categoryIndex == 4 && p.category == automotive::DiagnosticCategory::CommunicationBus) match = true;
        if (categoryIndex == 5 && p.category == automotive::DiagnosticCategory::ChargingStarting) match = true;

        if (match) {
            QVariantMap item;
            item["id"] = QString::fromStdString(p.id);
            item["name"] = QString::fromStdString(p.name);
            item["description"] = QString::fromStdString(p.description);
            item["help_procedure"] = QString::fromStdString(p.help_procedure);
            item["channel_count"] = static_cast<int>(p.recommended_channels);
            QStringList rec_meas;
            for (const auto& m : p.recommended_measurements) {
                rec_meas.append(QString::fromStdString(m));
            }
            item["recommended_measurements"] = rec_meas;
            list.append(item);
        }
    }
    return list;
}

std::pair<std::vector<float>, std::vector<double>> OscilloscopeController::get_channel_trace_copy(size_t ch) const {
    std::lock_guard lock(data_mutex_);
    if (ch >= 8) return {};
    if (mode_ == 2) return {service_display_[ch], service_display_positions_[ch]};
    return {latest_batch_.channels[ch], {}};
}

std::vector<float> OscilloscopeController::get_channel_data_copy(size_t ch) const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    if (ch < 8 && ch < latest_batch_.channels.size()) {
        return mode_ == 2 ? service_display_[ch] : latest_batch_.channels[ch];
    }
    return {};
}

std::vector<float> OscilloscopeController::get_ref_data_copy() const {
    return reference_.read([](const auto& r) { return r.samples; });
}

std::vector<float> OscilloscopeController::get_math_data_copy() const {
    return math_.read([](const auto& r) { return r.samples; });
}

std::vector<dsp::XyPoint> OscilloscopeController::get_xy_data_copy() const {
    return xy_.read([](const auto& r) { return r.points; });
}

double OscilloscopeController::get_sample_rate() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return latest_batch_.sample_rate_hz;
}

bool OscilloscopeController::sample_timing_available() const {
    std::lock_guard lock(data_mutex_);
    return latest_batch_.is_sample_rate_valid();
}

bool OscilloscopeController::sample_timing_inferred() const {
    std::lock_guard lock(data_mutex_);
    return latest_batch_.time_quality == core::TimeQuality::InterpolatedOrInferred ||
           latest_batch_.time_quality == core::TimeQuality::HostMonotonic;
}

int OscilloscopeController::sample_count() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    for (size_t ch = 0; ch < 8; ++ch) {
        if ((mode_ == 2 ? !service_display_[ch].empty() : latest_batch_.is_channel_active(ch))) {
            return static_cast<int>((mode_ == 2 ? service_display_[ch].size() : latest_batch_.sample_count(ch)));
        }
    }
    return 0;
}

double OscilloscopeController::time_span_seconds() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    for (size_t ch = 0; ch < 8; ++ch) {
        if ((mode_ == 2 ? !service_display_[ch].empty() : latest_batch_.is_channel_active(ch))) {
            return channel_time_span_locked(ch);
        }
    }
    return 0.0;
}

int OscilloscopeController::getChannelSampleCount(int ch) const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    if (ch >= 0 && ch < 8) {
        return static_cast<int>((mode_ == 2 ? service_display_[ch].size() : latest_batch_.sample_count(static_cast<size_t>(ch))));
    }
    return 0;
}

double OscilloscopeController::getChannelTimeSpan(int ch) const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return ch >= 0 && ch < 8 ? channel_time_span_locked(static_cast<size_t>(ch)) : 0.0;
}

double OscilloscopeController::channel_time_span_locked(size_t ch) const {
    if (mode_ == 2 && service_source_span_[ch] > 0.0) return service_source_span_[ch];
    const double rate = display_sample_rate_hz_ > 0.0 ? display_sample_rate_hz_ : latest_batch_.sample_rate_hz;
    if (rate <= 0.0) return 0.0;
    const size_t count = mode_ == 2 ? service_display_[ch].size() : latest_batch_.sample_count(ch);
    if (count > 1) {
        return static_cast<double>(count - 1) / rate;
    } else if (count == 1) {
        return 1.0 / rate;
    }
    return 0.0;
}

void OscilloscopeController::on_timer_tick() {
    if (can_export_replay()) { advance_replay(); return; }
    if (mode_ == 2) return;
    core::SampleBatch batch;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        batch = latest_batch_;
    }

    if (batch.empty()) return;

    update_channel_measurements(batch);

    refresh_automotive_analysis(batch);

    emit dataUpdated();
    emit measurementsUpdated();
}

void OscilloscopeController::set_history_budget_bytes(qint64 bytes) {
    if (bytes < 0 || bytes > 512LL * 1024 * 1024) return;
    if (mode_ == 2) {
        request_service_history(static_cast<std::uint64_t>(bytes));
        return;
    }
    if (history_budget_bytes_ == bytes) return;
    history_budget_bytes_ = bytes;
    local_history_.reset(static_cast<size_t>(bytes));
    emit historyTelemetryChanged();
}

void OscilloscopeController::sync_local_history_telemetry() {
    const auto h = local_history_.status();
    history_budget_bytes_ = h.budget;
    history_used_bytes_ = h.retained_bytes;
    history_blocks_count_ = static_cast<int>(h.blocks);
    history_duration_sec_ = h.retained_duration_sec;
}

void OscilloscopeController::show_replay_frame_in_history(const core::SampleBatch& batch) {
    // A replay keeps its history in the capture file; the local history holds only the
    // displayed frame, and the next live batch starts a new history.
    const auto previous = std::tuple{history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                                     history_duration_sec_};
    local_history_.reset(local_history_.status().budget);
    local_history_.publish(batch);
    local_history_last_.reset();
    sync_local_history_telemetry();
    if (previous != std::tie(history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                             history_duration_sec_))
        emit historyTelemetryChanged();
}

void OscilloscopeController::update_channel_measurements(const core::SampleBatch& batch) {
    {
        std::lock_guard lock(data_mutex_);
        latest_batch_ = batch;
    }
    const auto previous = std::tuple{history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                                     history_duration_sec_, analysis_window_points_};
    if (mode_ != 2) {
        // Compare with the last batch published to history, never with latest_batch_:
        // the timer copies latest_batch_, so that comparison always restarted.
        const auto step = classify_local_history_step(local_history_last_, batch);
        if (step == LocalHistoryStep::Restart) local_history_.reset(local_history_.status().budget);
        if (step != LocalHistoryStep::Repeat) {
            local_history_.publish(batch);
            local_history_last_ = LocalHistoryOrigin{batch.source, batch.session_id, batch.sequence_id};
        }
        sync_local_history_telemetry();
    }
    analysis_window_points_ = static_cast<int>(batch.max_voltage_sample_count());
    if (previous != std::tie(history_budget_bytes_, history_used_bytes_, history_blocks_count_,
                             history_duration_sec_, analysis_window_points_))
        emit historyTelemetryChanged();

    for (size_t ch = 0; ch < 8; ++ch) {
        stats_[ch] = batch.calculate_statistics(ch);
    }
    trigger_fft_calculation(true);
    trigger_math_calculation();
    trigger_xy_calculation();
    trigger_cursor_calculation();
}

void OscilloscopeController::refresh_automotive_analysis(const core::SampleBatch& batch) {
    const auto& id = active_procedure_id_;
    if (id.isEmpty()) {
        analyze_ignition(batch.channels[0], batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0);
        return;
    }

    QVariantMap result;
    if (id.startsWith("PROC_IGN_SEC_") || id == "PROC_IGN_PRI_SEC") {
        auto polarity = automotive::IgnitionPolarity::Auto;
        if (id.endsWith("_DIS_POS")) polarity = automotive::IgnitionPolarity::Positive;
        if (id.endsWith("_DIS_NEG")) polarity = automotive::IgnitionPolarity::Negative;
        const int channel = id == "PROC_IGN_PRI_SEC" ? 1 : 0;
        result = runIgnitionAnalysis(channel, static_cast<int>(polarity));
    } else if (id == "PROC_SEN_CKP_IND" || id == "PROC_SEN_CKP_HALL") {
        result = runCrankshaftAnalysis(0);
    } else if (id == "PROC_ACT_INJ_VI" || id == "PROC_ACT_INJ_SP_V") {
        result = runInjectorAnalysis(0, id == "PROC_ACT_INJ_VI" ? 1 : -1);
    } else {
        return;
    }

    if (!result.contains("report")) {
        const auto status = result.value("quality_assessment").toString();
        if (status != diagnostic_text_) {
            diagnostic_text_ = status;
            emit diagnosticTextChanged(diagnostic_text_);
        }
    }
}

void OscilloscopeController::analyze_ignition(const std::vector<float>& ch1_samples, double sample_rate) {
    if (ch1_samples.empty() || !std::isfinite(sample_rate) || sample_rate <= 0.0) {
        if (!diagnostic_text_.isEmpty()) {
            diagnostic_text_.clear();
            emit diagnosticTextChanged(diagnostic_text_);
        }
        return;
    }

    const double dt = 1.0 / sample_rate;
    // G10: A análise de ignição consome grandezas físicas e tempo conhecido,
    // completamente desacoplada do V/div da apresentação visual.
    auto ign_res = automotive::IgnitionAnalyzer::analyze_secondary(ch1_samples, dt);
    QString new_text;
    if (ign_res.valid) {
        new_text = QString::fromStdString(ign_res.format_diagnosis(1));
    }
    // G10: Atualiza e invalida se o sinal deixar de permitir análise (não retém diagnóstico antigo obsoleto)
    if (new_text != diagnostic_text_) {
        diagnostic_text_ = new_text;
        emit diagnosticTextChanged(diagnostic_text_);
    }
}

// Implementações do Catálogo e Guia Automotivo (G27)
QVariantList OscilloscopeController::getDiagnosticCatalog(const QString& categoryFilter, const QString& searchQuery) const {
    std::vector<automotive::DiagnosticProcedure> list;

    if (!searchQuery.trimmed().isEmpty()) {
        list = automotive::AutomotiveCatalog::search(searchQuery.toStdString());
    } else {
        list = automotive::AutomotiveCatalog::get_all_procedures();
    }

    const QString cat_filter = categoryFilter.trimmed();
    QVariantList result;
    for (const auto& proc : list) {
        if (!cat_filter.isEmpty() && cat_filter != "Todas as Categorias" && cat_filter != "All") {
            const QString cat_name = QString::fromStdString(std::string(automotive::to_string(proc.category)));
            if (!cat_name.contains(cat_filter, Qt::CaseInsensitive)) {
                continue;
            }
        }

        QVariantMap item;
        item["id"] = QString::fromStdString(proc.id);
        item["category"] = QString::fromStdString(std::string(automotive::to_string(proc.category)));
        item["subcategory"] = QString::fromStdString(proc.subcategory);
        item["name_pt"] = QString::fromStdString(proc.name_pt);
        item["name_en"] = QString::fromStdString(proc.name_en);
        item["objective"] = QString::fromStdString(proc.objective);
        item["channels_required"] = proc.channels_required;
        item["recommended_probe"] = QString::fromStdString(proc.recommended_probe);
        item["has_automated_analysis"] = proc.has_automated_analysis;
        item["has_preset"] = !proc.associated_preset_id.empty();
        item["has_reference"] = proc.has_reference();
        result.append(item);
    }
    return result;
}

QVariantMap OscilloscopeController::getProcedureDetails(const QString& procedureId) const {
    auto proc = automotive::AutomotiveCatalog::find_by_id(procedureId.toStdString());
    if (!proc.has_value()) {
        return {};
    }

    const auto& p = *proc;
    QVariantMap details;
    details["id"] = QString::fromStdString(p.id);
    details["category"] = QString::fromStdString(std::string(automotive::to_string(p.category)));
    details["subcategory"] = QString::fromStdString(p.subcategory);
    details["name_pt"] = QString::fromStdString(p.name_pt);
    details["name_en"] = QString::fromStdString(p.name_en);
    details["objective"] = QString::fromStdString(p.objective);
    details["channels_required"] = p.channels_required;
    details["recommended_probe"] = QString::fromStdString(p.recommended_probe);
    details["test_conditions"] = QString::fromStdString(p.test_conditions);
    details["physical_quantities"] = QString::fromStdString(p.physical_quantities);
    details["reference_amr_file"] = QString::fromStdString(p.reference_amr_file);
    details["help_guide_text"] = QString::fromStdString(p.help_guide_text);
    details["has_automated_analysis"] = p.has_automated_analysis;
    details["associated_preset_id"] = QString::fromStdString(p.associated_preset_id);

    // Verificar se o arquivo de referência está presente no disco
    bool ref_found = false;
    if (!p.reference_amr_file.empty()) {
        auto resolved = automotive::PresetDatabase::resolve_reference_path(p.reference_amr_file);
        ref_found = resolved.has_value();
        if (resolved.has_value()) {
            details["resolved_reference_path"] = QString::fromStdString(*resolved);
        }
    }
    details["reference_available"] = ref_found;

    return details;
}

bool OscilloscopeController::applyProcedure(const QString& procedureId) {
    auto proc = automotive::AutomotiveCatalog::find_by_id(procedureId.toStdString());
    if (!proc.has_value()) {
        return false;
    }

    // A failed preset must not activate analysis for the new procedure.
    if (!proc->associated_preset_id.empty()) {
        const auto presetId = QString::fromStdString(proc->associated_preset_id);
        if (mode_ == 2) return request_service_preset(presetId, procedureId);
        if (!apply_confirmed_preset(presetId)) return false;
        active_procedure_id_ = procedureId;
        return true;
    }
    active_procedure_id_ = procedureId;

    // Caso contrário, carrega a referência sobreposta se disponível e exibe o guia
    if (!proc->reference_amr_file.empty()) {
        auto resolved = automotive::PresetDatabase::resolve_reference_path(proc->reference_amr_file);
        if (resolved.has_value()) {
            loadReferenceAmr(QString::fromStdString(*resolved), 0);
        } else {
            clearReference();
        }
    }

    current_preset_name_ = QString::fromStdString(proc->name_pt);
    diagnostic_text_ = QString::fromStdString(proc->objective + "\n\nGuia de Ensaio: " + proc->help_guide_text);
    emit currentPresetNameChanged(current_preset_name_);
    emit diagnosticTextChanged(diagnostic_text_);
    return true;
}

QVariantMap OscilloscopeController::getCatalogSummary() const {
    auto s = automotive::AutomotiveCatalog::get_summary();
    QVariantMap map;
    map["total_procedures"] = static_cast<qulonglong>(s.total_procedures);
    map["ignition_count"] = static_cast<qulonglong>(s.ignition_count);
    map["actuators_count"] = static_cast<qulonglong>(s.actuators_count);
    map["sensors_count"] = static_cast<qulonglong>(s.sensors_count);
    map["bus_count"] = static_cast<qulonglong>(s.bus_count);
    map["charging_starting_count"] = static_cast<qulonglong>(s.charging_starting_count);
    map["with_preset_count"] = static_cast<qulonglong>(s.with_preset_count);
    map["with_automated_analysis_count"] = static_cast<qulonglong>(s.with_automated_analysis_count);
    map["with_reference_count"] = static_cast<qulonglong>(s.with_reference_count);
    return map;
}

QVariantMap OscilloscopeController::runIgnitionAnalysis(int channel, int polarity) {
    QVariantMap res;
    if (channel < 0 || channel >= 8) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    std::vector<float> samples;
    double sample_rate = 0.0;
    core::PhysicalUnit unit = core::PhysicalUnit::Kilovolts;
    {
        std::lock_guard lock(data_mutex_);
        if (channel < static_cast<int>(latest_batch_.channels.size())) {
            samples = latest_batch_.channels[channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
        if (channel < static_cast<int>(latest_batch_.transforms.size())) {
            unit = latest_batch_.transforms[channel].unit;
        } else {
            unit = channels_[channel].profile.probe.unit;
        }
    }

    if (samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = samples.empty() ? "Sem dados no canal selecionado" : "Taxa de amostragem indisponível";
        return res;
    }

    auto pol = static_cast<automotive::IgnitionPolarity>(polarity);
    auto diag = automotive::AutomotiveAnalyzer::analyze_ignition(samples, sample_rate, unit, pol);

    res["valid"] = diag.valid;
    res["polarity"] = static_cast<int>(diag.polarity);
    res["polarity_string"] = (diag.polarity == automotive::IgnitionPolarity::Negative) ? "Negativa" : "Positiva";
    res["fire_peak_voltage"] = diag.fire_peak_voltage;
    res["burn_voltage"] = diag.burn_voltage;
    res["burn_time_ms"] = diag.burn_time_ms;
    res["dwell_time_ms"] = diag.dwell_time_ms;
    res["coil_oscillations"] = diag.coil_oscillations;
    res["estimated_rpm"] = diag.estimated_rpm;
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["unit"] = QString::fromStdString(diag.unit);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

QVariantMap OscilloscopeController::runCrankshaftAnalysis(int channel) {
    QVariantMap res;
    if (channel < 0 || channel >= 8) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    std::vector<float> samples;
    double sample_rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (channel < static_cast<int>(latest_batch_.channels.size())) {
            samples = latest_batch_.channels[channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
    }

    if (samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = samples.empty() ? "Sem dados no canal selecionado" : "Taxa de amostragem indisponível";
        return res;
    }

    auto diag = automotive::AutomotiveAnalyzer::analyze_crankshaft(samples, sample_rate);

    res["valid"] = diag.valid;
    res["detected_pattern"] = QString::fromStdString(diag.detected_pattern);
    res["missing_tooth_detected"] = diag.missing_tooth_detected;
    res["missing_tooth_index"] = static_cast<qulonglong>(diag.missing_tooth_index);
    res["engine_rpm"] = diag.engine_rpm;
    res["vpp_volts"] = diag.vpp_volts;
    res["sensor_type"] = QString::fromStdString(diag.sensor_type);
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

QVariantMap OscilloscopeController::runCkpCmpCorrelation(int ckp_channel, int cmp_channel) {
    QVariantMap res;
    if (ckp_channel < 0 || ckp_channel >= 8 || cmp_channel < 0 || cmp_channel >= 8) {
        res["valid"] = false;
        res["diagnostic_summary"] = "Canais inválidos";
        return res;
    }

    std::vector<float> ckp_samples, cmp_samples;
    double sample_rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (ckp_channel < static_cast<int>(latest_batch_.channels.size())) {
            ckp_samples = latest_batch_.channels[ckp_channel];
        }
        if (cmp_channel < static_cast<int>(latest_batch_.channels.size())) {
            cmp_samples = latest_batch_.channels[cmp_channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
    }

    if (ckp_samples.empty() || cmp_samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["diagnostic_summary"] = ckp_samples.empty() || cmp_samples.empty()
            ? "Amostras insuficientes nos canais de correlação" : "Taxa de amostragem indisponível";
        return res;
    }

    auto corr = automotive::AutomotiveAnalyzer::correlate_ckp_cmp(ckp_samples, cmp_samples, sample_rate, ckp_channel, cmp_channel);

    res["valid"] = corr.valid;
    res["ckp_channel"] = corr.ckp_channel;
    res["cmp_channel"] = corr.cmp_channel;
    res["phase_offset_deg"] = corr.phase_offset_deg;
    res["tooth_offset"] = corr.tooth_offset;
    res["engine_rpm"] = corr.engine_rpm;
    res["in_tolerance"] = corr.in_tolerance;
    res["diagnostic_summary"] = QString::fromStdString(corr.diagnostic_summary);
    res["report"] = QString::fromStdString(corr.format_report());

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

QVariantMap OscilloscopeController::runInjectorAnalysis(int channel, int current_channel) {
    QVariantMap res;
    if (channel < 0 || channel >= 8) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    std::vector<float> v_samples, i_samples;
    double sample_rate = 0.0;
    {
        std::lock_guard lock(data_mutex_);
        if (channel < static_cast<int>(latest_batch_.channels.size())) {
            v_samples = latest_batch_.channels[channel];
        }
        if (current_channel >= 0 && current_channel < 8 && current_channel < static_cast<int>(latest_batch_.channels.size())) {
            i_samples = latest_batch_.channels[current_channel];
        }
        sample_rate = latest_batch_.is_sample_rate_valid() ? latest_batch_.sample_rate_hz : 0.0;
    }

    if (v_samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = v_samples.empty() ? "Sem dados no canal de injeção" : "Taxa de amostragem indisponível";
        return res;
    }

    auto diag = automotive::AutomotiveAnalyzer::analyze_injector(v_samples, sample_rate, i_samples);

    res["valid"] = diag.valid;
    res["injection_time_ms"] = diag.injection_time_ms;
    res["flyback_voltage_v"] = diag.flyback_voltage_v;
    res["supply_voltage_v"] = diag.supply_voltage_v;
    res["peak_current_a"] = diag.peak_current_a;
    res["duty_cycle_percent"] = diag.duty_cycle_percent;
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    const auto report = res["report"].toString();
    if (report != diagnostic_text_) {
        diagnostic_text_ = report;
        emit diagnosticTextChanged(diagnostic_text_);
    }
    return res;
}

} // namespace hantek::presentation
