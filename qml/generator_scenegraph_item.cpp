#include "qml/generator_scenegraph_item.hpp"
#include <vector>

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

    if (w <= 0.0F || h <= 0.0F) {
        delete oldNode;
        return nullptr;
    }

    constexpr auto TRACK_ROWS = static_cast<int>(TRACK_COLORS.size());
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
        for (int i = 0; i < TRACK_ROWS; ++i) {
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
    auto* cursorsNode = static_cast<QSGGeometryNode*>(root->childAtIndex(1 + TRACK_ROWS));

    // Constrói divisores das 8 trilhas e linhas angulares
    float track_h = h / static_cast<float>(TRACK_ROWS);
    std::vector<QPointF> grid_pts;
    for (int i = 1; i < TRACK_ROWS; ++i) {
        float y = i * track_h;
        grid_pts.emplace_back(0.0F, y);
        grid_pts.emplace_back(w, y);
    }
    // Linhas angulares: 0°, 180°, 360°, 540°, 720°
    constexpr int ANGULAR_GRID_INTERVALS = 4;
    for (int k = 0; k <= ANGULAR_GRID_INTERVALS; ++k) {
        float x = (k / static_cast<float>(ANGULAR_GRID_INTERVALS)) * w;
        grid_pts.emplace_back(x, 0.0F);
        grid_pts.emplace_back(x, h);
    }

    auto* gridGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), static_cast<int>(grid_pts.size()));
    gridGeom->setDrawingMode(QSGGeometry::DrawLines);
    gridGeom->setLineWidth(1.0F);
    auto* gv = gridGeom->vertexDataAsPoint2D();
    for (size_t i = 0; i < grid_pts.size(); ++i) {
        gv[i].set(static_cast<float>(grid_pts[i].x()), static_cast<float>(grid_pts[i].y()));
    }
    gridNode->setGeometry(gridGeom);
    gridNode->markDirty(QSGNode::DirtyGeometry);

    // Renderiza cada trilha digital
    for (int ch = 0; ch < TRACK_ROWS; ++ch) {
        auto* trackNode = static_cast<QSGGeometryNode*>(root->childAtIndex(1 + ch));
        if (!controller_ || ch >= controller_->pattern().track_count()) {
            auto* emptyGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
            trackNode->setGeometry(emptyGeom);
            continue;
        }

        constexpr float TRACK_PADDING_PX = 4.0F;
        float y_low = (ch + 1) * track_h - TRACK_PADDING_PX;
        float y_high = ch * track_h + TRACK_PADDING_PX;

        std::vector<QPointF> poly;
        const auto& pattern = controller_->pattern();
        const auto points = pattern.point_count();
        bool previous = pattern.get_bit(0, ch);
        poly.emplace_back(0.0F, previous ? y_high : y_low);
        for (size_t point = 1; point < points; ++point) {
            const bool state = pattern.get_bit(point, ch);
            if (state != previous) {
                const float x = w * static_cast<float>(point) / static_cast<float>(points);
                poly.emplace_back(x, previous ? y_high : y_low);
                poly.emplace_back(x, state ? y_high : y_low);
                previous = state;
            }
        }
        poly.emplace_back(w, previous ? y_high : y_low);

        auto* trackGeom = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), static_cast<int>(poly.size()));
        trackGeom->setDrawingMode(QSGGeometry::DrawLineStrip);
        constexpr float TRACK_LINE_WIDTH_PX = 1.5F;
        trackGeom->setLineWidth(TRACK_LINE_WIDTH_PX);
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
        constexpr float CURSOR_LINE_WIDTH_PX = 1.5F;
        curGeom->setLineWidth(CURSOR_LINE_WIDTH_PX);
        auto* cv = curGeom->vertexDataAsPoint2D();
        cv[0].set(x1, 0.0F);
        cv[1].set(x1, h);
        cv[2].set(x2, 0.0F);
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
