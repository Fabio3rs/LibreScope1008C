#include "qml/waveform_scenegraph_item.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/presentation/waveform_grid.hpp"
#include <QPainter>
#include <QQuickWindow>
#include <QSGRenderNode>
#include <algorithm>
#include <cmath>

namespace hantek::qml {

using presentation::WAVEFORM_HORIZONTAL_DIVISIONS;
using presentation::WAVEFORM_VERTICAL_DIVISIONS;
using presentation::WAVEFORM_CENTER_FRACTION;

namespace {

constexpr int GRID_NODE_INDEX = 0;
constexpr int TRIGGER_NODE_INDEX = GRID_NODE_INDEX + 1;
constexpr int GROUND_MARKERS_NODE_INDEX = TRIGGER_NODE_INDEX + 1;
constexpr int FIRST_CHANNEL_NODE_INDEX = GROUND_MARKERS_NODE_INDEX + 1;
constexpr int CHANNEL_NODE_COUNT = static_cast<int>(core::SampleBatch::CHANNEL_SLOTS);
constexpr int REFERENCE_NODE_INDEX = FIRST_CHANNEL_NODE_INDEX + CHANNEL_NODE_COUNT;
constexpr int MATH_NODE_INDEX = REFERENCE_NODE_INDEX + 1;
constexpr int XY_NODE_INDEX = MATH_NODE_INDEX + 1;
constexpr float TRACE_WIDTH_PX = 1.5F;
constexpr float GEOMETRY_CENTER_FRACTION = static_cast<float>(WAVEFORM_CENTER_FRACTION);
constexpr QColor DEFAULT_GRID_COLOR{0x38, 0x48, 0x60};

class SoftwareWaveformNode final : public QSGRenderNode {
public:
    explicit SoftwareWaveformNode(QQuickWindow* window) : window_(window) {}
    QSGNode layers;
    QRectF bounds;
    QRectF rect() const override { return bounds; }
    RenderingFlags flags() const override { return BoundedRectRendering; }
    void render(const RenderState* state) override {
        auto* painter = static_cast<QPainter*>(window_->rendererInterface()->getResource(
            window_, QSGRendererInterface::PainterResource));
        if (!painter) {
            return;
        }
        if (const auto *clip = state->clipRegion()) {
            painter->setClipRegion(*clip, Qt::IntersectClip);
        }
        painter->setTransform(matrix()->toTransform(), true);
        painter->setClipRect(bounds, Qt::IntersectClip);
        painter->setOpacity(inheritedOpacity());
        for (auto* layer = layers.firstChild(); layer; layer = layer->nextSibling()) {
            auto* node = static_cast<QSGGeometryNode*>(layer);
            const auto* geometry = node->geometry();
            if (!geometry || geometry->vertexCount() < 2) {
                continue;
            }
            const auto color = static_cast<QSGFlatColorMaterial*>(node->material())->color();
            const auto* vertices = geometry->vertexDataAsPoint2D();
            if (geometry->drawingMode() == QSGGeometry::DrawLines) {
                painter->setPen(QPen(color, geometry->lineWidth()));
                for (int i = 1; i < geometry->vertexCount(); i += 2) {
                    painter->drawLine(
                        QPointF(vertices[i - 1].x, vertices[i - 1].y),
                        QPointF(vertices[i].x, vertices[i].y));
                }
            } else {
                // A cosmetic trace uses the raster engine's single-pixel line path.
                painter->setPen(QPen(color, 0));
                points_.resize(geometry->vertexCount());
                for (int i = 0; i < geometry->vertexCount(); ++i) {
                    points_[i] = QPointF(vertices[i].x, vertices[i].y);
                }
                painter->drawPolyline(points_.constData(), points_.size());
            }
        }
    }
private:
    QQuickWindow* window_;
    QPolygonF points_;
};

/// Reutiliza instâncias existentes de QSGGeometry no nó para evitar alocações de heap por frame a 60 FPS
QSGGeometry* ensure_geometry(QSGGeometryNode* node, int vertex_count, unsigned int draw_mode, float line_width) {
    auto* geom = node->geometry();
    if (!geom) {
        geom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), vertex_count);
        node->setGeometry(geom);
    } else if (geom->vertexCount() != vertex_count) {
        geom->allocate(vertex_count);
    }
    geom->setDrawingMode(draw_mode);
    geom->setLineWidth(line_width);
    return geom;
}
} // namespace

WaveformSceneGraphItem::WaveformSceneGraphItem(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
}

void WaveformSceneGraphItem::set_controller(presentation::OscilloscopeController* ctrl) {
    if (controller_ != ctrl) {
        if (controller_) {
            disconnect(controller_, nullptr, this, nullptr);
        }
        controller_ = ctrl;
        if (controller_) {
            connect(controller_, &presentation::OscilloscopeController::dataUpdated,
                    this, &QQuickItem::update);
            connect(controller_, &presentation::OscilloscopeController::channelConfigChanged,
                    this, &QQuickItem::update);
            connect(controller_, &presentation::OscilloscopeController::triggerConfigChanged,
                    this, &QQuickItem::update);
            connect(&controller_->reference(), &presentation::ReferenceChannel::changed,
                    this, &QQuickItem::update);
            connect(&controller_->math(), &hantek::presentation::MathEngine::resultUpdated,
                    this, &QQuickItem::update);
            connect(&controller_->xy(), &hantek::presentation::XyEngine::dataUpdated,
                    this, &QQuickItem::update);
            connect(&controller_->preferences(), &presentation::InterfacePreferences::changed,
                    this, &QQuickItem::update);
        }
        emit controllerChanged();
        update();
    }
}

void WaveformSceneGraphItem::set_zoom(double z) {
    zoomAt(z, WAVEFORM_CENTER_FRACTION);
}

void WaveformSceneGraphItem::zoomAt(double z, double center_x_norm) {
    constexpr double MIN_VIEW_ZOOM = 0.1;
    constexpr double MAX_VIEW_ZOOM = 50.0;
    constexpr double MIN_ZOOM_CHANGE = 0.001;
    z = std::clamp(z, MIN_VIEW_ZOOM, MAX_VIEW_ZOOM);
    center_x_norm = std::clamp(center_x_norm, 0.0, 1.0);
    if (std::abs(zoom_ - z) > MIN_ZOOM_CHANGE) {
        const double old_zoom = zoom_;
        const double old_pan = pan_;
        const double new_pan = (old_pan - WAVEFORM_CENTER_FRACTION + center_x_norm) * (z / old_zoom) +
            WAVEFORM_CENTER_FRACTION - center_x_norm;
        zoom_ = z;
        set_pan(new_pan);
        emit zoomChanged();
        update();
    }
}

void WaveformSceneGraphItem::set_pan(double p) {
    if (!std::isfinite(p)) {
        return;
    }
    const double limit = std::abs(zoom_ - 1.0) * 0.5;
    p = std::clamp(p, -limit, limit);
    if (pan_ != p) {
        pan_ = p;
        emit panChanged();
        update();
    }
}

void WaveformSceneGraphItem::set_show_grid(bool show) {
    if (show_grid_ != show) {
        show_grid_ = show;
        emit showGridChanged();
        update();
    }
}

void WaveformSceneGraphItem::set_show_ground_markers(bool show) {
    if (show_ground_markers_ != show) {
        show_ground_markers_ = show;
        emit showGroundMarkersChanged();
        update();
    }
}

QSGNode* WaveformSceneGraphItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* /*data*/) {
    float w = static_cast<float>(width());
    float h = static_cast<float>(height());

    if (w <= 0.0F || h <= 0.0F) {
        delete oldNode;
        return nullptr;
    }

    QSGNode* root;
    if (window()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
        auto* software = oldNode ? static_cast<SoftwareWaveformNode*>(oldNode) : new SoftwareWaveformNode(window());
        software->bounds = boundingRect();
        software->markDirty(QSGNode::DirtyGeometry);
        oldNode = software;
        root = &software->layers;
    } else {
        if (!oldNode) {
            oldNode = new QSGNode();
        }
        root = oldNode;
    }
    if (!root->firstChild()) {

        // 1. Grid Node
        auto* gridNode = new QSGGeometryNode();
        gridNode->setFlag(QSGNode::OwnsGeometry);
        gridNode->setFlag(QSGNode::OwnsMaterial);
        auto* gridMat = new QSGFlatColorMaterial();
        gridMat->setColor(DEFAULT_GRID_COLOR);
        gridNode->setMaterial(gridMat);
        root->appendChildNode(gridNode);

        // 2. Trigger Node
        auto* trigNode = new QSGGeometryNode();
        trigNode->setFlag(QSGNode::OwnsGeometry);
        trigNode->setFlag(QSGNode::OwnsMaterial);
        auto* trigMat = new QSGFlatColorMaterial();
        trigMat->setColor(QColor(0xFF, 0x57, 0x22, 180));
        trigNode->setMaterial(trigMat);
        root->appendChildNode(trigNode);

        // 3. Ground Markers Node
        auto* gndNode = new QSGGeometryNode();
        gndNode->setFlag(QSGNode::OwnsGeometry);
        gndNode->setFlag(QSGNode::OwnsMaterial);
        auto* gndMat = new QSGFlatColorMaterial();
        gndMat->setColor(QColor(0xFA, 0xFA, 0xFA));
        gndNode->setMaterial(gndMat);
        root->appendChildNode(gndNode);

        // 4. 8 Channel Waveform Nodes
        for (int i = 0; i < CHANNEL_NODE_COUNT; ++i) {
            auto* chNode = new QSGGeometryNode();
            chNode->setFlag(QSGNode::OwnsGeometry);
            chNode->setFlag(QSGNode::OwnsMaterial);
            auto* mat = new QSGFlatColorMaterial();
            if (controller_) {
                mat->setColor(controller_->getChannelColor(i));
            } else {
                mat->setColor(QColor(Qt::yellow));
            }
            chNode->setMaterial(mat);
            root->appendChildNode(chNode);
        }

        // 5. Reference Trace Node (Node 11)
        auto* refNode = new QSGGeometryNode();
        refNode->setFlag(QSGNode::OwnsGeometry);
        refNode->setFlag(QSGNode::OwnsMaterial);
        auto* refMat = new QSGFlatColorMaterial();
        refMat->setColor(QColor(0xD8, 0xD8, 0xD8));
        refNode->setMaterial(refMat);
        root->appendChildNode(refNode);

        // 6. Math Trace Node (Node 12)
        auto* mathNode = new QSGGeometryNode();
        mathNode->setFlag(QSGNode::OwnsGeometry);
        mathNode->setFlag(QSGNode::OwnsMaterial);
        auto* mathMat = new QSGFlatColorMaterial();
        mathMat->setColor(QColor(0xE0, 0x40, 0xFB));
        mathNode->setMaterial(mathMat);
        root->appendChildNode(mathNode);

        // 7. X-Y Plot Node (Node 13)
        auto* xyNode = new QSGGeometryNode();
        xyNode->setFlag(QSGNode::OwnsGeometry);
        xyNode->setFlag(QSGNode::OwnsMaterial);
        auto* xyMat = new QSGFlatColorMaterial();
        xyMat->setColor(QColor(0x00, 0xE5, 0xFF));
        xyNode->setMaterial(xyMat);
        root->appendChildNode(xyNode);
    }

    // Identifica nós filhos
    auto* gridNode = static_cast<QSGGeometryNode*>(root->childAtIndex(GRID_NODE_INDEX));
    auto* trigNode = static_cast<QSGGeometryNode*>(root->childAtIndex(TRIGGER_NODE_INDEX));
    auto* gndNode = static_cast<QSGGeometryNode*>(root->childAtIndex(GROUND_MARKERS_NODE_INDEX));
    auto* refNode = static_cast<QSGGeometryNode*>(root->childAtIndex(REFERENCE_NODE_INDEX));
    auto* mathNode = static_cast<QSGGeometryNode*>(root->childAtIndex(MATH_NODE_INDEX));
    auto* xyNode = static_cast<QSGGeometryNode*>(root->childAtIndex(XY_NODE_INDEX));

    // Atualiza geometria e estilo do Grid
    if (show_grid_) {
        if (controller_) {
            auto* gridMat = static_cast<QSGFlatColorMaterial*>(gridNode->material());
            QString thm = controller_->preferences().theme();
            double intensity = controller_->preferences().grid_intensity();
            constexpr double MAX_ALPHA_CHANNEL_VALUE = 255.0;
            const int alpha = static_cast<int>(
                std::clamp(intensity, presentation::MIN_GRID_INTENSITY, presentation::MAX_GRID_INTENSITY) *
                MAX_ALPHA_CHANNEL_VALUE);
            QColor gridColor = DEFAULT_GRID_COLOR;
            if (thm == "light") {
                gridColor = QColor(0x64, 0x74, 0x8B, alpha);
            } else if (thm == "high_contrast") {
                gridColor = QColor(0x00, 0xFF, 0x00, alpha);
            } else {
                gridColor.setAlpha(alpha);
            }
            gridMat->setColor(gridColor);
        }
        build_grid_geometry(gridNode, w, h);
    } else {
        ensure_geometry(gridNode, 0, QSGGeometry::DrawLines, 1.0F);
        gridNode->markDirty(QSGNode::DirtyGeometry);
    }

    // Atualiza linha de trigger
    build_trigger_line_geometry(trigNode, w, h);

    // Atualiza marcadores de terra
    if (show_ground_markers_) {
        build_ground_markers_geometry(gndNode, w, h);
    } else {
        ensure_geometry(gndNode, 0, QSGGeometry::DrawLines, 1.0F);
        gndNode->markDirty(QSGNode::DirtyGeometry);
    }

    if (controller_ && controller_->xy().enabled() && controller_->xy().valid()) {
        // Modo X-Y: oculta canais temporais e plota Lissajous
        for (int i = 0; i < CHANNEL_NODE_COUNT; ++i) {
            auto* chNode = static_cast<QSGGeometryNode*>(root->childAtIndex(FIRST_CHANNEL_NODE_INDEX + i));
            ensure_geometry(chNode, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
            chNode->markDirty(QSGNode::DirtyGeometry);
        }
        ensure_geometry(refNode, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
        refNode->markDirty(QSGNode::DirtyGeometry);
        ensure_geometry(mathNode, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
        mathNode->markDirty(QSGNode::DirtyGeometry);

        auto xy_pts = controller_->xy().points_copy();
        int ch_x = controller_->xy().channel_x();
        int ch_y = controller_->xy().channel_y();
        double vd_x = controller_->getChannelVoltDiv(ch_x);
        double vd_y = controller_->getChannelVoltDiv(ch_y);
        double off_x = controller_->getChannelOffset(ch_x);
        double off_y = controller_->getChannelOffset(ch_y);
        build_xy_geometry(xyNode, xy_pts, vd_x, vd_y, off_x, off_y, w, h);
    } else {
        // Modo convencional no domínio do tempo
        ensure_geometry(xyNode, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
        xyNode->markDirty(QSGNode::DirtyGeometry);

        // Atualiza curvas dos 8 canais analógicos
        for (int i = 0; i < CHANNEL_NODE_COUNT; ++i) {
            auto* chNode = static_cast<QSGGeometryNode*>(root->childAtIndex(FIRST_CHANNEL_NODE_INDEX + i));
            if (controller_ && controller_->isChannelActive(i)) {
                auto* mat = static_cast<QSGFlatColorMaterial*>(chNode->material());
                mat->setColor(controller_->getChannelColor(i));

                auto [samples, positions] = controller_->get_channel_trace_copy(i);
                double v_div = controller_->getChannelVoltDiv(i);
                double offset = controller_->getChannelOffset(i);
                build_channel_geometry(chNode, samples, v_div, offset, w, h, positions);
            } else {
                ensure_geometry(chNode, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
                chNode->markDirty(QSGNode::DirtyGeometry);
            }
        }

        // Atualiza curva de referência (REF)
        if (controller_ && controller_->reference().enabled() && controller_->reference().valid()) {
            auto ref_samples = controller_->reference().samples_copy();
            double v_div = controller_->reference().volt_div();
            double offset = controller_->reference().offset_volts();
            build_channel_geometry(refNode, ref_samples, v_div, offset, w, h);
        } else {
            ensure_geometry(refNode, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
            refNode->markDirty(QSGNode::DirtyGeometry);
        }

        // Atualiza curva do canal matemático (MATH)
        if (controller_ && controller_->math().enabled() && controller_->math().valid()) {
            auto math_samples = controller_->math().samples_copy();
            int ch_a = controller_->math().channel_a();
            double v_div = controller_->getChannelVoltDiv(ch_a);
            double offset = 0.0;
            build_channel_geometry(mathNode, math_samples, v_div, offset, w, h);
        } else {
            ensure_geometry(mathNode, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
            mathNode->markDirty(QSGNode::DirtyGeometry);
        }
    }

    return oldNode;
}

void WaveformSceneGraphItem::build_grid_geometry(QSGGeometryNode* node, float width, float height) {
    const QString style = controller_ ? controller_->preferences().grid_style() : "solid";
    constexpr int num_v_lines = WAVEFORM_HORIZONTAL_DIVISIONS + 1;
    constexpr int num_h_lines = WAVEFORM_VERTICAL_DIVISIONS + 1;
    const float dx = width / static_cast<float>(WAVEFORM_HORIZONTAL_DIVISIONS);
    const float dy = height / static_cast<float>(WAVEFORM_VERTICAL_DIVISIONS);

    if (style == "crosshairs" || style == "cross") {
        const int total_vertices = 4 + (num_v_lines * num_h_lines * 4);
        auto *geom =
            ensure_geometry(node, total_vertices, QSGGeometry::DrawLines, 1.0F);
        auto* v = geom->vertexDataAsPoint2D();
        int idx = 0;

        // Eixos centrais contínuos
        const float center_x = width * GEOMETRY_CENTER_FRACTION;
        const float center_y = height * GEOMETRY_CENTER_FRACTION;
        v[idx++].set(center_x, 0.0F);
        v[idx++].set(center_x, height);
        v[idx++].set(0.0F, center_y);
        v[idx++].set(width, center_y);

        // Ticks de mira nas interseções
        const float tick = 4.0F;
        for (int i = 0; i < num_v_lines; ++i) {
            float x = i * dx;
            for (int j = 0; j < num_h_lines; ++j) {
                float y = j * dy;
                v[idx++].set(x - tick, y);
                v[idx++].set(x + tick, y);
                v[idx++].set(x, y - tick);
                v[idx++].set(x, y + tick);
            }
        }
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }

    if (style == "dashed") {
        constexpr int DASHES_PER_GRID_LINE = 16;
        constexpr float GRID_DASH_FRACTION = 0.5F;
        const int total_vertices = (num_v_lines + num_h_lines) * DASHES_PER_GRID_LINE * 2;
        auto *geom =
            ensure_geometry(node, total_vertices, QSGGeometry::DrawLines, 1.0F);
        auto* v = geom->vertexDataAsPoint2D();
        int idx = 0;

        for (int i = 0; i < num_v_lines; ++i) {
            float x = i * dx;
            float seg_len = height / static_cast<float>(DASHES_PER_GRID_LINE);
            for (int s = 0; s < DASHES_PER_GRID_LINE; ++s) {
                v[idx++].set(x, s * seg_len);
                v[idx++].set(x, (s + GRID_DASH_FRACTION) * seg_len);
            }
        }
        for (int j = 0; j < num_h_lines; ++j) {
            float y = j * dy;
            float seg_len = width / static_cast<float>(DASHES_PER_GRID_LINE);
            for (int s = 0; s < DASHES_PER_GRID_LINE; ++s) {
                v[idx++].set(s * seg_len, y);
                v[idx++].set((s + GRID_DASH_FRACTION) * seg_len, y);
            }
        }
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }

    if (style == "dotted") {
        const int total_vertices = num_v_lines * num_h_lines * 4;
        auto *geom =
            ensure_geometry(node, total_vertices, QSGGeometry::DrawLines, 1.0F);
        auto* v = geom->vertexDataAsPoint2D();
        int idx = 0;
        const float dot = 1.5F;

        for (int i = 0; i < num_v_lines; ++i) {
            float x = i * dx;
            for (int j = 0; j < num_h_lines; ++j) {
                float y = j * dy;
                v[idx++].set(x - dot, y);
                v[idx++].set(x + dot, y);
                v[idx++].set(x, y - dot);
                v[idx++].set(x, y + dot);
            }
        }
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }

    // Padrão: solid
    const int line_vertex_count = (num_v_lines + num_h_lines) * 2;
    auto *geom =
        ensure_geometry(node, line_vertex_count, QSGGeometry::DrawLines, 1.0F);
    auto* v = geom->vertexDataAsPoint2D();
    int idx = 0;

    for (int i = 0; i < num_v_lines; ++i) {
        float x = i * dx;
        v[idx++].set(x, 0.0F);
        v[idx++].set(x, height);
    }

    for (int i = 0; i < num_h_lines; ++i) {
        float y = i * dy;
        v[idx++].set(0.0F, y);
        v[idx++].set(width, y);
    }

    node->markDirty(QSGNode::DirtyGeometry);
}

void WaveformSceneGraphItem::build_channel_geometry(QSGGeometryNode* node, const std::vector<float>& samples,
                                                   double volt_div, double offset_volts, float width, float height,
                                                   const std::vector<double>& positions) {
    if (samples.empty()) {
        ensure_geometry(node, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }

    float y_mid = height * GEOMETRY_CENTER_FRACTION;
    float pixels_per_volt = (height / static_cast<float>(WAVEFORM_VERTICAL_DIVISIONS)) / static_cast<float>(volt_div);

    // pan is measured in viewport widths. Include the adjacent samples so a
    // line crossing either viewport edge is still drawn.
    const size_t last = samples.size() - 1;
    const bool positioned = positions.size() == samples.size();
    const double left = WAVEFORM_CENTER_FRACTION + (pan_ - WAVEFORM_CENTER_FRACTION) / zoom_;
    const auto x_at = [&](size_t sample) {
        const double position = positioned ? positions[sample] : (last ? static_cast<double>(sample) / last : 0.0);
        return static_cast<float>((position - left) * zoom_ * width);
    };
    size_t begin = static_cast<size_t>(std::floor(std::clamp(left, 0.0, 1.0) * last));
    size_t end = static_cast<size_t>(std::ceil(std::clamp(left + 1.0 / zoom_, 0.0, 1.0) * last)) + 1;
    if (positioned) {
        const auto first = std::ranges::lower_bound(positions, left);
        const auto after = std::upper_bound(first, positions.end(), left + 1.0 / zoom_);
        begin = first == positions.begin() ? 0 : static_cast<size_t>(first - positions.begin() - 1);
        end = std::min(positions.size(), static_cast<size_t>(after - positions.begin()) + 1);
    }
    const size_t n_samples = end - begin;
    const auto visible = std::span(samples).subspan(begin, n_samples);
    if (!std::ranges::all_of(visible, [](float sample) { return std::isfinite(sample); })) {
        size_t vertices = 0;
        for (size_t i = begin + 1; i < end; ++i) {
            if (std::isfinite(samples[i - 1]) && std::isfinite(samples[i])) {
                vertices += 2;
            }
        }
        auto *geom = ensure_geometry(node, static_cast<int>(vertices),
                                     QSGGeometry::DrawLines, TRACE_WIDTH_PX);
        auto* vertex = geom->vertexDataAsPoint2D();
        const auto append = [&](size_t i) {
            const auto y = y_mid - (samples[i] - static_cast<float>(offset_volts)) * pixels_per_volt;
            (vertex++)->set(x_at(i), std::clamp(y, 0.0F, height));
        };
        for (size_t i = begin + 1; i < end; ++i) {
            if (!std::isfinite(samples[i - 1]) || !std::isfinite(samples[i])) {
                continue;
            }
            append(i - 1);
            append(i);
        }
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }
    const size_t target_pixels = std::max<size_t>(1, static_cast<size_t>(std::ceil(width * std::min(zoom_, 1.0))));

    // Decimação Min/Max de alta performance (preserva picos e transientes estreitos)
    if (!positioned && n_samples > target_pixels * 2) {
        size_t vertex_count = target_pixels * 2;
        auto *geom = ensure_geometry(node, static_cast<int>(vertex_count),
                                     QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);

        auto* v = geom->vertexDataAsPoint2D();

        for (size_t px = 0; px < target_pixels; ++px) {
            size_t start_idx = begin + static_cast<uint64_t>(px) * n_samples / target_pixels;
            size_t end_idx = begin + static_cast<uint64_t>(px + 1) * n_samples / target_pixels;

            float min_val = samples[start_idx];
            float max_val = samples[start_idx];
            size_t min_idx = start_idx;
            size_t max_idx = start_idx;
            for (size_t i = start_idx + 1; i < end_idx; ++i) {
                if (samples[i] < min_val) {
                    min_val = samples[i];
                    min_idx = i;
                }
                if (samples[i] > max_val) {
                    max_val = samples[i];
                    max_idx = i;
                }
            }

            float x = x_at(start_idx);
            float y1 = y_mid - (min_val - static_cast<float>(offset_volts)) * pixels_per_volt;
            float y2 = y_mid - (max_val - static_cast<float>(offset_volts)) * pixels_per_volt;

            y1 = std::clamp(y1, 0.0F, height);
            y2 = std::clamp(y2, 0.0F, height);

            if (min_idx <= max_idx) {
                v[px * 2].set(x, y1);
                v[px * 2 + 1].set(x, y2);
            } else {
                v[px * 2].set(x, y2);
                v[px * 2 + 1].set(x, y1);
            }
        }

        node->markDirty(QSGNode::DirtyGeometry);
    } else {
        // Amostragem direta 1:1
        auto *geom = ensure_geometry(node, static_cast<int>(n_samples),
                                     QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);

        auto* v = geom->vertexDataAsPoint2D();

        for (size_t i = 0; i < n_samples; ++i) {
            float x = x_at(begin + i);
            float y = y_mid - (samples[begin + i] - static_cast<float>(offset_volts)) * pixels_per_volt;
            y = std::clamp(y, 0.0F, height);
            v[i].set(x, y);
        }

        node->markDirty(QSGNode::DirtyGeometry);
    }
}

void WaveformSceneGraphItem::build_ground_markers_geometry(QSGGeometryNode* node, float /*width*/, float height) {
    if (!controller_) {
        return;
    }

    // Marcadores pentagonais pequenos na borda esquerda para cada canal ativo
    constexpr float GROUND_MARKER_HALF_HEIGHT_PX = 5.0F;
    constexpr float GROUND_MARKER_DEPTH_PX = 10.0F;
    constexpr float GROUND_MARKER_STROKE_WIDTH_PX = 2.0F;
    std::vector<QPointF> points;
    float y_mid = height * GEOMETRY_CENTER_FRACTION;

    for (int i = 0; i < CHANNEL_NODE_COUNT; ++i) {
        if (!controller_->isChannelActive(i)) {
            continue;
        }
        double offset = controller_->getChannelOffset(i);
        double v_div = controller_->getChannelVoltDiv(i);
        float pixels_per_volt = (height / static_cast<float>(WAVEFORM_VERTICAL_DIVISIONS)) / static_cast<float>(v_div);
        float y = y_mid + static_cast<float>(offset) * pixels_per_volt;

        // Triângulo apontando para o grid
        points.emplace_back(0.0F, y - GROUND_MARKER_HALF_HEIGHT_PX);
        points.emplace_back(GROUND_MARKER_DEPTH_PX, y);
        points.emplace_back(GROUND_MARKER_DEPTH_PX, y);
        points.emplace_back(0.0F, y + GROUND_MARKER_HALF_HEIGHT_PX);
    }

    auto *geom = ensure_geometry(node, static_cast<int>(points.size()),
                                 QSGGeometry::DrawLines, GROUND_MARKER_STROKE_WIDTH_PX);

    auto* v = geom->vertexDataAsPoint2D();
    for (size_t i = 0; i < points.size(); ++i) {
        v[i].set(static_cast<float>(points[i].x()), static_cast<float>(points[i].y()));
    }

    node->markDirty(QSGNode::DirtyGeometry);
}

void WaveformSceneGraphItem::build_trigger_line_geometry(QSGGeometryNode* node, float width, float height) {
    if (!controller_) {
        return;
    }

    double trig_lvl = controller_->trigger_level();
    int trig_ch = controller_->trigger_channel();
    double v_div = trig_ch >= 0 ? controller_->getChannelVoltDiv(trig_ch) : 1.0;
    double offset = controller_->getChannelOffset(trig_ch);

    float y_mid = height * GEOMETRY_CENTER_FRACTION;
    float pixels_per_volt = (height / static_cast<float>(WAVEFORM_VERTICAL_DIVISIONS)) / static_cast<float>(v_div);
    float y = y_mid - static_cast<float>(trig_lvl - offset) * pixels_per_volt;

    const bool visible = trig_ch >= 0 && y >= 0 && y <= height;

    // Keep the vertex count stable when a remote trigger disappears or moves offscreen.
    // D3D11 can omit the first visible frame after a zero-vertex line is expanded again.
    constexpr int TRIGGER_DASH_COUNT = 20;
    constexpr float TRIGGER_DASH_FRACTION = 0.5F;
    auto *geom =
        ensure_geometry(node, TRIGGER_DASH_COUNT * 2, QSGGeometry::DrawLines, 1.0F);

    auto* v = geom->vertexDataAsPoint2D();
    float seg_len = width / static_cast<float>(TRIGGER_DASH_COUNT);
    for (int i = 0; i < TRIGGER_DASH_COUNT; ++i) {
        const float x1 = i * seg_len;
        if (visible) {
            v[i * 2].set(x1, y);
            v[i * 2 + 1].set(x1 + seg_len * TRIGGER_DASH_FRACTION, y);
        } else {
            v[i * 2].set(-1, -1);
            v[i * 2 + 1].set(-1, -1);
        }
    }

    node->markDirty(QSGNode::DirtyGeometry);
}

void WaveformSceneGraphItem::build_xy_geometry(QSGGeometryNode* node,
                                               const std::vector<dsp::XyPoint>& points,
                                               double vd_x, double vd_y,
                                               double off_x, double off_y,
                                               float width, float height) {
    if (points.empty()) {
        ensure_geometry(node, 0, QSGGeometry::DrawLineStrip, TRACE_WIDTH_PX);
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }

    const bool uninterrupted = std::ranges::all_of(points, &dsp::XyPoint::valid);
    size_t vertices = points.size();
    if (!uninterrupted) {
        vertices = 0;
        for (size_t i = 1; i < points.size(); ++i) {
            if (points[i - 1].valid && points[i].valid) {
                vertices += 2;
            }
        }
    }
    const auto mode = uninterrupted && vertices > 2 ? QSGGeometry::DrawLineStrip : QSGGeometry::DrawLines;
    auto *geom = ensure_geometry(node, static_cast<int>(vertices), mode, TRACE_WIDTH_PX);
    auto* v = geom->vertexDataAsPoint2D();

    const double x_mid = width * WAVEFORM_CENTER_FRACTION;
    const double y_mid = height * WAVEFORM_CENTER_FRACTION;
    const double px_per_div_x = width / static_cast<double>(WAVEFORM_HORIZONTAL_DIVISIONS);
    const double px_per_div_y = height / static_cast<double>(WAVEFORM_VERTICAL_DIVISIONS);
    const double scale_x = vd_x > 0 ? vd_x : 1.0;
    const double scale_y = vd_y > 0 ? vd_y : 1.0;

    const auto append = [&](const dsp::XyPoint& point) {
        const double x = x_mid + ((point.x - off_x) / scale_x) * px_per_div_x;
        const double y = y_mid - ((point.y - off_y) / scale_y) * px_per_div_y;
        (v++)->set(static_cast<float>(std::clamp(x, 0.0, double(width))),
                   static_cast<float>(std::clamp(y, 0.0, double(height))));
    };
    if (uninterrupted) {
        for (const auto &point : points) {
            append(point);
        }
    } else {
        for (size_t i = 1; i < points.size(); ++i) {
            if (!points[i - 1].valid || !points[i].valid) {
                continue;
            }
            append(points[i - 1]);
            append(points[i]);
        }
    }
    node->markDirty(QSGNode::DirtyGeometry);
}

} // namespace hantek::qml
