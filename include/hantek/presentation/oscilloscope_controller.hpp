#pragma once

#include <QObject>
#include <QColor>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QTimer>
#include <QLocalSocket>
#include <QJsonObject>
#include <QList>
#include <vector>
#include <array>
#include <mutex>
#include <memory>
#include <string>
#include <optional>
#include <cstdint>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/calibration/probe_profile.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/dsp/math_channel.hpp"
#include "hantek/dsp/xy_plot.hpp"
#include "hantek/dsp/cursor_system.hpp"
#include "hantek/dsp/reference_trace.hpp"
#include "hantek/automotive/automotive_analyzer.hpp"
#include "hantek/generator/digital_pattern_model.hpp"
#include "hantek/generator/pattern_editor.hpp"
#include "hantek/storage/session_document.hpp"
#include "hantek/storage/scope_drc.hpp"
#include "hantek/storage/report_generator.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/presentation/service_link.hpp"

namespace hantek::presentation {

// Identity of the last batch published to the local (simulated/CSV) history.
// Kept apart from latest_batch_, which the producer callback overwrites.
struct LocalHistoryOrigin {
    core::SignalSource source{core::SignalSource::UsbHardware};
    std::string session_id{};
    uint64_t sequence_id{0};
};

enum class LocalHistoryStep { Repeat, Append, Restart };

[[nodiscard]] inline LocalHistoryStep classify_local_history_step(
        const std::optional<LocalHistoryOrigin>& last, const core::SampleBatch& batch) noexcept {
    if (!last || last->source != batch.source || last->session_id != batch.session_id)
        return LocalHistoryStep::Restart;
    if (batch.sequence_id == last->sequence_id) return LocalHistoryStep::Repeat;
    return batch.sequence_id > last->sequence_id ? LocalHistoryStep::Append : LocalHistoryStep::Restart;
}

struct ChannelPresentationConfig {
    bool active{true};
    double volt_div{1.0};
    double offset_volts{0.0};
    QColor color{0xFF, 0xE6, 0x00};
    calibration::ProbeType probe_type{calibration::ProbeType::Voltage1X};
    calibration::CalibrationProfile profile{};
    bool inverted{false};
};

class OscilloscopeController : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString acquisitionState READ acquisition_state NOTIFY acquisitionStateChanged)
    Q_PROPERTY(bool isRecording READ is_recording NOTIFY recordingChanged)
    Q_PROPERTY(qint64 historyBudgetBytes READ history_budget_bytes WRITE set_history_budget_bytes NOTIFY historyTelemetryChanged)
    Q_PROPERTY(qint64 historyUsedBytes READ history_used_bytes NOTIFY historyTelemetryChanged)
    Q_PROPERTY(int historyBlocksCount READ history_blocks_count NOTIFY historyTelemetryChanged)
    Q_PROPERTY(double historyDurationSec READ history_duration_sec NOTIFY historyTelemetryChanged)
    Q_PROPERTY(int analysisWindowPoints READ analysis_window_points NOTIFY historyTelemetryChanged)
    Q_PROPERTY(QString serviceStatus READ service_status NOTIFY serviceChanged)
    Q_PROPERTY(QString serviceDevice READ service_device NOTIFY serviceChanged)
    Q_PROPERTY(int serviceChannelMask READ service_channel_mask NOTIFY serviceChanged)
    Q_PROPERTY(int serviceRate READ service_rate NOTIFY serviceChanged)
    Q_PROPERTY(QString serviceMode READ service_mode NOTIFY serviceChanged)
    Q_PROPERTY(QJsonObject serviceSettings READ service_settings NOTIFY serviceChanged)
    Q_PROPERTY(bool serviceReady READ service_ready NOTIFY serviceChanged)
    Q_PROPERTY(int recordingSegmentMiB MEMBER recording_segment_mib_)
    Q_PROPERTY(int recordingSegmentSeconds MEMBER recording_segment_seconds_)
    Q_PROPERTY(int recordingDiskReserveMiB MEMBER recording_disk_reserve_mib_)
    Q_PROPERTY(bool recordingSyncOnClose MEMBER recording_sync_on_close_)
    Q_PROPERTY(int recordingFlushMs MEMBER recording_flush_ms_)
    Q_PROPERTY(QString recordingManifest READ recording_manifest NOTIFY serviceChanged)
    Q_PROPERTY(double channelSampleRate READ get_sample_rate NOTIFY dataUpdated)
    Q_PROPERTY(bool sampleTimingAvailable READ sample_timing_available NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(bool sampleTimingInferred READ sample_timing_inferred NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(bool running READ is_running NOTIFY runningChanged)
    Q_PROPERTY(QString replayPosition READ replay_position NOTIFY replayPositionChanged)
    Q_PROPERTY(bool replayIndexing READ replay_indexing NOTIFY replayPositionChanged)
    Q_PROPERTY(int replayBlockCount READ replay_block_count NOTIFY replayPositionChanged)
    Q_PROPERTY(double replayDurationSeconds READ replay_duration_seconds NOTIFY replayPositionChanged)
    Q_PROPERTY(int replayBlockNumber READ replay_block_number NOTIFY replayPositionChanged)
    Q_PROPERTY(qulonglong replayCacheBytes READ replay_cache_bytes NOTIFY replayPositionChanged)
    Q_PROPERTY(QVariantList replayOverview READ replay_overview NOTIFY replayOverviewChanged)
    Q_PROPERTY(int replayOverviewChannel READ replay_overview_channel NOTIFY replayOverviewChanged)
    Q_PROPERTY(bool canExportReplay READ can_export_replay NOTIFY replayPositionChanged)
    Q_PROPERTY(bool scopeCsvLoaded READ scope_csv_loaded NOTIFY replayPositionChanged)
    Q_PROPERTY(bool scopeDrcLoaded READ scope_drc_loaded NOTIFY replayPositionChanged)
    Q_PROPERTY(bool replayExportBusy READ replay_export_busy NOTIFY replayExportChanged)
    Q_PROPERTY(QString replayExportStatus READ replay_export_status NOTIFY replayExportChanged)
    Q_PROPERTY(QString gapNeighborAction READ gap_neighbor_action NOTIFY replayPositionChanged)
    Q_PROPERTY(int mode READ mode WRITE set_mode NOTIFY modeChanged)
    Q_PROPERTY(int timebaseIndex READ timebase_index WRITE set_timebase_index NOTIFY timebaseIndexChanged)
    Q_PROPERTY(QString timebaseString READ timebase_string NOTIFY timebaseIndexChanged)
    Q_PROPERTY(int triggerChannel READ trigger_channel WRITE set_trigger_channel NOTIFY triggerConfigChanged)
    Q_PROPERTY(double triggerLevel READ trigger_level WRITE set_trigger_level NOTIFY triggerConfigChanged)
    Q_PROPERTY(int triggerSlope READ trigger_slope WRITE set_trigger_slope NOTIFY triggerConfigChanged)
    Q_PROPERTY(QString diagnosticText READ diagnostic_text NOTIFY diagnosticTextChanged)
    Q_PROPERTY(QString currentAmrFile READ current_amr_file NOTIFY currentAmrFileChanged)
    Q_PROPERTY(QString currentPresetName READ current_preset_name NOTIFY currentPresetNameChanged)
    Q_PROPERTY(int channelCount READ channel_count CONSTANT)

    // Ferramenta de Análise FFT Integrada (G21)
    Q_PROPERTY(bool fftEnabled READ fft_enabled WRITE set_fft_enabled NOTIFY fftEnabledChanged)
    Q_PROPERTY(int fftChannel READ fft_channel WRITE set_fft_channel NOTIFY fftChannelChanged)
    Q_PROPERTY(int fftWindow READ fft_window WRITE set_fft_window NOTIFY fftWindowChanged)
    Q_PROPERTY(int fftScale READ fft_scale WRITE set_fft_scale NOTIFY fftScaleChanged)
    Q_PROPERTY(int fftSize READ fft_size WRITE set_fft_size NOTIFY fftSizeChanged)
    Q_PROPERTY(double fftPeakFrequency READ fft_peak_frequency NOTIFY fftResultUpdated)
    Q_PROPERTY(double fftPeakMagnitude READ fft_peak_magnitude NOTIFY fftResultUpdated)
    Q_PROPERTY(double fftFrequencyStep READ fft_frequency_step NOTIFY fftResultUpdated)
    Q_PROPERTY(double fftWindowDuration READ fft_window_duration NOTIFY fftResultUpdated)
    Q_PROPERTY(double fftNyquistFrequency READ fft_nyquist_frequency NOTIFY fftResultUpdated)
    Q_PROPERTY(bool fftValid READ fft_valid NOTIFY fftResultUpdated)
    Q_PROPERTY(QString fftStatusText READ fft_status_text NOTIFY fftStatusChanged)
    Q_PROPERTY(int sampleCount READ sample_count NOTIFY dataUpdated)
    Q_PROPERTY(double timeSpanSeconds READ time_span_seconds NOTIFY dataUpdated)

    // Canal Matemático Integrado (G22)
    Q_PROPERTY(bool mathEnabled READ math_enabled WRITE set_math_enabled NOTIFY mathConfigChanged)
    Q_PROPERTY(int mathOperator READ math_operator WRITE set_math_operator NOTIFY mathConfigChanged)
    Q_PROPERTY(int mathChannelA READ math_channel_a WRITE set_math_channel_a NOTIFY mathConfigChanged)
    Q_PROPERTY(int mathChannelB READ math_channel_b WRITE set_math_channel_b NOTIFY mathConfigChanged)
    Q_PROPERTY(double mathScalarB READ math_scalar_b WRITE set_math_scalar_b NOTIFY mathConfigChanged)
    Q_PROPERTY(bool mathUseScalarB READ math_use_scalar_b WRITE set_math_use_scalar_b NOTIFY mathConfigChanged)
    Q_PROPERTY(QString mathUnit READ math_unit NOTIFY mathResultUpdated)
    Q_PROPERTY(QString mathStatus READ math_status NOTIFY mathResultUpdated)
    Q_PROPERTY(bool mathValid READ math_valid NOTIFY mathResultUpdated)

    // Modo X-Y Integrado (G23)
    Q_PROPERTY(bool xyModeEnabled READ xy_mode_enabled WRITE set_xy_mode_enabled NOTIFY xyConfigChanged)
    Q_PROPERTY(int xyChannelX READ xy_channel_x WRITE set_xy_channel_x NOTIFY xyConfigChanged)
    Q_PROPERTY(int xyChannelY READ xy_channel_y WRITE set_xy_channel_y NOTIFY xyConfigChanged)
    Q_PROPERTY(double xyDeskewSeconds READ xy_deskew_seconds WRITE set_xy_deskew_seconds NOTIFY xyConfigChanged)
    Q_PROPERTY(double xyEstimatedPhaseDeg READ xy_estimated_phase_deg NOTIFY xyDataUpdated)
    Q_PROPERTY(bool xyPhaseValid READ xy_phase_valid NOTIFY xyDataUpdated)
    Q_PROPERTY(QString xyUnitX READ xy_unit_x NOTIFY xyDataUpdated)
    Q_PROPERTY(QString xyUnitY READ xy_unit_y NOTIFY xyDataUpdated)
    Q_PROPERTY(bool xyValid READ xy_valid NOTIFY xyDataUpdated)

    // Sistema de Cursores Integrado (G24)
    Q_PROPERTY(int cursorMode READ cursor_mode WRITE set_cursor_mode NOTIFY cursorConfigChanged)
    Q_PROPERTY(int cursorSource READ cursor_source WRITE set_cursor_source NOTIFY cursorConfigChanged)
    Q_PROPERTY(double cursor1Time READ cursor1_time WRITE set_cursor1_time NOTIFY cursorConfigChanged)
    Q_PROPERTY(double cursor2Time READ cursor2_time WRITE set_cursor2_time NOTIFY cursorConfigChanged)
    Q_PROPERTY(double cursor1Voltage READ cursor1_voltage WRITE set_cursor1_voltage NOTIFY cursorConfigChanged)
    Q_PROPERTY(double cursor2Voltage READ cursor2_voltage WRITE set_cursor2_voltage NOTIFY cursorConfigChanged)
    Q_PROPERTY(QString cursorTime1Readout READ cursor_time1_readout NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(QString cursorTime2Readout READ cursor_time2_readout NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(QString cursorDeltaTime READ cursor_delta_time NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(QString cursorInvDeltaTime READ cursor_inv_delta_time NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(QString cursorVolt1Readout READ cursor_volt1_readout NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(QString cursorVolt2Readout READ cursor_volt2_readout NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(QString cursorDeltaVoltage READ cursor_delta_voltage NOTIFY cursorReadoutsChanged)
    Q_PROPERTY(bool cursorValid READ cursor_valid NOTIFY cursorReadoutsChanged)

    // Curvas de Referência Independentes (G25)
    Q_PROPERTY(bool refEnabled READ ref_enabled WRITE set_ref_enabled NOTIFY referenceChanged)
    Q_PROPERTY(QString refName READ ref_name NOTIFY referenceChanged)
    Q_PROPERTY(QString refSourceDescription READ ref_source_description NOTIFY referenceChanged)
    Q_PROPERTY(int refSampleCount READ ref_sample_count NOTIFY referenceChanged)
    Q_PROPERTY(double refSampleRate READ ref_sample_rate NOTIFY referenceChanged)
    Q_PROPERTY(QString refFileError READ ref_file_error NOTIFY referenceFileErrorChanged)
    Q_PROPERTY(double refVoltDiv READ ref_volt_div WRITE set_ref_volt_div NOTIFY referenceChanged)
    Q_PROPERTY(double refOffsetVolts READ ref_offset_volts WRITE set_ref_offset_volts NOTIFY referenceChanged)
    Q_PROPERTY(QString refUnit READ ref_unit NOTIFY referenceChanged)
    Q_PROPERTY(bool refValid READ ref_valid NOTIFY referenceChanged)

    // Gerador de Funções e Editor Digital D0..D7 (G29/G30)
    Q_PROPERTY(bool generatorRunning READ generator_running WRITE set_generator_running NOTIFY generatorStateChanged)
    Q_PROPERTY(bool generatorOutputUncertain READ generator_output_uncertain NOTIFY generatorStateChanged)
    Q_PROPERTY(bool generatorConfigured READ generator_configured NOTIFY generatorStateChanged)
    Q_PROPERTY(QString generatorStateOrigin READ generator_state_origin NOTIFY generatorStateChanged)
    Q_PROPERTY(bool generatorRequestPending READ generator_request_pending NOTIFY generatorStateChanged)
    Q_PROPERTY(QString generatorLastError READ generator_last_error NOTIFY generatorStateChanged)
    Q_PROPERTY(bool generatorHardwareReadbackSupported READ generator_readback_supported NOTIFY generatorStateChanged)
    Q_PROPERTY(int generatorBackendPoints READ generator_backend_points NOTIFY generatorStateChanged)
    Q_PROPERTY(double generatorBackendStepUs READ generator_backend_step_us NOTIFY generatorStateChanged)
    Q_PROPERTY(int generatorPointCount READ generator_point_count NOTIFY generatorPatternChanged)
    Q_PROPERTY(int generatorTrackCount READ generator_track_count NOTIFY generatorPatternChanged)
    Q_PROPERTY(double generatorStepUs READ generator_step_us NOTIFY generatorPatternChanged)
    Q_PROPERTY(double generatorFrequencyHz READ generator_frequency_hz NOTIFY generatorPatternChanged)
    Q_PROPERTY(double generatorRpm READ generator_rpm NOTIFY generatorPatternChanged)
    Q_PROPERTY(QString generatorPresetName READ generator_preset_name NOTIFY generatorPatternChanged)

    // Persistência de Sessões, Configurações e Preferências (G32)
    Q_PROPERTY(QString theme READ theme WRITE set_theme NOTIFY preferencesChanged)
    Q_PROPERTY(QString gridStyle READ grid_style WRITE set_grid_style NOTIFY preferencesChanged)
    Q_PROPERTY(double gridIntensity READ grid_intensity WRITE set_grid_intensity NOTIFY preferencesChanged)
    Q_PROPERTY(bool showGrid READ show_grid WRITE set_show_grid NOTIFY preferencesChanged)
    Q_PROPERTY(bool showSidebar READ show_sidebar WRITE set_show_sidebar NOTIFY preferencesChanged)
    Q_PROPERTY(bool showMeasurements READ show_measurements WRITE set_show_measurements NOTIFY preferencesChanged)
    Q_PROPERTY(QString language READ language WRITE set_language NOTIFY preferencesChanged)
    Q_PROPERTY(QString currentSessionFile READ current_session_file NOTIFY sessionFileChanged)
    Q_PROPERTY(QStringList sessionWarnings READ session_warnings NOTIFY sessionWarningsChanged)

public:
    explicit OscilloscopeController(QObject* parent = nullptr);
    ~OscilloscopeController() override;

    QString service_status() const { return service_status_; }
    QString service_device() const { return service_device_; }
    int service_channel_mask() const { return service_config_.value("channel_mask").toInt(); }
    int service_rate() const { return service_config_.value("rate").toInt(3); }
    QString service_mode() const { return service_config_.value("mode").toString("triggered"); }
    QJsonObject service_settings() const { return service_config_; }
    QString recording_manifest() const { return recording_manifest_; }
    bool service_ready() const { return service_link_.ready(); }
    Q_INVOKABLE void configureService(const QString& device, int channels, int rate);
    Q_INVOKABLE void configureServiceMask(const QString& device, int mask, int rate, const QString& mode = {},
                                         const QJsonObject& settings = {});
    Q_INVOKABLE QVariantList serviceRateOptions(const QString& device, const QString& mode, int preTrigger = -1) const;
    Q_INVOKABLE double usbChannelRate(const QString& mode, int rate, int mask) const;
    [[nodiscard]] bool is_running() const noexcept { return is_running_; }
    QString replay_position() const { return replay_position_; }
    int replay_block_count() const;
    double replay_duration_seconds() const;
    int replay_block_number() const;
    qulonglong replay_cache_bytes() const noexcept { return replay_index_ ? replay_cache_bytes_ : 0; }
    QVariantList replay_overview() const { return replay_index_ ? replay_overview_ : QVariantList{}; }
    int replay_overview_channel() const { return replay_index_ ? replay_overview_channel_ : 0; }
    bool can_export_replay() const { return mode_ == 1 && (replay_reader_ || replay_index_); }
    bool replay_indexing() const noexcept { return bool(replay_index_cancel_); }
    bool scope_csv_loaded() const noexcept { return scope_csv_loaded_; }
    bool scope_drc_loaded() const noexcept { return bool(replay_drc_); }
    bool replay_export_busy() const { return bool(replay_export_cancel_); }
    QString replay_export_status() const { return replay_export_status_; }
    QString gap_neighbor_action() const;
    Q_INVOKABLE void showGapNeighbor();
    Q_INVOKABLE bool loadLsrecFile(const QString& path);
    Q_INVOKABLE bool loadScopeCsvFile(const QString& path);
    Q_INVOKABLE bool loadScopeDrcFile(const QString& path);
    Q_INVOKABLE bool loadReplayManifest(const QString& path);
    Q_INVOKABLE bool seekReplayBlock(int number);
    Q_INVOKABLE bool seekReplayTime(double seconds);
    Q_INVOKABLE bool seekReplayOverviewBin(int bin);
    [[nodiscard]] int mode() const noexcept { return mode_; }
    void set_mode(int mode);

    [[nodiscard]] int timebase_index() const noexcept { return timebase_index_; }
    void set_timebase_index(int index);
    [[nodiscard]] QString timebase_string() const;

    [[nodiscard]] int trigger_channel() const;
    void set_trigger_channel(int ch);

    [[nodiscard]] double trigger_level() const;
    void set_trigger_level(double level);

    [[nodiscard]] int trigger_slope() const;
    void set_trigger_slope(int slope);

    [[nodiscard]] QString diagnostic_text() const { return diagnostic_text_; }
    [[nodiscard]] QString current_amr_file() const { return current_amr_file_; }
    [[nodiscard]] QString current_preset_name() const { return current_preset_name_; }
    [[nodiscard]] int channel_count() const noexcept { return 8; }

    [[nodiscard]] QString acquisition_state() const { return acquisition_state_; }
    [[nodiscard]] bool is_recording() const { return is_recording_; }
    [[nodiscard]] qint64 history_budget_bytes() const noexcept { return history_budget_bytes_; }
    void set_history_budget_bytes(qint64 bytes);
    [[nodiscard]] qint64 history_used_bytes() const noexcept { return history_used_bytes_; }
    [[nodiscard]] int history_blocks_count() const noexcept { return history_blocks_count_; }
    [[nodiscard]] double history_duration_sec() const noexcept { return history_duration_sec_; }
    [[nodiscard]] int analysis_window_points() const noexcept { return analysis_window_points_; }
    Q_INVOKABLE void cancelAcquisition();

    // Métodos invocáveis a partir do QML
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void single();
    Q_INVOKABLE bool loadAmrFile(const QString& filePath);
    Q_INVOKABLE bool applyPreset(const QString& presetId);
    Q_INVOKABLE bool exportCsv(const QString& filePath);
    Q_INVOKABLE bool exportReplayCsv(const QString& filePath, const QString& timeReference = QString(),
                                    bool displayedBlockOnly = false);
    Q_INVOKABLE void cancelReplayExport();

    Q_INVOKABLE bool isChannelActive(int ch) const;
    Q_INVOKABLE void setChannelActive(int ch, bool active);

    Q_INVOKABLE double getChannelVoltDiv(int ch) const;
    Q_INVOKABLE void setChannelVoltDiv(int ch, double voltDiv);

    Q_INVOKABLE double getChannelOffset(int ch) const;
    Q_INVOKABLE void setChannelOffset(int ch, double offset);

    Q_INVOKABLE QString getChannelProbe(int ch) const;
    Q_INVOKABLE void setChannelProbe(int ch, const QString& probeName);

    Q_INVOKABLE bool isChannelInverted(int ch) const;
    Q_INVOKABLE void setChannelInverted(int ch, bool inverted);

    Q_INVOKABLE QString getChannelUnit(int ch) const;
    Q_INVOKABLE QVariantList getAvailableProbes() const;
    Q_INVOKABLE void tareChannel(int ch);
    Q_INVOKABLE QJsonObject getChannelCalibrationProfile(int ch) const;
    Q_INVOKABLE bool applyChannelCalibrationProfile(int ch, const QJsonObject& profileJson);
    Q_INVOKABLE void setChannelCustomProbe(int ch, const QString& name, double scale, const QString& unit, double userOffset);

    Q_INVOKABLE QColor getChannelColor(int ch) const;

    Q_INVOKABLE QString getMeasurement(int ch, const QString& param) const;

    Q_INVOKABLE QVariantList getPresetCategories() const;
    Q_INVOKABLE QVariantList getPresetsForCategory(int categoryIndex) const;

    Q_INVOKABLE int getChannelSampleCount(int ch) const;
    Q_INVOKABLE double getChannelTimeSpan(int ch) const;

    // Métodos Q_INVOKABLE para extração de dados FFT (G21)
    Q_INVOKABLE QVariantList getFftMagnitudes() const;
    Q_INVOKABLE QVariantList getFftEnvelope(int columns) const;
    Q_INVOKABLE QVariantList getFftPhases() const;
    Q_INVOKABLE QVariantList getFftFrequencies() const;

    // Métodos Q_INVOKABLE para extração de dados do Canal Matemático (G22)
    Q_INVOKABLE QList<double> getMathSamples() const;
    Q_INVOKABLE QString getMathMeasurement(const QString& param) const;

    // Métodos Q_INVOKABLE para extração de dados do Modo X-Y (G23)
    Q_INVOKABLE QVariantList getXyPoints() const;
    Q_INVOKABLE void resetXyPlot();

    // Métodos Q_INVOKABLE para posicionamento de Cursores (G24)
    Q_INVOKABLE void setCursor1Position(double time_s, double volt);
    Q_INVOKABLE void setCursor2Position(double time_s, double volt);
    Q_INVOKABLE void moveCursorDelta(int cursor_index, double dt_s, double dv);

    // Métodos Q_INVOKABLE para Curvas de Referência (G25)
    Q_INVOKABLE void captureReference(int source_channel);
    Q_INVOKABLE bool loadReferenceRfc(const QString& path, double sample_rate = 0.0);
    Q_INVOKABLE bool saveReferenceRfc(const QString& path);
    Q_INVOKABLE bool loadReferenceAmr(const QString& path, int channel, double sample_rate = 0.0);
    Q_INVOKABLE void clearReference();
    Q_INVOKABLE QList<double> getReferenceSamples() const;
    Q_INVOKABLE QString getRefMeasurement(const QString& param) const;

    // Métodos Q_INVOKABLE para o Catálogo e Guia Automotivo (G27)
    Q_INVOKABLE QVariantList getDiagnosticCatalog(const QString& categoryFilter = "", const QString& searchQuery = "") const;
    Q_INVOKABLE QVariantMap getProcedureDetails(const QString& procedureId) const;
    Q_INVOKABLE bool applyProcedure(const QString& procedureId);
    Q_INVOKABLE QVariantMap getCatalogSummary() const;

    // Métodos Q_INVOKABLE para Análises Automotivas Especializadas (G28)
    Q_INVOKABLE QVariantMap runIgnitionAnalysis(int channel = 0, int polarity = 0);
    Q_INVOKABLE QVariantMap runCrankshaftAnalysis(int channel = 0);
    Q_INVOKABLE QVariantMap runCkpCmpCorrelation(int ckp_channel = 0, int cmp_channel = 1);
    Q_INVOKABLE QVariantMap runInjectorAnalysis(int channel = 0, int current_channel = -1);
    [[nodiscard]] QString active_procedure_id() const { return active_procedure_id_; }

    // Métodos Q_INVOKABLE para o Gerador e Editor Digital (G29)
    Q_INVOKABLE bool loadGeneratorSqu(const QString& path);
    Q_INVOKABLE bool saveGeneratorSqu(const QString& path) const;
    Q_INVOKABLE bool applyGeneratorPreset(const QString& presetName);
    Q_INVOKABLE bool setGeneratorPointCount(int points);
    Q_INVOKABLE bool setGeneratorStepUs(double stepUs);
    Q_INVOKABLE bool setGeneratorFrequency(double freqHz);
    Q_INVOKABLE bool setGeneratorRpm(double rpm, bool degrees720 = true);
    Q_INVOKABLE bool setGeneratorBit(int point, int track, bool high);
    Q_INVOKABLE bool setGeneratorRange(int first, int last, int track, bool high);
    Q_INVOKABLE bool toggleGeneratorBit(int point, int track);
    Q_INVOKABLE void invertGeneratorTrack(int track);
    Q_INVOKABLE void clearGeneratorPattern();
    Q_INVOKABLE int getGeneratorPointMask(int point) const;
    Q_INVOKABLE QList<int> getGeneratorTrackSamples(int track) const;
    [[nodiscard]] generator::DigitalPatternModel generator_pattern_snapshot() const;
    Q_INVOKABLE QVariantMap getGeneratorSummary() const;
    Q_INVOKABLE bool startGenerator();
    Q_INVOKABLE bool stopGenerator();
    Q_INVOKABLE bool uploadGeneratorPattern();
    Q_INVOKABLE bool readbackGeneratorPattern();

    // Persistência de Sessões, Configurações e Preferências (G32)
    Q_INVOKABLE bool saveSession(const QString& filePath);
    Q_INVOKABLE QVariantMap restoreSession(const QString& filePath);
    Q_INVOKABLE void resetToDefaults();
    Q_INVOKABLE QVariantMap getSessionSummary() const;

    // Exportação de Imagens, Relatórios e Dados Técnicos (G33)
    Q_INVOKABLE bool exportImage(const QString& filePath, int width = 1280, int height = 720,
                                 bool printFriendly = true, double startTime = 0.0, double endTime = -1.0);
    Q_INVOKABLE bool exportPdfReport(const QString& filePath, const QVariantMap& reportOptions = {});
    Q_INVOKABLE bool exportHtmlReport(const QString& filePath, const QVariantMap& reportOptions = {});
    Q_INVOKABLE bool exportData(const QString& filePath, const QString& format = "csv", double startTime = 0.0, double endTime = -1.0);
    Q_INVOKABLE QVariantMap getExportCapabilities() const;
    Q_INVOKABLE QString lastReportExportError() const { return report_export_error_; }

    [[nodiscard]] QString theme() const { return theme_; }
    void set_theme(const QString& t);
    [[nodiscard]] QString grid_style() const { return grid_style_; }
    void set_grid_style(const QString& s);
    [[nodiscard]] double grid_intensity() const noexcept { return grid_intensity_; }
    void set_grid_intensity(double i);
    [[nodiscard]] bool show_grid() const noexcept { return show_grid_; }
    void set_show_grid(bool show);
    [[nodiscard]] bool show_sidebar() const noexcept { return show_sidebar_; }
    void set_show_sidebar(bool show);
    [[nodiscard]] bool show_measurements() const noexcept { return show_measurements_; }
    void set_show_measurements(bool show);
    [[nodiscard]] QString language() const { return language_; }
    void set_language(const QString& lang);
    [[nodiscard]] QString current_session_file() const { return current_session_file_; }
    [[nodiscard]] QStringList session_warnings() const { return session_warnings_; }
    [[nodiscard]] int generator_backend_points() const noexcept { return generator_backend_points_; }
    [[nodiscard]] double generator_backend_step_us() const noexcept { return generator_backend_step_us_; }
    [[nodiscard]] bool generator_output_uncertain() const noexcept { return generator_output_uncertain_; }
    [[nodiscard]] bool generator_request_pending() const noexcept { return generator_request_pending_; }
    [[nodiscard]] bool generator_running() const noexcept { return generator_running_; }
    void set_generator_running(bool running);
    [[nodiscard]] bool generator_configured() const noexcept { return generator_configured_; }
    [[nodiscard]] QString generator_state_origin() const { return generator_state_origin_; }
    [[nodiscard]] QString generator_last_error() const { return generator_last_error_; }
    [[nodiscard]] bool generator_readback_supported() const noexcept { return generator_readback_supported_; }
    [[nodiscard]] int generator_point_count() const noexcept;
    [[nodiscard]] int generator_track_count() const noexcept;
    [[nodiscard]] double generator_step_us() const noexcept;
    [[nodiscard]] double generator_frequency_hz() const noexcept;
    [[nodiscard]] double generator_rpm() const noexcept;
    [[nodiscard]] QString generator_preset_name() const;

    [[nodiscard]] bool fft_enabled() const noexcept { return fft_enabled_; }
    void set_fft_enabled(bool enabled);
    [[nodiscard]] int fft_channel() const noexcept { return fft_channel_; }
    void set_fft_channel(int ch);
    [[nodiscard]] int fft_window() const noexcept { return fft_window_; }
    void set_fft_window(int win);
    [[nodiscard]] int fft_scale() const noexcept { return fft_scale_; }
    void set_fft_scale(int sc);
    [[nodiscard]] int fft_size() const noexcept { return fft_size_; }
    void set_fft_size(int sz);
    [[nodiscard]] double fft_peak_frequency() const;
    [[nodiscard]] double fft_peak_magnitude() const;
    [[nodiscard]] double fft_frequency_step() const;
    [[nodiscard]] double fft_window_duration() const;
    [[nodiscard]] double fft_nyquist_frequency() const;
    [[nodiscard]] QString fft_status_text() const;
    [[nodiscard]] bool fft_valid() const;
    void trigger_fft_calculation(bool new_samples = false);
    void refresh_replay_analysis();
    void refresh_automotive_analysis(const core::SampleBatch& batch);

    // Métodos e controle do Canal Matemático (G22)
    [[nodiscard]] bool math_enabled() const noexcept { return math_enabled_; }
    void set_math_enabled(bool enabled);
    [[nodiscard]] int math_operator() const noexcept { return math_operator_; }
    void set_math_operator(int op);
    [[nodiscard]] int math_channel_a() const noexcept { return math_channel_a_; }
    void set_math_channel_a(int ch);
    [[nodiscard]] int math_channel_b() const noexcept { return math_channel_b_; }
    void set_math_channel_b(int ch);
    [[nodiscard]] double math_scalar_b() const noexcept { return math_scalar_b_; }
    void set_math_scalar_b(double val);
    [[nodiscard]] bool math_use_scalar_b() const noexcept { return math_use_scalar_b_; }
    void set_math_use_scalar_b(bool use);
    [[nodiscard]] QString math_unit() const;
    [[nodiscard]] QString math_status() const;
    [[nodiscard]] bool math_valid() const;
    void trigger_math_calculation();

    // Métodos e controle do Modo X-Y (G23)
    [[nodiscard]] bool xy_mode_enabled() const noexcept { return xy_mode_enabled_; }
    void set_xy_mode_enabled(bool enabled);
    [[nodiscard]] int xy_channel_x() const noexcept { return xy_channel_x_; }
    void set_xy_channel_x(int ch);
    [[nodiscard]] int xy_channel_y() const noexcept { return xy_channel_y_; }
    void set_xy_channel_y(int ch);
    [[nodiscard]] double xy_deskew_seconds() const noexcept { return xy_deskew_seconds_; }
    void set_xy_deskew_seconds(double s);
    [[nodiscard]] double xy_estimated_phase_deg() const;
    [[nodiscard]] bool xy_phase_valid() const;
    [[nodiscard]] QString xy_unit_x() const;
    [[nodiscard]] QString xy_unit_y() const;
    [[nodiscard]] bool xy_valid() const;
    void trigger_xy_calculation();

    // Métodos e controle do Sistema de Cursores (G24)
    [[nodiscard]] int cursor_mode() const noexcept { return cursor_mode_; }
    void set_cursor_mode(int mode);
    [[nodiscard]] int cursor_source() const noexcept { return cursor_source_; }
    void set_cursor_source(int source);
    [[nodiscard]] double cursor1_time() const noexcept { return cursor1_time_; }
    void set_cursor1_time(double t);
    [[nodiscard]] double cursor2_time() const noexcept { return cursor2_time_; }
    void set_cursor2_time(double t);
    [[nodiscard]] double cursor1_voltage() const noexcept { return cursor1_voltage_; }
    void set_cursor1_voltage(double v);
    [[nodiscard]] double cursor2_voltage() const noexcept { return cursor2_voltage_; }
    void set_cursor2_voltage(double v);
    [[nodiscard]] QString cursor_time1_readout() const;
    [[nodiscard]] QString cursor_time2_readout() const;
    [[nodiscard]] QString cursor_delta_time() const;
    [[nodiscard]] QString cursor_inv_delta_time() const;
    [[nodiscard]] QString cursor_volt1_readout() const;
    [[nodiscard]] QString cursor_volt2_readout() const;
    [[nodiscard]] QString cursor_delta_voltage() const;
    [[nodiscard]] bool cursor_valid() const;
    void trigger_cursor_calculation();

    // Métodos e controle de Curva de Referência (G25)
    [[nodiscard]] bool ref_enabled() const noexcept { return ref_enabled_; }
    void set_ref_enabled(bool enabled);
    [[nodiscard]] QString ref_name() const;
    [[nodiscard]] QString ref_source_description() const;
    [[nodiscard]] int ref_sample_count() const;
    [[nodiscard]] double ref_sample_rate() const;
    [[nodiscard]] QString ref_file_error() const { return ref_file_error_; }
    [[nodiscard]] double ref_volt_div() const;
    void set_ref_volt_div(double vd);
    [[nodiscard]] double ref_offset_volts() const;
    void set_ref_offset_volts(double offset);
    [[nodiscard]] QString ref_unit() const;
    [[nodiscard]] bool ref_valid() const;

    // Interface com o Scene Graph Renderer (thread-safe data extraction)
    std::vector<float> get_channel_data_copy(size_t ch) const;
    std::pair<std::vector<float>, std::vector<double>> get_channel_trace_copy(size_t ch) const;
    std::vector<float> get_ref_data_copy() const;
    std::vector<float> get_math_data_copy() const;
    std::vector<dsp::XyPoint> get_xy_data_copy() const;
    [[nodiscard]] double get_sample_rate() const;
    [[nodiscard]] bool sample_timing_available() const;
    [[nodiscard]] bool sample_timing_inferred() const;
    [[nodiscard]] int sample_count() const;
    [[nodiscard]] double time_span_seconds() const;
    void analyze_ignition(const std::vector<float>& ch1_samples, double sample_rate);
    void update_channel_measurements(const core::SampleBatch& batch);

signals:
    void replayPositionChanged();
    void replayOverviewChanged();
    void replayExportChanged();
    void runningChanged(bool running);
    void serviceChanged();
    void modeChanged(int mode);
    void timebaseIndexChanged(int index);
    void triggerConfigChanged();
    void diagnosticTextChanged(const QString& text);
    void currentAmrFileChanged(const QString& file);
    void currentPresetNameChanged(const QString& name);
    void channelConfigChanged(int ch);
    void dataUpdated();
    void measurementsUpdated();
    void acquisitionStateChanged(const QString& state);
    void recordingChanged(bool recording);
    void historyTelemetryChanged();
    void fftEnabledChanged(bool enabled);
    void fftChannelChanged(int ch);
    void fftWindowChanged(int win);
    void fftScaleChanged(int scale);
    void fftSizeChanged(int size);
    void fftResultUpdated();
    void fftStatusChanged();
    void mathConfigChanged();
    void mathResultUpdated();
    void xyConfigChanged();
    void xyDataUpdated();
    void cursorConfigChanged();
    void cursorReadoutsChanged();
    void referenceChanged();
    void referenceFileErrorChanged();
    void generatorStateChanged();
    void generatorPatternChanged();
    void preferencesChanged();
    void sessionFileChanged(const QString& filePath);
    void sessionWarningsChanged();

private slots:
    void on_timer_tick();
    void sync_local_history_telemetry();
    void show_replay_frame_in_history(const core::SampleBatch& batch);

private:
    bool request_service_preset(const QString& presetId, const QString& procedureId = {});
    // Service attachment (oscilloscope_controller_service.cpp).
    static QJsonObject settings_from(const service::api::AcquisitionConfig& config);
    static std::optional<service::api::AcquisitionConfig> config_from(const QString& device, const QJsonObject& settings);
    void setup_service();
    void attach_service();
    void update_service_subscription(bool force = false);
    void request_service_configuration(const QString& device, const QJsonObject& settings,
                                       const QString& preset = {}, const QString& procedure = {});
    void request_service_acquisition(bool single);
    void request_service_stop(bool cancel);
    void request_service_history(std::uint64_t bytes);
    template <class M> bool request_service_generator(const typename M::request_type& request);
    void apply_generator_readback(const service::api::GeneratorReadback& readback);
    bool edited(bool changed);
    void apply_service_status(const service::api::ServiceStatus& status);
    void apply_service_preview(service::api::PreviewFrame&& frame);
    void service_failed(const rpc::RpcError& error, bool generator = false, bool history = false);
    bool apply_confirmed_preset(const QString& presetId);
    void advance_replay();
    void begin_replay(const QString& path, uint8_t mask);
    void cancel_replay_index();
    std::shared_ptr<recording::CaptureReader> replay_reader_;
    std::shared_ptr<recording::IndexedCaptureReader> replay_index_;
    std::shared_ptr<storage::IndexedScopeDrcSession> replay_drc_;
    void show_scope_drc_frame(core::SampleBatch batch);
    std::shared_ptr<std::atomic<bool>> replay_index_cancel_;
    size_t replay_block_ = 0;
    qulonglong replay_cache_bytes_ = 0;
    QVariantList replay_overview_;
    int replay_overview_channel_ = 0;
    std::stop_source replay_stop_;
    QString replay_position_, replay_path_;
    bool scope_csv_loaded_{false};
    QString replay_export_status_;
    std::shared_ptr<std::atomic<bool>> replay_export_cancel_;
    struct GapNeighbor {
        core::SampleBatch batch;
        std::array<core::ChannelStatistics, 8> stats;
        QString position;
        bool showing_before{};
    };
    std::optional<GapNeighbor> gap_neighbor_;
    bool replay_pending_{}, replay_eof_{};
    void detach_service();
    ServiceLink service_link_;
    std::optional<service::api::ServiceStatus> service_confirmed_;
    QString service_status_, service_device_, service_error_;
    QString recording_manifest_;
    int recording_segment_mib_ = 0;
    int recording_segment_seconds_ = 0;
    int recording_disk_reserve_mib_ = -1;
    bool recording_sync_on_close_ = false;
    int recording_flush_ms_ = 0;
    std::optional<std::uint64_t> service_capture_generation_;
    QJsonObject service_config_;
    int service_hidden_mask_{};

    std::unique_ptr<backends::SimulatedDevice> sim_device_;
    mutable std::mutex data_mutex_;
    std::array<std::vector<float>, 8> service_display_;
    bool service_analysis_has_transforms_{false};
    std::array<std::vector<double>, 8> service_display_positions_;
    std::array<double, 8> service_source_span_{};
    double channel_time_span_locked(size_t channel) const;
    core::SampleBatch latest_batch_;
    double display_sample_rate_hz_{0.0};

    bool is_running_{false};
    QString acquisition_state_{"ready"};
    bool is_recording_{false};
    int mode_{0}; // 0 = Synthetic, 1 = Replay AMR, 2 = Hardware USB
    int timebase_index_{3}; // 200 kSa/s por padrão
    int trigger_channel_{0};
    double trigger_level_{0.0};
    int trigger_slope_{0}; // 0 = Rising, 1 = Falling

    QString diagnostic_text_{"Diagnóstico: Aguardando sinal..."};
    QString current_amr_file_{""};
    QString current_preset_name_{"Padrão (Senoides Sintéticas)"};
    QString active_procedure_id_{""};

    std::array<ChannelPresentationConfig, 8> channels_{};
    std::array<core::ChannelStatistics, 8> stats_{};

    // Estado da ferramenta FFT (G21)
    bool fft_enabled_{false};
    int fft_channel_{0};
    int fft_window_{1}; // 1 = Hanning
    int fft_scale_{1};  // 1 = Decibels (HTFFTDll)
    int fft_size_{1024};
    mutable std::mutex fft_mutex_;
    dsp::FftResult latest_fft_{};
    mutable QVariantList fft_envelope_cache_;
    mutable size_t fft_envelope_buckets_{};
    uint64_t fft_request_{};
    uint64_t fft_configuration_revision_{};
    bool fft_pending_{false};

    // Estado do canal matemático (G22)
    bool math_enabled_{false};
    int math_operator_{0}; // 0 = Add (A + B)
    int math_channel_a_{0};
    int math_channel_b_{1};
    double math_scalar_b_{0.0};
    bool math_use_scalar_b_{false};
    mutable std::mutex math_mutex_;
    dsp::MathResult latest_math_{};

    // Estado do Modo X-Y (G23)
    bool xy_mode_enabled_{false};
    int xy_channel_x_{0};
    int xy_channel_y_{1};
    double xy_deskew_seconds_{0.0};
    mutable std::mutex xy_mutex_;
    dsp::XyResult latest_xy_{};

    // Estado do Sistema de Cursores (G24)
    int cursor_mode_{0}; // 0 = Off, 1 = Vertical, 2 = Horizontal, 3 = Crosshair, 4 = Tracking
    int cursor_source_{0}; // 0..7 canais, 8 = Math, 9 = REF
    double cursor1_time_{0.0};
    double cursor2_time_{0.001};
    double cursor1_voltage_{0.0};
    double cursor2_voltage_{1.0};
    mutable std::mutex cursor_mutex_;
    dsp::CursorReadout latest_cursors_{};

    // Estado de Curva de Referência (G25)
    bool ref_enabled_{false};
    mutable std::mutex ref_mutex_;
    dsp::ReferenceTrace latest_ref_{};
    QString ref_file_error_;
    QString report_export_error_;
    void set_ref_file_error(QString error);

    // Estado do Gerador Digital D0..D7 (G29/G30)
    int generator_backend_points_{0};
    double generator_backend_step_us_{0};
    bool generator_request_pending_{false};
    bool generator_output_uncertain_{false};
    bool generator_running_{false};
    bool generator_configured_{false};
    QString generator_state_origin_{"unknown"};
    QString generator_last_error_{};
    bool generator_readback_supported_{true};
    generator::PatternEditor generator_editor_;

    QTimer* timer_{nullptr};
    void fail_service_connection(const QString& reason);
    void clear_service_samples();
    void sync_synthetic_channels();

    // Preferências e Gerenciamento de Sessão (G32)
    QString theme_{"dark"};
    QString grid_style_{"full"};
    double grid_intensity_{0.3};
    bool show_grid_{true};
    bool show_sidebar_{true};
    bool show_measurements_{true};
    QString language_{"pt-BR"};
    QString current_session_file_{};
    QStringList session_warnings_{};

    // Telemetria de Histórico e Memória em RAM (C06/C14)
    qint64 history_budget_bytes_{32 * 1024 * 1024};
    qint64 history_used_bytes_{0};
    int history_blocks_count_{0};
    double history_duration_sec_{0.0};
    int analysis_window_points_{512};
    service::AcquisitionHistory local_history_{32 * 1024 * 1024};
    std::optional<LocalHistoryOrigin> local_history_last_{};
};

} // namespace hantek::presentation
