#pragma once

#include <QQuickItem>
#include <QSGNode>
#include <QSGGeometryNode>
#include <QSGGeometry>
#include <QSGFlatColorMaterial>
#include "hantek/presentation/generator_controller.hpp"

namespace hantek::qml {

class GeneratorSceneGraphItem : public QQuickItem {
    Q_OBJECT

    Q_PROPERTY(hantek::presentation::GeneratorController* controller READ controller WRITE set_controller NOTIFY controllerChanged)

public:
    explicit GeneratorSceneGraphItem(QQuickItem* parent = nullptr);
    ~GeneratorSceneGraphItem() override = default;

    [[nodiscard]] presentation::GeneratorController* controller() const { return controller_; }
    void set_controller(presentation::GeneratorController* ctrl);

signals:
    void controllerChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* updatePaintNodeData) override;

private:
    presentation::GeneratorController* controller_{nullptr};
};

} // namespace hantek::qml
