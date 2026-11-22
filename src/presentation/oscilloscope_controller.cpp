#include "hantek/presentation/oscilloscope_controller.hpp"
#include <QFileInfo>
#include <fstream>
#include <cmath>
#include <filesystem>
#include "hantek/core/amr_parser.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"

namespace hantek::presentation {

static const std::array<QColor, 8> OFFICIAL_CHANNEL_COLORS = {
    QColor(0xFF, 0xE6, 0x00), // CH1: Amarelo
    QColor(0x00, 0xE5, 0xFF), // CH2: Ciano
    QColor(0xFF, 0x00, 0x7F), // CH3: Magenta
    QColor(0x00, 0xE6, 0x76), // CH4: Verde
    QColor(0xFF, 0x91, 0x00), // CH5: Laranja
    QColor(0x29, 0x79, 0xFF), // CH6: Azul Elétrico
    QColor(0xD5, 0x00, 0xF9), // CH7: Violeta
    QColor(0xEC, 0xEF, 0xF1)  // CH8: Prata / Branco
};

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
    }

    sim_device_ = std::make_unique<backends::SimulatedDevice>();
    (void)sim_device_->open();

    sim_device_->set_data_callback([this](const core::SampleBatch& batch) {
        std::lock_guard<std::mutex> lock(data_mutex_);
        latest_batch_ = batch;
    });

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &OscilloscopeController::on_timer_tick);

    start();
}

OscilloscopeController::~OscilloscopeController() {
    stop();
}

void OscilloscopeController::start() {
    if (!sim_device_) return;
    if (!sim_device_->is_acquiring()) {
        (void)sim_device_->start_acquisition(core::AcquisitionMode::Triggered);
    }
    is_running_ = true;
    timer_->start(33); // ~30 FPS refresh rate
    emit runningChanged(true);
}

void OscilloscopeController::stop() {
    if (sim_device_ && sim_device_->is_acquiring()) {
        (void)sim_device_->stop_acquisition();
    }
    is_running_ = false;
    timer_->stop();
    emit runningChanged(false);
}

void OscilloscopeController::single() {
    start();
    QTimer::singleShot(150, this, [this]() {
        stop();
    });
}

void OscilloscopeController::set_mode(int mode) {
    if (mode_ == mode) return;
    stop();
    mode_ = mode;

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
        // Modo USB real
    }

    emit modeChanged(mode_);
}

void OscilloscopeController::set_timebase_index(int index) {
    if (index < 0 || index >= TIMEBASE_LABELS.size()) return;
    timebase_index_ = index;
    if (sim_device_) {
        auto rate = static_cast<core::SampleRateCode>(index);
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

void OscilloscopeController::set_trigger_channel(int ch) {
    if (ch >= 0 && ch < 8) {
        trigger_channel_ = ch;
        emit triggerConfigChanged();
    }
}

void OscilloscopeController::set_trigger_level(double level) {
    trigger_level_ = level;
    emit triggerConfigChanged();
}

void OscilloscopeController::set_trigger_slope(int slope) {
    trigger_slope_ = slope;
    emit triggerConfigChanged();
}

bool OscilloscopeController::isChannelActive(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].active;
    return false;
}

void OscilloscopeController::setChannelActive(int ch, bool active) {
    if (ch >= 0 && ch < 8 && channels_[ch].active != active) {
        channels_[ch].active = active;
        emit channelConfigChanged(ch);
    }
}

double OscilloscopeController::getChannelVoltDiv(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].volt_div;
    return 1.0;
}

void OscilloscopeController::setChannelVoltDiv(int ch, double voltDiv) {
    if (ch >= 0 && ch < 8 && voltDiv > 0.0) {
        channels_[ch].volt_div = voltDiv;
        emit channelConfigChanged(ch);
    }
}

double OscilloscopeController::getChannelOffset(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].offset_volts;
    return 0.0;
}

void OscilloscopeController::setChannelOffset(int ch, double offset) {
    if (ch >= 0 && ch < 8) {
        channels_[ch].offset_volts = offset;
        emit channelConfigChanged(ch);
    }
}

QColor OscilloscopeController::getChannelColor(int ch) const {
    if (ch >= 0 && ch < 8) return channels_[ch].color;
    return QColor(Qt::white);
}

QString OscilloscopeController::getMeasurement(int ch, const QString& param) const {
    if (ch < 0 || ch >= 8) return "---";
    const auto& s = stats_[ch];
    if (param == "vpp") return QString::number(s.vpp, 'f', 2) + " V";
    if (param == "vmax") return QString::number(s.vmax, 'f', 2) + " V";
    if (param == "vmin") return QString::number(s.vmin, 'f', 2) + " V";
    if (param == "vmean") return QString::number(s.vmean, 'f', 2) + " V";
    if (param == "vrms") return QString::number(s.vrms, 'f', 2) + " V";
    if (param == "freq") return QString::number(s.freq, 'f', 1) + " Hz";
    return "---";
}

bool OscilloscopeController::loadAmrFile(const QString& filePath) {
    std::string path = filePath.toStdString();
    if (!std::filesystem::exists(path)) {
        if (std::filesystem::exists("../" + path)) {
            path = "../" + path;
        } else if (std::filesystem::exists("C:/Users/Hantek1008c/" + path)) {
            path = "C:/Users/Hantek1008c/" + path;
        }
    }

    auto doc = core::AmrParser::parse_file(path);
    if (!doc.has_value()) {
        return false;
    }

    stop();
    auto load_res = sim_device_->load_amr_file(path);
    if (!load_res.has_value()) {
        return false;
    }

    sim_device_->use_synthetic_mode(false);
    sim_device_->set_loop_playback(true);

    mode_ = 1;
    current_amr_file_ = QFileInfo(QString::fromStdString(path)).fileName();
    emit modeChanged(mode_);
    emit currentAmrFileChanged(current_amr_file_);

    for (size_t i = 0; i < 8; ++i) {
        bool active = (i < doc->channel_count);
        channels_[i].active = active;
        emit channelConfigChanged(static_cast<int>(i));
    }

    start();
    return true;
}

bool OscilloscopeController::applyPreset(const QString& presetId) {
    auto p = automotive::PresetDatabase::find_by_id(presetId.toStdString());
    if (!p.has_value()) return false;

    current_preset_name_ = QString::fromStdString(p->name);
    emit currentPresetNameChanged(current_preset_name_);

    if (!p->reference_wfm_path.empty()) {
        return loadAmrFile(QString::fromStdString(p->reference_wfm_path));
    }
    return true;
}

bool OscilloscopeController::exportCsv(const QString& filePath) {
    core::SampleBatch batch;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        batch = latest_batch_;
    }

    if (batch.channels[0].empty()) return false;

    std::ofstream out(filePath.toStdString());
    if (!out) return false;

    out << "SampleIndex";
    for (size_t ch = 0; ch < 8; ++ch) {
        if (batch.is_channel_active(ch)) {
            out << ",CH" << (ch + 1) << "_Volts";
        }
    }
    out << "\n";

    size_t n_points = batch.sample_count(0);
    for (size_t i = 0; i < n_points; ++i) {
        out << i;
        for (size_t ch = 0; ch < 8; ++ch) {
            if (batch.is_channel_active(ch)) {
                out << "," << batch.channels[ch][i];
            }
        }
        out << "\n";
    }
    return true;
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
            list.append(item);
        }
    }
    return list;
}

std::vector<float> OscilloscopeController::get_channel_data_copy(size_t ch) const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    if (ch < 8 && ch < latest_batch_.channels.size()) {
        return latest_batch_.channels[ch];
    }
    return {};
}

double OscilloscopeController::get_sample_rate() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return latest_batch_.sample_rate_hz;
}

void OscilloscopeController::on_timer_tick() {
    core::SampleBatch batch;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        batch = latest_batch_;
    }

    if (batch.channels[0].empty()) return;

    update_channel_measurements(batch);

    if (batch.is_channel_active(0)) {
        analyze_ignition(batch.channels[0], batch.sample_rate_hz);
    }

    emit dataUpdated();
    emit measurementsUpdated();
}

void OscilloscopeController::update_channel_measurements(const core::SampleBatch& batch) {
    for (size_t ch = 0; ch < 8; ++ch) {
        if (!batch.is_channel_active(ch)) continue;
        auto st = batch.calculate_statistics(ch);
        stats_[ch].vpp = st.vpp_volts;
        stats_[ch].vmax = st.max_volts;
        stats_[ch].vmin = st.min_volts;
        stats_[ch].vmean = st.mean_volts;
        stats_[ch].vrms = st.rms_volts;
        stats_[ch].freq = st.estimated_freq_hz;
    }
}

void OscilloscopeController::analyze_ignition(const std::vector<float>& ch1_samples, double sample_rate) {
    std::vector<int16_t> adc_pts;
    adc_pts.reserve(ch1_samples.size());
    for (float val : ch1_samples) {
        adc_pts.push_back(static_cast<int16_t>(val * 100.0f));
    }
    double dt = (sample_rate > 0.0) ? (1.0 / sample_rate) : (1.0 / 200'000.0);
    auto ign_res = automotive::IgnitionAnalyzer::analyze_secondary(adc_pts, dt, 10.0);
    if (ign_res.valid) {
        diagnostic_text_ = QString::fromStdString(ign_res.format_diagnosis(1));
        emit diagnosticTextChanged(diagnostic_text_);
    }
}

} // namespace hantek::presentation
