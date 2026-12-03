// OscilloscopeController: Session documents, defaults and report/image/data exports.
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/session_sections.hpp"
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
    if (filePath.trimmed().isEmpty()) {
        return false;
    }

    storage::SessionDocument doc = storage::SessionDocument::create_default();
    doc.session_name = "Sessão LibreScope";

    // 1. Aquisição
    doc.acquisition.device = service_device_.isEmpty() ? (mode_ == 2 ? "usb" : "sim") : service_device_.toStdString();
    doc.acquisition.mode = service_mode().toStdString();
    doc.acquisition.sample_rate_code = service_rate();
    doc.acquisition.timebase_index = timebase_index_;
    int active_mask = 0;
    for (int ch = 0; ch < channel_count(); ++ch) {
        if (isChannelActive(ch)) {
            active_mask |= (1 << ch);
        }
    }
    doc.acquisition.channel_mask = (active_mask > 0) ? active_mask : storage::AcquisitionSessionConfig::DEFAULT_CHANNEL_MASK;

    // 2. Trigger
    doc.trigger.channel = trigger_channel_;
    doc.trigger.slope = trigger_slope_;
    doc.trigger.level_volts = trigger_level_;
        doc.trigger.pre_trigger_percent = service_config_.value("pre_trigger_percent")
            .toInt(core::TriggerConfig::DEFAULT_PRE_TRIGGER_PERCENT);
    doc.trigger.auto_trigger = (service_config_.value("trigger").toString() != "normal");

    // 3. Canais
    for (size_t ch = 0; ch < channels_.size(); ++ch) {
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

    save_analysis(spectrum_, math_, xy_, cursors_, doc);

    save_reference(reference_, doc);

    save_generator(generator_, doc);

    save_preferences(preferences_, doc);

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
        if (!input) {
            return {{"success", false},
                    {"error", tr("Não foi possível abrir o arquivo SET.")}};
        }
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
        if (!applied) {
            return {{"success", false},
                    {"error", QString::fromStdString(applied.error())}};
        }

        std::array<bool, ANALOG_CHANNEL_COUNT> activation_changed{};
        {
            std::scoped_lock lock(data_mutex_);
            for (size_t ch = 0; ch < channels_.size(); ++ch) {
                activation_changed[ch] = channels_[ch].active != doc.channels[ch].active;
                channels_[ch].active = doc.channels[ch].active;
                if (!settings->channels[ch]) {
                    continue;
                }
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
        if (std::ranges::any_of(activation_changed,
                                [](bool changed) { return changed; })) {
            sync_synthetic_channels();
        }
        for (size_t ch = 0; ch < channels_.size(); ++ch) {
            if (settings->channels[ch] || activation_changed[ch]) {
                emit channelConfigChanged(static_cast<int>(ch));
            }
        }
        emit triggerConfigChanged();
        const bool coupling_pending = applied->coupling_omitted;
        const bool bandwidth_pending = applied->bandwidth_limit_omitted;
        QString notice;
        if (coupling_pending && bandwidth_pending) {
            notice = tr("O acoplamento e o limite de banda do arquivo SET não foram aplicados.");
        } else if (coupling_pending) {
            notice = tr("O acoplamento do arquivo SET não foi aplicado.");
        } else if (bandwidth_pending) {
            notice = tr("O limite de banda do arquivo SET não foi aplicado.");
        }
        return {{"success", true}, {"imported_set", true}, {"import_notice", notice}};
    }
    auto [opt_doc, res] = storage::SessionDocument::load_from_file(QFileInfo(local).filesystemFilePath());
    if (!opt_doc.has_value()) {
        result["success"] = false;
        result["error"] = QString::fromStdString(res.error);
        return result;
    }

    const auto& doc = *opt_doc;

    if (generator_.request_pending()) {
        result["success"] = false;
        result["error"] = tr("Aguarde a resposta do gerador antes de restaurar a sessão.");
        return result;
    }

    if (generator_.running() && (mode_ == 2 || !generator_.stop())) {
        result["success"] = false;
        result["error"] = tr("Pare o gerador antes de restaurar a sessão.");
        return result;
    }

    // 1. Canais
    for (size_t ch = 0; ch < channels_.size(); ++ch) {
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

    restore_analysis(doc, spectrum_, math_, xy_, cursors_);

    restore_reference(doc, reference_);

    if (cursors_.mode() > 0 && cursors_.source() == CursorEngine::REFERENCE_SOURCE_INDEX) {
        trigger_cursor_calculation();
    }

    restore_generator_pattern(doc, generator_.editor());
    if (mode_ != 2) {
        generator_.restore(doc.generator.configured);
    }
    emit generatorPatternChanged();
    emit generatorStateChanged();

    restore_preferences(doc, preferences_);

    // 7. Sincronização com o Serviço e Hardware
    if (service_ready()) {
        int mask = doc.acquisition.channel_mask;
        if (mask < 1 || mask > storage::AcquisitionSessionConfig::MAX_CHANNEL_MASK) {
            mask = 0;
            for (int ch = 0; ch < channel_count(); ++ch) {
                if (channels_[ch].active) {
                    mask |= (1 << ch);
                }
            }
            if (mask == 0) {
                mask = storage::AcquisitionSessionConfig::DEFAULT_CHANNEL_MASK;
            }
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
    if (generator_.request_pending()) {
        session_warnings_ = {tr("Aguarde a resposta do gerador antes de restaurar os padrões.")};
        emit sessionWarningsChanged();
        return;
    }
    if (generator_.running() && (mode_ == 2 || !generator_.stop())) {
        session_warnings_ = {tr("Pare o gerador antes de restaurar os padrões.")};
        emit sessionWarningsChanged();
        return;
    }
    auto default_doc = storage::SessionDocument::create_default();

    for (size_t ch = 0; ch < channels_.size(); ++ch) {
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

    spectrum_.set_enabled(false);
    math_.set_enabled(false);
    xy_.set_enabled(false);
    cursors_.set_mode(0);

    reference_.clear();

    {
        generator_.editor().replace(generator::DigitalPatternModel::make_square_wave());
        if (mode_ != 2) {
            generator_.restore(false);
        }
    }
    emit generatorPatternChanged();
    emit generatorStateChanged();

    preferences_.reset();

    if (service_ready()) {
        configureServiceMask(service_device_.isEmpty() ? "sim" : service_device_,
                             default_doc.acquisition.channel_mask, default_doc.acquisition.sample_rate_code, "triggered");
    }

    current_session_file_.clear();
    emit sessionFileChanged(current_session_file_);
    session_warnings_.clear();
    emit sessionWarningsChanged();
}

QVariantMap OscilloscopeController::getSessionSummary() const {
    QVariantMap summary;
    summary["sessionFile"] = current_session_file_;
    summary["theme"] = preferences_.theme();
    summary["gridStyle"] = preferences_.grid_style();
    summary["gridIntensity"] = preferences_.grid_intensity();
    summary["language"] = preferences_.language();
    summary["timebase"] = timebase_string();
    summary["triggerChannel"] = trigger_channel_ + 1;
    summary["triggerLevel"] = trigger_level_;
    summary["fftEnabled"] = spectrum_.enabled();
    summary["mathEnabled"] = math_.enabled();
    summary["xyEnabled"] = xy_.enabled();
    summary["cursorsEnabled"] = (cursors_.mode() != 0);
    summary["refEnabled"] = reference_.enabled();
    summary["generatorConfigured"] = generator_.configured();
    summary["generatorRunning"] = generator_.running();

    QVariantList ch_list;
    for (int i = 0; i < ANALOG_CHANNEL_COUNT; ++i) {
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
    const std::array<ChannelPresentationConfig, core::SampleBatch::CHANNEL_SLOTS>& channels,
    const std::array<core::ChannelStatistics, core::SampleBatch::CHANNEL_SLOTS>& stats,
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
    if (timebase_index >= 0 && timebase_index < static_cast<int>(std::size(TIMEBASE_SECONDS))) {
        d.timebase_s_per_div = TIMEBASE_SECONDS[timebase_index];
    }

    d.trigger_description = "CH" + std::to_string(trigger_ch + 1) +
        (trigger_slope == 0 ? " Borda de Subida @ " : " Borda de Descida @ ") +
        std::to_string(trigger_level) + " V";

    for (size_t ch = 0; ch < channels.size(); ++ch) {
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
        constexpr int REFERENCE_REPORT_CHANNEL_ID = 9;
        ref_d.channel_id = REFERENCE_REPORT_CHANNEL_ID;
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
        std::scoped_lock lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, reference_.snapshot(), reference_.enabled(), generator_.configured(), generator_.editor().snapshot());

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
        std::scoped_lock lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, reference_.snapshot(), reference_.enabled(), generator_.configured(), generator_.editor().snapshot());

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
        std::scoped_lock lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, reference_.snapshot(), reference_.enabled(), generator_.configured(), generator_.editor().snapshot());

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
        std::scoped_lock lock(data_mutex_);
        batch = latest_batch_;
        rate = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;
    }

    storage::WaveformExportData data = prepare_export_data(
        rate, timebase_index_, trigger_channel_, trigger_slope_, trigger_level_,
        channels_, stats_, batch, reference_.snapshot(), reference_.enabled(), generator_.configured(), generator_.editor().snapshot());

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
