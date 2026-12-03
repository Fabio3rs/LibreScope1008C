#pragma once
// Interface preferences (theme, grid, panels, language), exposed to QML as
// scopeController.preferences. Saved with the session and in QSettings.
#include <QObject>
#include <QString>
#include "hantek/presentation/waveform_grid.hpp"

namespace hantek::presentation {

class InterfacePreferences : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString theme READ theme WRITE set_theme NOTIFY changed)
    Q_PROPERTY(QString gridStyle READ grid_style WRITE set_grid_style NOTIFY changed)
    Q_PROPERTY(double gridIntensity READ grid_intensity WRITE set_grid_intensity NOTIFY changed)
    Q_PROPERTY(bool showGrid READ show_grid WRITE set_show_grid NOTIFY changed)
    Q_PROPERTY(bool showSidebar READ show_sidebar WRITE set_show_sidebar NOTIFY changed)
    Q_PROPERTY(bool showMeasurements READ show_measurements WRITE set_show_measurements NOTIFY changed)
    Q_PROPERTY(QString language READ language WRITE set_language NOTIFY changed)
public:
    struct Values {
        QString theme{"dark"};
        QString grid_style{"full"};
        double grid_intensity{DEFAULT_GRID_INTENSITY};
        bool show_grid{true};
        bool show_sidebar{true};
        bool show_measurements{true};
        QString language{"pt-BR"};
    };

    explicit InterfacePreferences(QObject* parent = nullptr) : QObject(parent) {}

    [[nodiscard]] const Values& values() const noexcept { return v_; }
    void assign(const Values& values);   // session restore
    void reset() { assign({}); }

    [[nodiscard]] QString theme() const { return v_.theme; }
    [[nodiscard]] QString grid_style() const { return v_.grid_style; }
    [[nodiscard]] double grid_intensity() const noexcept { return v_.grid_intensity; }
    [[nodiscard]] bool show_grid() const noexcept { return v_.show_grid; }
    [[nodiscard]] bool show_sidebar() const noexcept { return v_.show_sidebar; }
    [[nodiscard]] bool show_measurements() const noexcept { return v_.show_measurements; }
    [[nodiscard]] QString language() const { return v_.language; }
    void set_theme(const QString& theme);
    void set_grid_style(const QString& style);
    void set_grid_intensity(double intensity);   // clamped to 0.05..1
    void set_show_grid(bool show);
    void set_show_sidebar(bool show);
    void set_show_measurements(bool show);
    void set_language(const QString& language);

signals:
    void changed();
    void themeChanged();      // channel colours depend on it
    void languageChanged();   // measurement formatting depends on it

private:
    Values v_;
};

} // namespace hantek::presentation
