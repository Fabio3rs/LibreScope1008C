#include "ui/main_window.hpp"
#include <QToolBar>
#include <QDockWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QPushButton>
#include <QHeaderView>
#include <QFileDialog>
#include <QMessageBox>
#include <QStatusBar>
#include <fstream>
#include "hantek/core/amr_parser.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"

namespace hantek::ui {

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle("Hantek 1008C - Linux Native C++23 / Qt 6 Oscilloscope");
    resize(1200, 750);

    // Inicializa backend simulado por padrão (sinais matemáticos sintéticos)
    sim_device_ = std::make_unique<backends::SimulatedDevice>();
    (void)sim_device_->open();

    // Registra o callback para receber amostras da thread de aquisição
    sim_device_->set_data_callback([this](const core::SampleBatch& batch) {
        std::lock_guard<std::mutex> lock(batch_mutex_);
        latest_batch_ = batch;
    });

    setup_ui();

    // Temporizador de atualização da tela a ~30 FPS
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &MainWindow::on_timer_tick);

    // Inicia aquisição simulada por padrão
    on_start_clicked();
}

MainWindow::~MainWindow() {
    if (sim_device_ && sim_device_->is_acquiring()) {
        (void)sim_device_->stop_acquisition();
    }
}

void MainWindow::setup_ui() {
    // Área central: Osciloscópio
    waveform_view_ = new WaveformView(this);
    setCentralWidget(waveform_view_);

    setup_toolbar();
    setup_channel_dock();
    setup_automotive_dock();
    setup_measurements_dock();

    // Barra de status inferior
    status_label_ = new QLabel("Pronto | Modo: Simulado Sintético | Taxa: 200 kSa/s", this);
    statusBar()->addWidget(status_label_);
}

void MainWindow::setup_toolbar() {
    auto* toolbar = addToolBar("Controles Principais");
    toolbar->setMovable(false);

    // Seletor de Modo
    auto* mode_combo = new QComboBox(this);
    mode_combo->addItem("Modo: Simulado (Sintético)");
    mode_combo->addItem("Modo: Replay (Arquivo AMR)");
    mode_combo->addItem("Modo: Hardware USB (Real)");
    connect(mode_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_mode_changed);
    toolbar->addWidget(mode_combo);

    toolbar->addSeparator();

    // Botões de Aquisição
    auto* start_btn = new QPushButton("Iniciar (Run)", this);
    connect(start_btn, &QPushButton::clicked, this, &MainWindow::on_start_clicked);
    toolbar->addWidget(start_btn);

    auto* stop_btn = new QPushButton("Pausar (Stop)", this);
    connect(stop_btn, &QPushButton::clicked, this, &MainWindow::on_stop_clicked);
    toolbar->addWidget(stop_btn);

    auto* single_btn = new QPushButton("Single", this);
    connect(single_btn, &QPushButton::clicked, this, &MainWindow::on_single_clicked);
    toolbar->addWidget(single_btn);

    toolbar->addSeparator();

    // Base de tempo
    toolbar->addWidget(new QLabel(" Base de Tempo: ", this));
    auto* tb_combo = new QComboBox(this);
    tb_combo->addItem("2.4 MSa/s");
    tb_combo->addItem("800 kSa/s");
    tb_combo->addItem("400 kSa/s");
    tb_combo->addItem("200 kSa/s");
    tb_combo->addItem("80 kSa/s");
    tb_combo->addItem("40 kSa/s");
    tb_combo->addItem("20 kSa/s");
    tb_combo->addItem("8 kSa/s");
    tb_combo->addItem("4 kSa/s");
    tb_combo->addItem("2 kSa/s");
    tb_combo->setCurrentIndex(3); // 200 kSa/s
    connect(tb_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_timebase_changed);
    toolbar->addWidget(tb_combo);

    toolbar->addSeparator();

    // Arquivos
    auto* open_btn = new QPushButton("Abrir AMR...", this);
    connect(open_btn, &QPushButton::clicked, this, &MainWindow::on_open_file_clicked);
    toolbar->addWidget(open_btn);

    auto* export_btn = new QPushButton("Exportar CSV...", this);
    connect(export_btn, &QPushButton::clicked, this, &MainWindow::on_export_csv_clicked);
    toolbar->addWidget(export_btn);
}

void MainWindow::setup_channel_dock() {
    auto* dock = new QDockWidget("Canais Analógicos (CH1 - CH8)", this);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* widget = new QWidget(dock);
    auto* grid = new QGridLayout(widget);

    grid->addWidget(new QLabel("Canal"), 0, 0);
    grid->addWidget(new QLabel("Escala V/div"), 0, 1);

    for (int i = 0; i < 8; ++i) {
        auto* cb = new QCheckBox(QString("CH%1").arg(i + 1), widget);
        cb->setChecked(i < 4);
        QColor ch_color = WaveformView::get_channel_color(i);
        cb->setStyleSheet(QString("QCheckBox { color: %1; font-weight: bold; }").arg(ch_color.name()));
        connect(cb, &QCheckBox::toggled, this, [this, i](bool checked) {
            on_channel_toggled(i, checked);
        });
        ch_enable_boxes_[i] = cb;
        grid->addWidget(cb, i + 1, 0);

        auto* combo = new QComboBox(widget);
        combo->addItem("100 mV/div");
        combo->addItem("500 mV/div");
        combo->addItem("1.0 V/div");
        combo->addItem("2.0 V/div");
        combo->addItem("5.0 V/div");
        combo->setCurrentIndex(2); // 1.0 V/div
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this, i](int index) {
            on_volt_div_changed(i, index);
        });
        ch_volt_combos_[i] = combo;
        grid->addWidget(combo, i + 1, 1);
    }

    grid->setRowStretch(9, 1);
    dock->setWidget(widget);
    addDockWidget(Qt::LeftDockWidgetArea, dock);
}

void MainWindow::setup_automotive_dock() {
    auto* dock = new QDockWidget("Diagnóstico Automotivo", this);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* widget = new QWidget(dock);
    auto* layout = new QVBoxLayout(widget);

    layout->addWidget(new QLabel("Categoria Automotiva:", widget));
    category_combo_ = new QComboBox(widget);
    category_combo_->addItem("Todas as Categorias");
    category_combo_->addItem("Ignição (Primária & Secundária)");
    category_combo_->addItem("Atuadores e Injetores");
    category_combo_->addItem("Sensores do Motor");
    category_combo_->addItem("Redes de Comunicação (CAN/LIN)");
    category_combo_->addItem("Carga e Partida");
    connect(category_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_automotive_category_changed);
    layout->addWidget(category_combo_);

    layout->addWidget(new QLabel("Formas de Onda & Presets:", widget));
    preset_list_ = new QListWidget(widget);
    connect(preset_list_, &QListWidget::currentItemChanged,
            this, &MainWindow::on_preset_selected);
    layout->addWidget(preset_list_);

    auto* load_ref_btn = new QPushButton("Carregar Referência Original (.amr)", widget);
    connect(load_ref_btn, &QPushButton::clicked, this, &MainWindow::on_load_reference_clicked);
    layout->addWidget(load_ref_btn);

    // Painel de diagnóstico em tempo real
    diag_label_ = new QLabel("Diagnóstico: Aguardando sinal...", widget);
    diag_label_->setWordWrap(true);
    diag_label_->setStyleSheet("QLabel { background-color: #1A222D; color: #64B5F6; padding: 6px; border: 1px solid #37475A; font-family: monospace; }");
    layout->addWidget(diag_label_);

    // Popula a lista de presets automotivos
    on_automotive_category_changed(0);

    dock->setWidget(widget);
    addDockWidget(Qt::RightDockWidgetArea, dock);
}

void MainWindow::setup_measurements_dock() {
    auto* dock = new QDockWidget("Medições Automáticas (MeasDll.dll)", this);
    dock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);

    meas_table_ = new QTableWidget(8, 7, this);
    meas_table_->setHorizontalHeaderItem(0, new QTableWidgetItem("Canal"));
    meas_table_->setHorizontalHeaderItem(1, new QTableWidgetItem("Vpp (V)"));
    meas_table_->setHorizontalHeaderItem(2, new QTableWidgetItem("Vmax (V)"));
    meas_table_->setHorizontalHeaderItem(3, new QTableWidgetItem("Vmin (V)"));
    meas_table_->setHorizontalHeaderItem(4, new QTableWidgetItem("Vmean (V)"));
    meas_table_->setHorizontalHeaderItem(5, new QTableWidgetItem("Vrms (V)"));
    meas_table_->setHorizontalHeaderItem(6, new QTableWidgetItem("Freq (Hz)"));
    meas_table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    meas_table_->verticalHeader()->setVisible(false);
    meas_table_->setFixedHeight(180);

    for (int i = 0; i < 8; ++i) {
        auto* item = new QTableWidgetItem(QString("CH%1").arg(i + 1));
        item->setForeground(WaveformView::get_channel_color(i));
        meas_table_->setItem(i, 0, item);
        for (int col = 1; col < 7; ++col) {
            meas_table_->setItem(i, col, new QTableWidgetItem("---"));
        }
    }

    dock->setWidget(meas_table_);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
}

void MainWindow::on_start_clicked() {
    if (!sim_device_) {
        return;
    }
    if (!sim_device_->is_acquiring()) {
        (void)sim_device_->start_acquisition(core::AcquisitionMode::Triggered);
    }
    is_running_ = true;
    timer_->start(33); // ~30 FPS
    status_label_->setText("Status: Aquisição em Execução...");
}

void MainWindow::on_stop_clicked() {
    if (sim_device_ && sim_device_->is_acquiring()) {
        (void)sim_device_->stop_acquisition();
    }
    is_running_ = false;
    timer_->stop();
    status_label_->setText("Status: Pausado");
}

void MainWindow::on_single_clicked() {
    on_start_clicked();
    // Para após 1 ciclo
    QTimer::singleShot(150, this, [this]() {
        on_stop_clicked();
    });
}

void MainWindow::on_open_file_clicked() {
    QString path = QFileDialog::getOpenFileName(
        this,
        "Abrir Captura AMR Automotiva",
        "Hantek1008C/Auto/wfm",
        "Arquivos Hantek AMR (*.amr);;Todos os Arquivos (*.*)"
    );
    if (!path.isEmpty()) {
        load_amr_file(path, true);
    }
}

bool MainWindow::load_amr_file(const QString& file_path, bool interactive) {
    std::string std_path = file_path.toStdString();
    if (!std::filesystem::exists(std_path)) {
        if (std::filesystem::exists("../" + std_path)) {
            std_path = "../" + std_path;
        } else if (std::filesystem::exists("C:/Users/Hantek1008c/" + std_path)) {
            std_path = "C:/Users/Hantek1008c/" + std_path;
        }
    }
    auto doc = core::AmrParser::parse_file(std_path);
    if (!doc.has_value()) {
        if (interactive) {
            QMessageBox::warning(this, "Erro de Leitura", "Falha ao decodificar arquivo AMR!");
        } else {
            qWarning("MainWindow: Falha ao decodificar arquivo AMR: %s", std_path.c_str());
        }
        return false;
    }

    current_amr_path_ = std_path;
    on_stop_clicked();

    // Carrega o arquivo no simulador em modo replay
    auto load_res = sim_device_->load_amr_file(std_path);
    if (!load_res.has_value()) {
        if (interactive) {
            QMessageBox::warning(this, "Erro", "Não foi possível carregar o arquivo AMR no simulador!");
        } else {
            qWarning("MainWindow: Não foi possível carregar o arquivo AMR no simulador: %s", std_path.c_str());
        }
        return false;
    }

    sim_device_->use_synthetic_mode(false);
    sim_device_->set_loop_playback(true);

    // Ajusta canais ativos no GUI
    for (size_t i = 0; i < 8; ++i) {
        bool active = (i < doc->channel_count);
        ch_enable_boxes_[i]->setChecked(active);
        waveform_view_->set_channel_visible(i, active);
    }

    on_start_clicked();
    status_label_->setText(QString("Replay AMR: %1 (%2 canais, %3 pontos)")
        .arg(QFileInfo(file_path).fileName())
        .arg(doc->channel_count)
        .arg(doc->points_per_channel));
    return true;
}

void MainWindow::on_export_csv_clicked() {
    QString path = QFileDialog::getSaveFileName(
        this,
        "Exportar Dados para CSV",
        "captura_hantek.csv",
        "Arquivos CSV (*.csv);;Todos os Arquivos (*.*)"
    );
    if (path.isEmpty()) {
        return;
    }

    core::SampleBatch batch;
    {
        std::lock_guard<std::mutex> lock(batch_mutex_);
        batch = latest_batch_;
    }

    const auto n_points = batch.max_voltage_sample_count();
    if (n_points == 0) {
        QMessageBox::warning(this, "Exportação", "Nenhum dado capturado disponível para exportação!");
        return;
    }

    std::ofstream out(path.toStdString());
    if (!out) {
        QMessageBox::warning(this, "Erro", "Não foi possível criar o arquivo de saída!");
        return;
    }

    out << "SampleIndex";
    for (size_t ch = 0; ch < 8; ++ch) {
        if (batch.has_voltage_samples(ch)) {
            out << ",CH" << (ch + 1) << "_Volts";
        }
    }
    out << "\n";

    for (size_t i = 0; i < n_points; ++i) {
        out << i;
        for (size_t ch = 0; ch < 8; ++ch) {
            if (batch.has_voltage_samples(ch)) {
                out << ",";
                if (i < batch.channels[ch].size()) {
                    out << batch.channels[ch][i];
                }
            }
        }
        out << "\n";
    }

    QMessageBox::information(this, "Sucesso", QString("Exportadas %1 amostras para CSV!").arg(n_points));
}

void MainWindow::on_mode_changed(int index) {
    on_stop_clicked();
    if (index == 0) {
        sim_device_->use_synthetic_mode(true);
        on_start_clicked();
        status_label_->setText("Modo: Simulado (Sintético) ativado");
    } else if (index == 1) {
        on_open_file_clicked();
    } else if (index == 2) {
        status_label_->setText("Modo USB: Conecte o hardware real Hantek 1008C");
    }
}

void MainWindow::on_timebase_changed(int index) {
    if (sim_device_) {
        auto rate = static_cast<core::SampleRateCode>(index);
        (void)sim_device_->configure_sample_rate(rate);
    }
}

void MainWindow::on_channel_toggled(int channel_idx, bool checked) {
    waveform_view_->set_channel_visible(channel_idx, checked);
}

void MainWindow::on_volt_div_changed(int channel_idx, int index) {
    static const double divs[] = {0.1, 0.5, 1.0, 2.0, 5.0};
    if (index >= 0 && index < 5) {
        waveform_view_->set_channel_volt_div(channel_idx, divs[index]);
    }
}

void MainWindow::on_automotive_category_changed(int index) {
    preset_list_->clear();
    const auto& presets = automotive::PresetDatabase::get_all_presets();

    for (const auto& p : presets) {
        bool match = (index == 0);
        if (index == 1 &&
            p.category == automotive::DiagnosticCategory::Ignition) {
            match = true;
        }
        if (index == 2 &&
            p.category == automotive::DiagnosticCategory::Actuators) {
            match = true;
        }
        if (index == 3 &&
            p.category == automotive::DiagnosticCategory::Sensors) {
            match = true;
        }
        if (index == 4 &&
            p.category == automotive::DiagnosticCategory::CommunicationBus) {
            match = true;
        }
        if (index == 5 &&
            p.category == automotive::DiagnosticCategory::ChargingStarting) {
            match = true;
        }

        if (match) {
            auto* item = new QListWidgetItem(QString::fromStdString(p.name), preset_list_);
            item->setData(Qt::UserRole, QString::fromStdString(p.id));
        }
    }
}

void MainWindow::on_preset_selected(QListWidgetItem* current, QListWidgetItem* /*previous*/) {
    if (!current) {
        return;
    }
    current_preset_id_ = current->data(Qt::UserRole).toString().toStdString();
}

bool MainWindow::apply_automotive_preset(const std::string& preset_id) {
    auto p = automotive::PresetDatabase::find_by_id(preset_id);
    if (!p.has_value()) {
        return false;
    }

    current_preset_id_ = preset_id;
    if (!p->reference_wfm_path.empty()) {
        return load_amr_file(QString::fromStdString(p->reference_wfm_path));
    }
    return true;
}

void MainWindow::on_load_reference_clicked() {
    if (current_preset_id_.empty()) {
        QMessageBox::information(this, "Seleção", "Selecione um preset na lista primeiro!");
        return;
    }
    apply_automotive_preset(current_preset_id_);
}

void MainWindow::on_timer_tick() {
    core::SampleBatch batch;
    {
        std::lock_guard<std::mutex> lock(batch_mutex_);
        batch = latest_batch_;
    }

    if (batch.empty()) {
        return;
    }

    // Atualiza waveforms no visualizador gráfico
    for (size_t ch = 0; ch < 8; ++ch) {
        waveform_view_->set_channel_data(ch, batch.channels[ch]);
        // Se for canal de ignição, executa o algoritmo de ignição secundária (MeasDll.dll)
        if (ch == 0 && batch.has_voltage_samples(ch)) {
            std::vector<int16_t> adc_pts;
            adc_pts.reserve(batch.channels[0].size());
            for (float val : batch.channels[0]) {
                adc_pts.push_back(static_cast<int16_t>(val * 100.0F));
            }
            double dt = (batch.sample_rate_hz > 0.0) ? (1.0 / batch.sample_rate_hz) : (1.0 / 100'000.0);
            auto ign_res = automotive::IgnitionAnalyzer::analyze_secondary(adc_pts, dt, 10.0);
            if (ign_res.valid) {
                diag_label_->setText(QString::fromStdString(ign_res.format_diagnosis(1)));
            }
        }
    }

    update_measurements(batch);
}

void MainWindow::update_measurements(const core::SampleBatch& batch) {
    for (size_t ch = 0; ch < 8; ++ch) {
        const auto stats = batch.calculate_statistics(ch);
        if (!stats.valid) {
            for (int col = 1; col < meas_table_->columnCount(); ++col) {
                meas_table_->item(ch, col)->setText("---");
            }
            continue;
        }

        meas_table_->setItem(ch, 1, new QTableWidgetItem(QString::number(stats.vpp_volts, 'f', 2)));
        meas_table_->setItem(ch, 2, new QTableWidgetItem(QString::number(stats.max_volts, 'f', 2)));
        meas_table_->setItem(ch, 3, new QTableWidgetItem(QString::number(stats.min_volts, 'f', 2)));
        meas_table_->setItem(ch, 4, new QTableWidgetItem(QString::number(stats.mean_volts, 'f', 2)));
        meas_table_->setItem(ch, 5, new QTableWidgetItem(QString::number(stats.rms_volts, 'f', 2)));
        meas_table_->setItem(ch, 6, new QTableWidgetItem(QString::number(stats.estimated_freq_hz, 'f', 1)));
    }
}

} // namespace hantek::ui
