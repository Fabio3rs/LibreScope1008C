#pragma once

#include <QWidget>
#include <QColor>
#include <vector>
#include <array>
#include <span>
#include "hantek/core/types.hpp"

namespace hantek::ui {

/**
 * @brief Widget de visualização osciloscópica de até 8 canais
 * 
 * Implementa renderização acelerada por software via QPainter com:
 * - Grade reticulada padrão de 10x8 divisões
 * - Marcadores de nível de terra por canal (inspirado em HTDisplayDll.dll)
 * - Cores padronizadas para cada canal
 * - Mapeamento de coordenadas Volts -> Pixels
 */
class WaveformView : public QWidget {
    Q_OBJECT

public:
    explicit WaveformView(QWidget* parent = nullptr);
    ~WaveformView() override = default;

    /// Atualiza os dados de um canal específico
    void set_channel_data(size_t channel_idx, std::span<const float> samples);

    /// Ativa ou desativa a exibição de um canal
    void set_channel_visible(size_t channel_idx, bool visible);

    /// Define a sensibilidade vertical (Volts por divisão) de um canal
    void set_channel_volt_div(size_t channel_idx, double volt_div);

    /// Define o deslocamento vertical (offset em Volts) de um canal
    void set_channel_offset(size_t channel_idx, double offset_volts);

    /// Define o nível de disparo para exibição da linha de trigger
    void set_trigger_level(double level_volts, bool visible = true);

    /// Retorna a cor padrão associada a um canal (0 a 7)
    [[nodiscard]] static QColor get_channel_color(size_t channel_idx);

    /// Limpa todos os dados de exibição
    void clear_all();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void draw_grid(QPainter& painter);
    void draw_ground_markers(QPainter& painter);
    void draw_waveforms(QPainter& painter);
    void draw_trigger_line(QPainter& painter);

    struct ChannelVisual {
        std::vector<float> samples;
        bool visible{true};
        double volt_div{1.0};       // Volts por divisão
        double offset_volts{0.0};    // Deslocamento vertical
        QColor color;
    };

    std::array<ChannelVisual, 8> channels_;
    double trigger_level_{0.0};
    bool show_trigger_line_{false};

    // 8 divisões verticais, 10 horizontais
    static constexpr int kVerticalDivs = 8;
    static constexpr int kHorizontalDivs = 10;
};

} // namespace hantek::ui
