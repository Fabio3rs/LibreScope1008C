#include "ui/waveform_view.hpp"
#include "hantek/presentation/waveform_grid.hpp"
#include <QPainter>
#include <QPaintEvent>
#include <QPolygonF>
#include <cmath>
#include <algorithm>

namespace hantek::ui {

namespace {

constexpr int SIDE_MARKER_HALF_HEIGHT_PX = 5;
constexpr int SIDE_MARKER_BODY_WIDTH_PX = 8;
constexpr int SIDE_MARKER_TIP_DEPTH_PX = 12;

} // namespace

using presentation::WAVEFORM_HORIZONTAL_DIVISIONS;
using presentation::WAVEFORM_VERTICAL_DIVISIONS;
using presentation::WAVEFORM_CENTER_FRACTION;

QColor WaveformView::get_channel_color(size_t channel_idx) {
    static const std::array<QColor, core::SampleBatch::CHANNEL_SLOTS> colors = {
        QColor(0xFF, 0xE6, 0x00), // CH1: Amarelo
        QColor(0x00, 0xE5, 0xFF), // CH2: Ciano
        QColor(0xFF, 0x00, 0x7F), // CH3: Magenta
        QColor(0x00, 0xE6, 0x76), // CH4: Verde
        QColor(0xFF, 0x91, 0x00), // CH5: Laranja
        QColor(0x29, 0x79, 0xFF), // CH6: Azul Elétrico
        QColor(0xD5, 0x00, 0xF9), // CH7: Violeta
        QColor(0xEC, 0xEF, 0xF1)  // CH8: Prata / Branco
    };
    return colors[channel_idx % colors.size()];
}

WaveformView::WaveformView(QWidget* parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    constexpr int MINIMUM_VIEW_WIDTH_PX = 400;
    constexpr int MINIMUM_VIEW_HEIGHT_PX = 250;
    setMinimumSize(MINIMUM_VIEW_WIDTH_PX, MINIMUM_VIEW_HEIGHT_PX);

    for (size_t i = 0; i < channels_.size(); ++i) {
        channels_[i].color = get_channel_color(i);
        channels_[i].volt_div = 1.0;
        channels_[i].offset_volts = 0.0;
        channels_[i].visible = (i < 4); // Primeiros 4 canais ativos por padrão
    }
}

void WaveformView::set_channel_data(size_t channel_idx, std::span<const float> samples) {
    if (channel_idx >= channels_.size()) {
        return;
    }
    channels_[channel_idx].samples.assign(samples.begin(), samples.end());
    update();
}

void WaveformView::set_channel_visible(size_t channel_idx, bool visible) {
    if (channel_idx >= channels_.size()) {
        return;
    }
    channels_[channel_idx].visible = visible;
    update();
}

void WaveformView::set_channel_volt_div(size_t channel_idx, double volt_div) {
    if (channel_idx >= channels_.size() || volt_div <= 0.0) {
        return;
    }
    channels_[channel_idx].volt_div = volt_div;
    update();
}

void WaveformView::set_channel_offset(size_t channel_idx, double offset_volts) {
    if (channel_idx >= channels_.size()) {
        return;
    }
    channels_[channel_idx].offset_volts = offset_volts;
    update();
}

void WaveformView::set_trigger_level(double level_volts, bool visible) {
    trigger_level_ = level_volts;
    show_trigger_line_ = visible;
    update();
}

void WaveformView::clear_all() {
    for (auto& ch : channels_) {
        ch.samples.clear();
    }
    update();
}

void WaveformView::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // Fundo escuro padrão de osciloscópio
    painter.fillRect(rect(), QColor(0x0E, 0x12, 0x17));

    draw_grid(painter);
    draw_waveforms(painter);
    draw_ground_markers(painter);
    if (show_trigger_line_) {
        draw_trigger_line(painter);
    }
}

void WaveformView::draw_grid(QPainter& painter) {
    const int w = width();
    const int h = height();
    const double dx = static_cast<double>(w) / WAVEFORM_HORIZONTAL_DIVISIONS;
    const double dy = static_cast<double>(h) / WAVEFORM_VERTICAL_DIVISIONS;

    // Linhas secundárias da grade
    painter.setPen(QPen(QColor(0x1E, 0x27, 0x33), 1, Qt::DotLine));
    for (int i = 1; i < WAVEFORM_HORIZONTAL_DIVISIONS; ++i) {
        int x = static_cast<int>(i * dx);
        painter.drawLine(x, 0, x, h);
    }
    for (int j = 1; j < WAVEFORM_VERTICAL_DIVISIONS; ++j) {
        int y = static_cast<int>(j * dy);
        painter.drawLine(0, y, w, y);
    }

    // Eixos centrais com marcações de subdivisão
    painter.setPen(QPen(QColor(0x37, 0x47, 0x5A), 1, Qt::SolidLine));
    int mid_x = w / 2;
    int mid_y = h / 2;
    painter.drawLine(mid_x, 0, mid_x, h);
    painter.drawLine(0, mid_y, w, mid_y);

    // Marcações (ticks) nos eixos principais
    painter.setPen(QPen(QColor(0x54, 0x6E, 0x7A), 1));
    constexpr int TICK_INTERVALS_PER_DIVISION = 5;
    for (int i = 0; i <= WAVEFORM_HORIZONTAL_DIVISIONS * TICK_INTERVALS_PER_DIVISION; ++i) {
        int x = static_cast<int>(i * (dx / static_cast<double>(TICK_INTERVALS_PER_DIVISION)));
        painter.drawLine(x, mid_y - 2, x, mid_y + 2);
    }
    for (int j = 0; j <= WAVEFORM_VERTICAL_DIVISIONS * TICK_INTERVALS_PER_DIVISION; ++j) {
        int y = static_cast<int>(j * (dy / static_cast<double>(TICK_INTERVALS_PER_DIVISION)));
        painter.drawLine(mid_x - 2, y, mid_x + 2, y);
    }

    // Borda externa
    painter.setPen(QPen(QColor(0x45, 0x5A, 0x64), 1));
    painter.drawRect(0, 0, w - 1, h - 1);
}

void WaveformView::draw_ground_markers(QPainter& painter) {
    const int h = height();
    const double dy = static_cast<double>(h) / WAVEFORM_VERTICAL_DIVISIONS;
    const double center_y = h * WAVEFORM_CENTER_FRACTION;
    constexpr int CHANNEL_MARKER_FONT_POINTS = 6;

    for (size_t ch = 0; ch < channels_.size(); ++ch) {
        if (!channels_[ch].visible) {
            continue;
        }

        double volt_div = channels_[ch].volt_div;
        double offset = channels_[ch].offset_volts;
        double y = center_y - (offset / volt_div) * dy;

        // Desenha marcador tipo pentágono na borda esquerda
        QPolygonF pentagon;
        pentagon << QPointF(0, y - SIDE_MARKER_HALF_HEIGHT_PX)
                 << QPointF(SIDE_MARKER_BODY_WIDTH_PX, y - SIDE_MARKER_HALF_HEIGHT_PX)
                 << QPointF(SIDE_MARKER_TIP_DEPTH_PX, y)
                 << QPointF(SIDE_MARKER_BODY_WIDTH_PX, y + SIDE_MARKER_HALF_HEIGHT_PX)
                 << QPointF(0, y + SIDE_MARKER_HALF_HEIGHT_PX);

        painter.setBrush(channels_[ch].color);
        painter.setPen(Qt::NoPen);
        painter.drawPolygon(pentagon);

        // Identificador numérico do canal
        painter.setPen(QColor(0x00, 0x00, 0x00));
        painter.setFont(QFont("Arial", CHANNEL_MARKER_FONT_POINTS, QFont::Bold));
        painter.drawText(QRectF(1, y - SIDE_MARKER_HALF_HEIGHT_PX,
                                SIDE_MARKER_BODY_WIDTH_PX, SIDE_MARKER_HALF_HEIGHT_PX * 2),
                         Qt::AlignCenter, QString::number(ch + 1));
    }
}

void WaveformView::draw_waveforms(QPainter& painter) {
    const int w = width();
    if (w <= 0) {
        return;
    }
    const auto pixel_width = static_cast<size_t>(w);
    const int h = height();
    const double dy_per_div = static_cast<double>(h) / WAVEFORM_VERTICAL_DIVISIONS;
    const double center_y = h * WAVEFORM_CENTER_FRACTION;

    constexpr double TRACE_CLIPPING_MARGIN_PX = 20.0;
    constexpr double TRACE_WIDTH_PX = 1.5;
    for (size_t ch = 0; ch < channels_.size(); ++ch) {
        const auto& c = channels_[ch];
        if (!c.visible || c.samples.empty()) {
            continue;
        }

        const size_t count = c.samples.size();
        if (count < 2) {
            continue;
        }

        const double volt_div = (c.volt_div > 0.0) ? c.volt_div : 1.0;
        const double offset = c.offset_volts;

        // Decimação visual adaptativa: se houver mais amostras que pixels de largura,
        // plota com passo regular para manter alta performance a 60 FPS
        const size_t step = count > pixel_width * 2 ? count / pixel_width : 1;

        QPolygonF poly;
        poly.reserve(static_cast<int>(count / step) + 2);

        for (size_t i = 0; i < count; i += step) {
            double x = (static_cast<double>(i) / static_cast<double>(count - 1)) * w;
            double v = static_cast<double>(c.samples[i]);
            double y = center_y - ((v - offset) / volt_div) * dy_per_div;

            // Restringe aos limites visíveis da janela com margem
            if (y < -TRACE_CLIPPING_MARGIN_PX) {
                y = -TRACE_CLIPPING_MARGIN_PX;
            }
            if (y > h + TRACE_CLIPPING_MARGIN_PX) {
                y = h + TRACE_CLIPPING_MARGIN_PX;
            }

            poly.append(QPointF(x, y));
        }

        painter.setPen(QPen(c.color, TRACE_WIDTH_PX));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolyline(poly);
    }
}

void WaveformView::draw_trigger_line(QPainter& painter) {
    const int w = width();
    const int h = height();
    const double dy_per_div = static_cast<double>(h) / WAVEFORM_VERTICAL_DIVISIONS;
    const double center_y = h * WAVEFORM_CENTER_FRACTION;

    // Assume canal 1 como referência padrão para a escala de trigger
    double volt_div = channels_[0].volt_div;
    double y = center_y - (trigger_level_ / volt_div) * dy_per_div;

    constexpr QColor TRIGGER_COLOR{0xFF, 0x57, 0x22};
    painter.setPen(QPen(TRIGGER_COLOR, 1, Qt::DashLine));
    painter.drawLine(0, static_cast<int>(y), w, static_cast<int>(y));

    // Marcador 'T' na lateral direita
    painter.setBrush(TRIGGER_COLOR);
    painter.setPen(Qt::NoPen);
    QPolygonF t_marker;
    t_marker << QPointF(w, y - SIDE_MARKER_HALF_HEIGHT_PX)
             << QPointF(w - SIDE_MARKER_BODY_WIDTH_PX, y - SIDE_MARKER_HALF_HEIGHT_PX)
             << QPointF(w - SIDE_MARKER_TIP_DEPTH_PX, y)
             << QPointF(w - SIDE_MARKER_BODY_WIDTH_PX, y + SIDE_MARKER_HALF_HEIGHT_PX)
             << QPointF(w, y + SIDE_MARKER_HALF_HEIGHT_PX);
    painter.drawPolygon(t_marker);
}

} // namespace hantek::ui
