#pragma once

#include <QMainWindow>
#include <QTimer>
#include <QTableWidget>
#include <QComboBox>
#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <array>
#include <memory>
#include <vector>
#include <mutex>
#include "ui/waveform_view.hpp"
#include "hantek/core/device.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/automotive/preset_database.hpp"

namespace hantek::ui {

/**
 * @brief Janela Principal do Osciloscópio Nativo Hantek 1008C
 * 
 * Reconstrução em C++23 e Qt 6 da interface de controle e visualização,
 * suportando aquisição simulada sintética, replay de arquivos AMR originais
 * e diagnóstico automotivo em tempo real.
 */
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Carrega um arquivo AMR diretamente para visualização e reprodução
    bool load_amr_file(const QString& file_path, bool interactive = false);

    /// Seleciona e aplica um preset automotivo por identificador
    bool apply_automotive_preset(const std::string& preset_id);

    /// Retorna ponteiro para o widget de waveform para testes
    [[nodiscard]] WaveformView* get_waveform_view() const { return waveform_view_; }

public slots:
    void on_timer_tick();

private slots:
    void on_start_clicked();
    void on_stop_clicked();
    void on_single_clicked();
    void on_open_file_clicked();
    void on_export_csv_clicked();
    void on_mode_changed(int index);
    void on_timebase_changed(int index);
    void on_channel_toggled(int channel_idx, bool checked);
    void on_volt_div_changed(int channel_idx, int index);
    void on_automotive_category_changed(int index);
    void on_preset_selected(QListWidgetItem* current, QListWidgetItem* previous);
    void on_load_reference_clicked();

private:
    static constexpr int CHANNEL_COUNT = static_cast<int>(core::SampleBatch::CHANNEL_SLOTS);

    void setup_ui();
    void setup_toolbar();
    void setup_channel_dock();
    void setup_automotive_dock();
    void setup_measurements_dock();
    void update_measurements(const core::SampleBatch& batch);

    // Widgets centrais
    WaveformView* waveform_view_{nullptr};
    QTableWidget* meas_table_{nullptr};
    QListWidget* preset_list_{nullptr};
    QComboBox* category_combo_{nullptr};
    QLabel* diag_label_{nullptr};
    QLabel* status_label_{nullptr};

    // Controles de canais
    std::array<QCheckBox*, CHANNEL_COUNT> ch_enable_boxes_{};
    std::array<QComboBox*, CHANNEL_COUNT> ch_volt_combos_{};

    // Backend e temporizador
    std::unique_ptr<backends::SimulatedDevice> sim_device_;
    QTimer* timer_{nullptr};

    // Buffers compartilhados thread-safe
    mutable std::mutex batch_mutex_;
    core::SampleBatch latest_batch_;

    // Estado da aquisição
    bool is_running_{false};
    std::string current_preset_id_;
    std::string current_amr_path_;
};

} // namespace hantek::ui
