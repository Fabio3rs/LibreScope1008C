#include "qml/generator_scenegraph_item.hpp"
#include <algorithm>
#include <cmath>

namespace hantek::qml {

static const std::array<QColor, 8> TRACK_COLORS = {
    QColor(0xFF, 0xE6, 0x00), // CH1
    QColor(0x00, 0xE5, 0xFF), // CH2
    QColor(0xFF, 0x00, 0x7F), // CH3
    QColor(0x00, 0xE6, 0x76), // CH4
    QColor(0xFF, 0x91, 0x00), // CH5
    QColor(0x29, 0x79, 0xFF), // CH6
    QColor(0xD5, 0x00, 0xF9), // CH7
    QColor(0xEC, 0xEF, 0xF1)  // CH8
};

GeneratorSceneGraphItem::GeneratorSceneGraphItem(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
}

void GeneratorSceneGraphItem::set_controller(presentation::GeneratorController* ctrl) {
    if (controller_ != ctrl) {
        if (controller_) {
            disconnect(controller_, nullptr, this, nullptr);
        }
        controller_ = ctrl;
        if (controller_) {
            connect(controller_, &presentation::GeneratorController::patternDataUpdated,
                    this, &QQuickItem::update);
            connect(controller_, &presentation::GeneratorController::cursorChanged,
                    this, &QQuickItem::update);
        }
        emit controllerChanged();
        update();
    }
}

QSGNode* GeneratorSceneGraphItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* /*data*/) {
    float w = static_cast<float>(width());
    float h = static_cast<float>(height());

    if (w <= 0.0f || h <= 0.0f) {
        delete oldNode;
        return nullptr;
    }

    QSGNode* root = oldNode;
    if (!root) {
        root = new QSGNode();

        // 1. Grid & Track dividers
        auto* gridNode = new QSGGeometryNode();
        gridNode->setFlag(QSGNode::OwnsGeometry);
        gridNode->setFlag(QSGNode::OwnsMaterial);
        auto* gridMat = new QSGFlatColorMaterial();
        gridMat->setColor(QColor(0x2A, 0x33, 0x44));
        gridNode->setMaterial(gridMat);
        root->appendChildNode(gridNode);

        // 2. 8 Digital Track Nodes
        for (int i = 0; i < 8; ++i) {
            auto* trackNode = new QSGGeometryNode();
            trackNode->setFlag(QSGNode::OwnsGeometry);
            trackNode->setFlag(QSGNode::OwnsMaterial);
            auto* mat = new QSGFlatColorMaterial();
            mat->setColor(TRACK_COLORS[i]);
            trackNode->setMaterial(mat);
            root->appendChildNode(trackNode);
        }

        // 3. Cursors T1 and T2
        auto* cursorsNode = new QSGGeometryNode();
        cursorsNode->setFlag(QSGNode::OwnsGeometry);
        cursorsNode->setFlag(QSGNode::OwnsMaterial);
        auto* curMat = new QSGFlatColorMaterial();
        curMat->setColor(QColor(0xFF, 0x17, 0x44)); // T1 Vermelho
        cursorsNode->setMaterial(curMat);
        root->appendChildNode(cursorsNode);
    }

    auto* gridNode = static_cast<QSGGeometryNode*>(root->childAtIndex(0));
    auto* cursorsNode = static_cast<QSGGeometryNode*>(root->childAtIndex(9));

    // Constrói divisores das 8 trilhas e linhas angulares
    float track_h = h / 8.0f;
    std::vector<QPointF> grid_pts;
    for (int i = 1; i < 8; ++i) {
        float y = i * track_h;
        grid_pts.emplace_back(0.0f, y);
        grid_pts.emplace_back(w, y);
    }
    // Linhas angulares: 0°, 180°, 360°, 540°, 720°
    for (int k = 0; k <= 4; ++k) {
        float x = (k / 4.0f) * w;
        grid_pts.emplace_back(x, 0.0f);
        grid_pts.emplace_back(x, h);
    }

    auto* gridGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), static_cast<int>(grid_pts.size()));
    gridGeom->setDrawingMode(QSGGeometry::DrawLines);
    gridGeom->setLineWidth(1.0f);
    auto* gv = gridGeom->vertexDataAsPoint2D();
    for (size_t i = 0; i < grid_pts.size(); ++i) {
        gv[i].set(static_cast<float>(grid_pts[i].x()), static_cast<float>(grid_pts[i].y()));
    }
    gridNode->setGeometry(gridGeom);
    gridNode->markDirty(QSGNode::DirtyGeometry);

    // Renderiza cada trilha digital
    for (int ch = 0; ch < 8; ++ch) {
        auto* trackNode = static_cast<QSGGeometryNode*>(root->childAtIndex(1 + ch));
        if (!controller_ || !controller_->is_running()) {
            auto* emptyGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
            trackNode->setGeometry(emptyGeom);
            continue;
        }

        float y_low = (ch + 1) * track_h - 4.0f;
        float y_high = ch * track_h + 4.0f;

        std::vector<QPointF> poly;
        const int steps = std::max(200, static_cast<int>(w));
        bool prev_state = controller_->evaluate_track(ch, 0.0);
        poly.emplace_back(0.0f, prev_state ? y_high : y_low);

        for (int s = 1; s <= steps; ++s) {
            double phase = static_cast<double>(s) / static_cast<double>(steps);
            float x = static_cast<float>(s) * (w / static_cast<float>(steps));
            bool state = controller_->evaluate_track(ch, phase);

            if (state != prev_state) {
                // Transição vertical
                poly.emplace_back(x, prev_state ? y_high : y_low);
                poly.emplace_back(x, state ? y_high : y_low);
                prev_state = state;
            } else {
                poly.emplace_back(x, state ? y_high : y_low);
            }
        }

        auto* trackGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), static_cast<int>(poly.size()));
        trackGeom->setDrawingMode(QSGGeometry::DrawLineStrip);
        trackGeom->setLineWidth(1.5f);
        auto* tv = trackGeom->vertexDataAsPoint2D();
        for (size_t i = 0; i < poly.size(); ++i) {
            tv[i].set(static_cast<float>(poly[i].x()), static_cast<float>(poly[i].y()));
        }
        trackNode->setGeometry(trackGeom);
        trackNode->markDirty(QSGNode::DirtyGeometry);
    }

    // Renderiza cursores T1 e T2
    if (controller_) {
        float x1 = static_cast<float>(controller_->cursor1_percent()) * w;
        float x2 = static_cast<float>(controller_->cursor2_percent()) * w;

        auto* curGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 4);
        curGeom->setDrawingMode(QSGGeometry::DrawLines);
        curGeom->setLineWidth(1.5f);
        auto* cv = curGeom->vertexDataAsPoint2D();
        cv[0].set(x1, 0.0f);
        cv[1].set(x1, h);
        cv[2].set(x2, 0.0f);
        cv[3].set(x2, h);
        cursorsNode->setGeometry(curGeom);
        cursorsNode->markDirty(QSGNode::DirtyGeometry);
    } else {
        auto* emptyGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
        cursorsNode->setGeometry(emptyGeom);
    }

    return root;
}

} // namespace hantek::qml
