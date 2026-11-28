// OscilloscopeController: Session documents, defaults and report/image/data exports.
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

bool OscilloscopeController::saveSession(const QString& filePath) {
    if (filePath.trimmed().isEmpty()) return false;

    storage::SessionDocument doc = storage::SessionDocument::create_default();
    doc.session_name = "Sessão LibreScope";

    // 1. Aquisição
    doc.acquisition.device = service_device_.isEmpty() ? (mode_ == 2 ? "usb" : "sim") : service_device_.toStdString();
    doc.acquisition.mode = service_mode().toStdString();
    doc.acquisition.sample_rate_code = service_rate();
    doc.acquisition.timebase_index = timebase_index_;
    int active_mask = 0;
    for (int ch = 0; ch < 8; ++ch) {
        if (isChannelActive(ch)) active_mask |= (1 << ch);
    }
    doc.acquisition.channel_mask = (active_mask > 0) ? active_mask : 0x0F;

    // 2. Trigger
    doc.trigger.channel = trigger_channel_;
    doc.trigger.slope = trigger_slope_;
    doc.trigger.level_volts = trigger_level_;
    doc.trigger.pre_trigger_percent = service_config_.value("pre_trigger_percent").toInt(50);
    doc.trigger.auto_trigger = (service_config_.value("trigger").toString() != "normal");

    // 3. Canais
    for (size_t ch = 0; ch < 8; ++ch) {
        doc.channels[ch].active = isChannelActive(static_cast<int>(ch));
        doc.channels[ch].range = channels_[ch].profile.range;
        doc.channels[ch].volt_div = channels_[ch].volt_div;
        doc.channels[ch].offset_volts = channels_[ch].offset_volts;
        doc.channels[ch].inverted = channels_[ch].inverted;
        doc.channels[ch].color = channels_[ch].color.name().toStdString();
        doc.channels[ch].probe_type = channels_[ch].probe_type;
        doc.channels[ch].probe = channels_[ch].profile.probe;
        doc.channels[ch].profile = channels_[ch].profile;
        doc.channel_measurements[ch] = {"vpp", "vrms", "freq", "vmax", "vmin"};
    }

    // 4. FFT
    doc.fft.enabled = fft_enabled_;
    doc.fft.channel = fft_channel_;
    doc.fft.window = fft_window_;
    doc.fft.scale = fft_scale_;
    doc.fft.size = fft_size_;

    // 5. Math
    doc.math.enabled = math_enabled_;
    doc.math.op = math_operator_;
    doc.math.channel_a = math_channel_a_;
    doc.math.channel_b = math_channel_b_;
    doc.math.scalar_b = math_scalar_b_;
    doc.math.use_scalar_b = math_use_scalar_b_;

    // 6. X-Y
    doc.xy.enabled = xy_mode_enabled_;
    doc.xy.channel_x = xy_channel_x_;
    doc.xy.channel_y = xy_channel_y_;
    doc.xy.deskew_seconds = xy_deskew_seconds_;

    // 7. Cursors
    doc.cursors.mode = cursor_mode_;
    doc.cursors.source = cursor_source_;
    doc.cursors.cursor1_time = cursor1_time_;
    doc.cursors.cursor2_time = cursor2_time_;
    doc.cursors.cursor1_voltage = cursor1_voltage_;
    doc.cursors.cursor2_voltage = cursor2_voltage_;

    // 8. REF
    {
        std::lock_guard lock(ref_mutex_);
        doc.reference.enabled = ref_enabled_;
        doc.reference.name = latest_ref_.name;
        doc.reference.source_description = latest_ref_.source_description;
        doc.reference.volt_div = latest_ref_.display_volt_div;
        doc.reference.offset_volts = latest_ref_.display_offset_volts;
        doc.reference.unit = core::to_string(latest_ref_.unit);
        doc.reference.nominal_range = static_cast<int>(latest_ref_.nominal_range);
        doc.reference.probe_attenuation = latest_ref_.probe_attenuation;
        doc.reference.acquisition = latest_ref_.acquisition;
        doc.reference.timing = latest_ref_.timing;
        doc.reference.samples = latest_ref_.samples;
        doc.reference.sample_rate_hz = latest_ref_.sample_rate_hz;
    }

    // 9. Generator
    {
        std::lock_guard lock(generator_mutex_);
        doc.generator.configured = generator_configured_;
        // REGRA DE SEGURANÇA G32: Salva sempre como running = false
        doc.generator.running = false;
        doc.generator.preset_name = generator_pattern_.name();
        doc.generator.step_us = generator_pattern_.step_us();
        doc.generator.point_count = static_cast<int>(generator_pattern_.point_count());
        doc.generator.track_count = static_cast<int>(generator_pattern_.track_count());
        doc.generator.pattern_bytes = generator_pattern_.to_byte_positions();
        doc.generator.initial_levels = generator_pattern_.initial_levels();
    }

    // 10. Preferences
    doc.preferences.theme = theme_.toStdString();
    doc.preferences.grid_style = grid_style_.toStdString();
    doc.preferences.grid_intensity = grid_intensity_;
    doc.preferences.show_grid = show_grid_;
    doc.preferences.show_sidebar = show_sidebar_;
    doc.preferences.show_measurements = show_measurements_;
    doc.preferences.language = language_.toStdString();

    const QUrl url(filePath);
    const auto local = url.isLocalFile() ? url.toLocalFile() : filePath;
    auto save_res = doc.save_to_file(QFileInfo(local).filesystemFilePath());
    if (!save_res.has_value()) {
        return false;
    }

    current_session_file_ = local;
    emit sessionFileChanged(current_session_file_);
    return true;
}

QVariantMap OscilloscopeController::restoreSession(const QString& filePath) {
    QVariantMap result;
    if (filePath.trimmed().isEmpty()) {
        result["success"] = false;
        result["error"] = "Caminho de arquivo inválido ou vazio.";
        return result;
    }

    const QUrl url(filePath);
    const auto local = url.isLocalFile() ? url.toLocalFile() : filePath;
    if (QFileInfo(local).suffix().compare(QStringLiteral("set"), Qt::CaseInsensitive) == 0) {
        if (mode_ != 0) {
            return {{"success", false}, {"error", tr("Selecione o modo Sintético para importar ajustes verticais SET.")}};
        }
        std::ifstream input(QFileInfo(local).filesystemFilePath(), std::ios::binary);
        if (!input) return {{"success", false}, {"error", tr("Não foi possível abrir o arquivo SET.")}};
        const auto settings = storage::read_scope_set_channels(input);
        if (!settings) {
            return {{"success", false}, {"error", settings.error() == storage::ScopeSetError::InvalidHeader
                ? tr("Cabeçalho SET inválido.") : tr("Tabela de canais SET truncada.")}};
        }
        auto doc = storage::SessionDocument::create_default();
        doc.trigger.channel = trigger_channel_;
        doc.trigger.level_volts = trigger_level_;
        for (size_t ch = 0; ch < channels_.size(); ++ch) {
            doc.channels[ch].profile = channels_[ch].profile;
            doc.channels[ch].offset_volts = channels_[ch].offset_volts;
        }
        const auto applied = storage::apply_scope_set_vertical(*settings, doc);
        if (!applied) return {{"success", false}, {"error", QString::fromStdString(applied.error())}};

        std::array<bool, 8> activation_changed{};
        {
            std::lock_guard lock(data_mutex_);
            for (size_t ch = 0; ch < channels_.size(); ++ch) {
                activation_changed[ch] = channels_[ch].active != doc.channels[ch].active;
                channels_[ch].active = doc.channels[ch].active;
                if (!settings->channels[ch]) continue;
                channels_[ch].volt_div = doc.channels[ch].volt_div;
                channels_[ch].offset_volts = doc.channels[ch].offset_volts;
                channels_[ch].inverted = doc.channels[ch].inverted;
                channels_[ch].profile = doc.channels[ch].profile;
                channels_[ch].probe_type = doc.channels[ch].probe_type;
                if (latest_batch_.source != core::SignalSource::RecordingReplay) {
                    latest_batch_.transforms[ch] = channels_[ch].profile.to_transform();
                }
            }
        }
        trigger_level_ = doc.trigger.level_volts;
        if (std::ranges::any_of(activation_changed, [](bool changed) { return changed; }))
            sync_synthetic_channels();
        for (size_t ch = 0; ch < channels_.size(); ++ch) {
            if (settings->channels[ch] || activation_changed[ch]) emit channelConfigChanged(static_cast<int>(ch));
        }
        emit triggerConfigChanged();
        const bool coupling_pending = applied->coupling_omitted;
        const bool bandwidth_pending = applied->bandwidth_limit_omitted;
        QString notice;
        if (coupling_pending && bandwidth_pending)
            notice = tr("O acoplamento e o limite de banda do arquivo SET não foram aplicados.");
        else if (coupling_pending)
            notice = tr("O acoplamento do arquivo SET não foi aplicado.");
        else if (bandwidth_pending)
            notice = tr("O limite de banda do arquivo SET não foi aplicado.");
        return {{"success", true}, {"imported_set", true}, {"import_notice", notice}};
    }
    auto [opt_doc, res] = storage::SessionDocument::load_from_file(QFileInfo(local).filesystemFilePath());
    if (!opt_doc.has_value()) {
        result["success"] = false;
        result["error"] = QString::fromStdString(res.error);
        return result;
    }

    const auto& doc = *opt_doc;

    if (generator_request_pending_) {
        result["success"] = false;
        result["error"] = tr("Aguarde a resposta do gerador antes de restaurar a sessão.");
        return result;
    }

    if (generator_running_ && (mode_ == 2 || !stopGenerator())) {
        result["success"] = false;
        result["error"] = tr("Pare o gerador antes de restaurar a sessão.");
        return result;
    }

    // 1. Canais
    for (size_t ch = 0; ch < 8; ++ch) {
        channels_[ch].active = doc.channels[ch].active;
        channels_[ch].volt_div = doc.channels[ch].volt_div;
        channels_[ch].offset_volts = doc.channels[ch].offset_volts;
        channels_[ch].inverted = doc.channels[ch].inverted;
        channels_[ch].color = QColor(QString::fromStdString(doc.channels[ch].color));
        channels_[ch].probe_type = doc.channels[ch].probe_type;
        channels_[ch].profile = doc.channels[ch].profile;
        emit channelConfigChanged(static_cast<int>(ch));
    }

    sync_synthetic_channels();

    // 2. Base de tempo e Trigger
    set_timebase_index(doc.acquisition.timebase_index);
    set_trigger_channel(doc.trigger.channel);
    set_trigger_slope(doc.trigger.slope);
    set_trigger_level(doc.trigger.level_volts);

    // 3. Ferramentas Analíticas
    set_fft_enabled(doc.fft.enabled);
    set_fft_channel(doc.fft.channel);
    set_fft_window(doc.fft.window);
    set_fft_scale(doc.fft.scale);
    set_fft_size(doc.fft.size);

    set_math_enabled(doc.math.enabled);
    set_math_operator(doc.math.op);
    set_math_channel_a(doc.math.channel_a);
    set_math_channel_b(doc.math.channel_b);
    set_math_scalar_b(doc.math.scalar_b);
    set_math_use_scalar_b(doc.math.use_scalar_b);

    set_xy_mode_enabled(doc.xy.enabled);
    set_xy_channel_x(doc.xy.channel_x);
    set_xy_channel_y(doc.xy.channel_y);
    set_xy_deskew_seconds(doc.xy.deskew_seconds);

    set_cursor_mode(doc.cursors.mode);
    set_cursor_source(doc.cursors.source);
    set_cursor1_time(doc.cursors.cursor1_time);
    set_cursor2_time(doc.cursors.cursor2_time);
    set_cursor1_voltage(doc.cursors.cursor1_voltage);
    set_cursor2_voltage(doc.cursors.cursor2_voltage);

    // 4. Curva de Referência (REF)
    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = {};
        if (!doc.reference.samples.empty()) {
            latest_ref_.name = doc.reference.name;
            latest_ref_.source_description = doc.reference.source_description;
            latest_ref_.display_volt_div = doc.reference.volt_div;
            latest_ref_.display_offset_volts = doc.reference.offset_volts;
            for (int i = 0; i <= static_cast<int>(core::PhysicalUnit::VoltsSquared); ++i) {
                const auto unit = static_cast<core::PhysicalUnit>(i);
                if (core::to_string(unit) == doc.reference.unit) {
                    latest_ref_.unit = unit;
                    break;
                }
            }
            latest_ref_.nominal_range = static_cast<core::VoltageRange>(doc.reference.nominal_range);
            latest_ref_.probe_attenuation = static_cast<float>(doc.reference.probe_attenuation);
            latest_ref_.acquisition = doc.reference.acquisition;
            latest_ref_.timing = doc.reference.timing;
            latest_ref_.samples = doc.reference.samples;
            latest_ref_.sample_rate_hz = doc.reference.sample_rate_hz;
            latest_ref_.statistics = dsp::SignalProcessor::calculate_all_measurements(
                latest_ref_.samples, latest_ref_.sample_rate_hz);
            latest_ref_.visible = true;
            ref_enabled_ = doc.reference.enabled;
        } else {
            ref_enabled_ = false;
        }
    }
    emit referenceChanged();

    if (cursor_mode_ > 0 && cursor_source_ == 9) trigger_cursor_calculation();

    // 5. Gerador Digital D0..D7
    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_.set_point_count(static_cast<size_t>(doc.generator.point_count));
        generator_pattern_.set_step_us(doc.generator.step_us);
        generator_pattern_.set_track_count(static_cast<uint16_t>(doc.generator.track_count));
        generator_pattern_.set_name(doc.generator.preset_name);
        generator_pattern_.set_initial_levels(doc.generator.initial_levels);
        if (!doc.generator.pattern_bytes.empty()) {
            for (size_t p = 0; p < doc.generator.pattern_bytes.size() && p < generator_pattern_.point_count(); ++p) {
                generator_pattern_.set_point_mask(p, doc.generator.pattern_bytes[p]);
            }
        }
        if (mode_ != 2) {
            generator_configured_ = doc.generator.configured;
            generator_running_ = false;
        }
    }
    emit generatorPatternChanged();
    emit generatorStateChanged();

    // 6. Preferências e Layout
    theme_ = QString::fromStdString(doc.preferences.theme);
    grid_style_ = QString::fromStdString(doc.preferences.grid_style);
    grid_intensity_ = doc.preferences.grid_intensity;
    show_grid_ = doc.preferences.show_grid;
    show_sidebar_ = doc.preferences.show_sidebar;
    show_measurements_ = doc.preferences.show_measurements;
    language_ = QString::fromStdString(doc.preferences.language);
    emit preferencesChanged();

    // 7. Sincronização com o Serviço e Hardware
    if (service_ready()) {
        int mask = doc.acquisition.channel_mask;
        if (mask < 1 || mask > 255) {
            mask = 0;
            for (int ch = 0; ch < 8; ++ch) if (channels_[ch].active) mask |= (1 << ch);
            if (mask == 0) mask = 0x0F;
        }
        configureServiceMask(service_device_.isEmpty() ? "sim" : service_device_,
                             mask, doc.acquisition.sample_rate_code,
                             QString::fromStdString(doc.acquisition.mode));
    }

    current_session_file_ = local;
    emit sessionFileChanged(current_session_file_);

    session_warnings_.clear();
    for (const auto& w : res.warnings) {
        session_warnings_.append(QString::fromStdString(w));
    }
    emit sessionWarningsChanged();

    QStringList sections;
    for (const auto& s : res.sections_restored) {
        sections.append(QString::fromStdString(s));
    }

    result["success"] = true;
    result["warnings"] = session_warnings_;
    result["sections_restored"] = sections;
    return result;
}

void OscilloscopeController::resetToDefaults() {
    if (generator_request_pending_) {
        session_warnings_ = {tr("Aguarde a resposta do gerador antes de restaurar os padrões.")};
        emit sessionWarningsChanged();
        return;
    }
    if (generator_running_ && (mode_ == 2 || !stopGenerator())) {
        session_warnings_ = {tr("Pare o gerador antes de restaurar os padrões.")};
        emit sessionWarningsChanged();
        return;
    }
    auto default_doc = storage::SessionDocument::create_default();

    for (size_t ch = 0; ch < 8; ++ch) {
        channels_[ch].active = default_doc.channels[ch].active;
        channels_[ch].volt_div = default_doc.channels[ch].volt_div;
        channels_[ch].offset_volts = default_doc.channels[ch].offset_volts;
        channels_[ch].inverted = default_doc.channels[ch].inverted;
        channels_[ch].color = OFFICIAL_CHANNEL_COLORS[ch];
        channels_[ch].probe_type = calibration::ProbeType::Voltage1X;
        channels_[ch].profile = calibration::CalibrationProfile::make_nominal(
            static_cast<uint8_t>(ch), core::VoltageRange::Range_20V);
        emit channelConfigChanged(static_cast<int>(ch));
    }

    sync_synthetic_channels();
    set_timebase_index(default_doc.acquisition.timebase_index);
    set_trigger_channel(default_doc.trigger.channel);
    set_trigger_slope(default_doc.trigger.slope);
    set_trigger_level(default_doc.trigger.level_volts);

    set_fft_enabled(false);
    set_math_enabled(false);
    set_xy_mode_enabled(false);
    set_cursor_mode(0);

    {
        std::lock_guard lock(ref_mutex_);
        latest_ref_ = {};
        ref_enabled_ = false;
    }
    emit referenceChanged();

    {
        std::lock_guard lock(generator_mutex_);
        generator_pattern_ = generator::DigitalPatternModel::make_square_wave(1000.0, 40);
        if (mode_ != 2) {
            generator_configured_ = false;
            generator_running_ = false;
        }
    }
    emit generatorPatternChanged();
    emit generatorStateChanged();

    theme_ = "dark";
    grid_style_ = "full";
    grid_intensity_ = 0.3;
    show_grid_ = true;
    show_sidebar_ = true;
    show_measurements_ = true;
    language_ = "pt-BR";
    emit preferencesChanged();

    if (service_ready()) {
        configureServiceMask(service_device_.isEmpty() ? "sim" : service_device_,
                             0x0F, default_doc.acquisition.sample_rate_code, "triggered");
    }

    current_session_file_.clear();
    emit sessionFileChanged(current_session_file_);
    session_warnings_.clear();
    emit sessionWarningsChanged();
}

QVariantMap OscilloscopeController::getSessionSummary() const {
    QVariantMap summary;
    summary["sessionFile"] = current_session_file_;
    summary["theme"] = theme_;
    summary["gridStyle"] = grid_style_;
    summary["gridIntensity"] = grid_intensity_;
    summary["language"] = language_;
    summary["timebase"] = timebase_string();
    summary["triggerChannel"] = trigger_channel_ + 1;
    summary["triggerLevel"] = trigger_level_;
    summary["fftEnabled"] = fft_enabled_;
    summary["mathEnabled"] = math_enabled_;
    summary["xyEnabled"] = xy_mode_enabled_;
    summary["cursorsEnabled"] = (cursor_mode_ != 0);
    summary["refEnabled"] = ref_enabled_;
    summary["generatorConfigured"] = generator_configured_;
    summary["generatorRunning"] = generator_running_;

    QVariantList ch_list;
    for (int i = 0; i < 8; ++i) {
        QVariantMap ch_info;
        ch_info["channel"] = i + 1;
        ch_info["active"] = isChannelActive(i);
        ch_info["voltDiv"] = getChannelVoltDiv(i);
        ch_info["offset"] = getChannelOffset(i);
        ch_info["probe"] = getChannelProbe(i);
        ch_info["inverted"] = isChannelInverted(i);
        ch_list.append(ch_info);
    }
    summary["channels"] = ch_list;
    return summary;
}

// ============================================================================
// Exportação de Imagens, Relatórios e Dados Técnicos (G33)
// ============================================================================

namespace {

std::filesystem::path report_output_path(const QString& path) {
    const QUrl url(path);
    return QFileInfo(url.isLocalFile() ? url.toLocalFile() : path).filesystemFilePath();
}

storage::WaveformExportData prepare_export_data(
    double sample_rate_hz,
    int timebase_index,
    int trigger_ch,
    int trigger_slope,
    double trigger_level,
    const std::array<ChannelPresentationConfig, 8>& channels,
    const std::array<core::ChannelStatistics, 8>& stats,
    const core::SampleBatch& batch,
    const dsp::ReferenceTrace& ref,
    bool ref_enabled,
    bool generator_configured,
    const generator::DigitalPatternModel& gen_pattern)
{
    storage::WaveformExportData d;
    if (batch.max_voltage_sample_count() > 0) {
        d.source = batch.source;
        d.time_quality = batch.time_quality;
        d.gap_before = batch.has_gap_before();
        d.gap_duration_ns = batch.gap_duration_ns;
    }
    d.sample_rate_hz = std::isfinite(sample_rate_hz) && sample_rate_hz > 0.0 ? sample_rate_hz : 0.0;
    d.timebase_index = timebase_index;

    static const double TIMEBASE_SECONDS[] = {
        1e-6, 2.5e-6, 5e-6, 10e-6, 25e-6, 50e-6, 100e-6, 250e-6, 500e-6, 1e-3, 2.5e-3
    };
    if (timebase_index >= 0 && timebase_index < 11) {
        d.timebase_s_per_div = TIMEBASE_SECONDS[timebase_index];
    } else {
        d.timebase_s_per_div = 1e-3;
    }

    d.trigger_description = "CH" + std::to_string(trigger_ch + 1) +
        (trigger_slope == 0 ? " Borda de Subida @ " : " Borda de Descida @ ") +
        std::to_string(trigger_level) + " V";

    for (size_t ch = 0; ch < 8; ++ch) {
        d.channels[ch].channel_id = static_cast<int>(ch + 1);
        d.channels[ch].active = channels[ch].active;
        d.channels[ch].name = "CH" + std::to_string(ch + 1);
        d.channels[ch].volt_div = channels[ch].volt_div;
        d.channels[ch].offset_volts = channels[ch].offset_volts;
        d.channels[ch].inverted = channels[ch].inverted;
        d.channels[ch].color = channels[ch].color.name().toStdString();
        d.channels[ch].probe_name = channels[ch].profile.probe.name;
        d.channels[ch].unit = core::to_string(batch.has_voltage_samples(ch)
            ? batch.transforms[ch].unit : channels[ch].profile.probe.unit);
        d.channels[ch].stats = stats[ch];

        if (batch.has_voltage_samples(ch)) {
            d.channels[ch].samples = batch.channels[ch];
        }
    }

    if (ref_enabled && !ref.empty()) {
        storage::WaveformExportData::ChannelData ref_d;
        ref_d.channel_id = 9;
        ref_d.active = true;
        ref_d.name = ref.name.empty() ? "REF" : ref.name;
        ref_d.volt_div = ref.display_volt_div;
        ref_d.offset_volts = ref.display_offset_volts;
        ref_d.unit = core::to_string(ref.unit);
        ref_d.color = "#7F56D9";
        ref_d.samples = ref.samples;
        ref_d.stats = ref.statistics;
        d.reference_trace = std::move(ref_d);
        d.reference_sample_rate_hz = ref.sample_rate_hz;
    }

    if (generator_configured) {
        d.generator_summary = gen_pattern.name() + " (" + std::to_string(gen_pattern.point_count()) +
            " pts @ " + std::to_string(gen_pattern.step_us()) + " us)";
    }

    return d;
}

} // namespace

bool OscilloscopeController::exportImage(const QString& filePath, int width, int height,
                                         bool printFriendly, double startTime, double endTime) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    storage::ReportOptions opt;
    opt.chart_width = width;
    opt.chart_height = height;
    opt.print_friendly = printFriendly;
    opt.start_time_s = startTime;
    opt.end_time_s = endTime;

    auto res = storage::ReportGenerator::export_waveform_image_file(report_output_path(filePath), data, opt);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

bool OscilloscopeController::exportPdfReport(const QString& filePath, const QVariantMap& reportOptions) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    storage::ReportOptions opt = storage::ReportOptions::from_variant_map(reportOptions);

    auto res = storage::ReportGenerator::generate_pdf_report(report_output_path(filePath), data, opt);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

bool OscilloscopeController::exportHtmlReport(const QString& filePath, const QVariantMap& reportOptions) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    storage::ReportOptions opt = storage::ReportOptions::from_variant_map(reportOptions);

    auto res = storage::ReportGenerator::generate_html_report(report_output_path(filePath), data, opt);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

bool OscilloscopeController::exportData(const QString& filePath, const QString& format, double startTime, double endTime) {
    if (filePath.trimmed().isEmpty()) {
        report_export_error_ = "Caminho de exportação vazio.";
        return false;
    }

    core::SampleBatch batch;
    double rate;
    {
        std::lock_guard lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, latest_ref_, ref_enabled_, generator_configured_, generator_pattern_);

    auto res = storage::ReportGenerator::export_data_table(
        report_output_path(filePath), data, format.toLower().toStdString(), startTime, endTime);
    report_export_error_ = res ? QString{} : QString::fromStdString(res.error());
    return res.has_value();
}

QVariantMap OscilloscopeController::getExportCapabilities() const {
    QVariantMap caps;
    caps["imageFormats"] = QStringList{"png", "jpg", "jpeg", "bmp"};
    caps["reportFormats"] = QStringList{"pdf", "html"};
    caps["tableFormats"] = QStringList{"csv", "txt", "tsv"};
    caps["supportsRegionSelection"] = true;
    caps["supportsPrintFriendly"] = true;
    caps["supports20Measurements"] = true;
    return caps;
}

} // namespace hantek::presentation
