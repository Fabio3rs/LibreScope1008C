#pragma once

#include <QQuickItem>
#include <QSGNode>
#include <QSGGeometryNode>
#include <QSGGeometry>
#include <QSGFlatColorMaterial>
#include <vector>
#include <memory>
#include "hantek/presentation/oscilloscope_controller.hpp"

namespace hantek::qml {

class WaveformSceneGraphItem : public QQuickItem {
    Q_OBJECT

    Q_PROPERTY(hantek::presentation::OscilloscopeController* controller READ controller WRITE set_controller NOTIFY controllerChanged)
    Q_PROPERTY(double zoom READ zoom WRITE set_zoom NOTIFY zoomChanged)
    Q_PROPERTY(double pan READ pan WRITE set_pan NOTIFY panChanged)
    Q_PROPERTY(bool showGrid READ show_grid WRITE set_show_grid NOTIFY showGridChanged)
    Q_PROPERTY(bool showGroundMarkers READ show_ground_markers WRITE set_show_ground_markers NOTIFY showGroundMarkersChanged)

public:
    explicit WaveformSceneGraphItem(QQuickItem* parent = nullptr);
    ~WaveformSceneGraphItem() override = default;

    [[nodiscard]] presentation::OscilloscopeController* controller() const { return controller_; }
    void set_controller(presentation::OscilloscopeController* ctrl);

    [[nodiscard]] double zoom() const noexcept { return zoom_; }
    void set_zoom(double z);
    Q_INVOKABLE void zoomAt(double z, double center_x_norm);

    [[nodiscard]] double pan() const noexcept { return pan_; }
    void set_pan(double p);

    [[nodiscard]] bool show_grid() const noexcept { return show_grid_; }
    void set_show_grid(bool show);

    [[nodiscard]] bool show_ground_markers() const noexcept { return show_ground_markers_; }
    void set_show_ground_markers(bool show);

signals:
    void controllerChanged();
    void zoomChanged();
    void panChanged();
    void showGridChanged();
    void showGroundMarkersChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* updatePaintNodeData) override;

private:
    void build_grid_geometry(QSGGeometryNode* node, float width, float height);
    void build_channel_geometry(QSGGeometryNode* node, const std::vector<float>& samples,
                                double volt_div, double offset_volts, float width, float height,
                                const std::vector<double>& positions = {});
    void build_ground_markers_geometry(QSGGeometryNode* node, float width, float height);
    void build_trigger_line_geometry(QSGGeometryNode* node, float width, float height);
    void build_xy_geometry(QSGGeometryNode* node, const std::vector<std::pair<float, float>>& points,
                           double vd_x, double vd_y, double off_x, double off_y, float width, float height);

    presentation::OscilloscopeController* controller_{nullptr};
    double zoom_{1.0};
    double pan_{0.0};
    bool show_grid_{true};
    bool show_ground_markers_{true};
};

} // namespace hantek::qml
