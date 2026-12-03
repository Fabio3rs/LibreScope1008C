#include "hantek/presentation/interface_preferences.hpp"

#include <algorithm>
#include <cmath>

namespace hantek::presentation {

void InterfacePreferences::assign(const Values& values) {
    const bool theme = v_.theme != values.theme;
    const bool language = v_.language != values.language;
    v_ = values;
    v_.grid_intensity = std::clamp(v_.grid_intensity, MIN_GRID_INTENSITY, MAX_GRID_INTENSITY);
    emit changed();
    if (theme) {
        emit themeChanged();
    }
    if (language) {
        emit languageChanged();
    }
}

void InterfacePreferences::set_theme(const QString& theme) {
    if (v_.theme == theme) {
        return;
    }
    v_.theme = theme;
    emit changed();
    emit themeChanged();
}

void InterfacePreferences::set_grid_style(const QString& style) {
    if (v_.grid_style == style) {
        return;
    }
    v_.grid_style = style;
    emit changed();
}

void InterfacePreferences::set_grid_intensity(double intensity) {
    constexpr double GRID_INTENSITY_CHANGE_TOLERANCE = 1e-4;
    intensity = std::clamp(intensity, MIN_GRID_INTENSITY, MAX_GRID_INTENSITY);
    if (std::abs(v_.grid_intensity - intensity) <= GRID_INTENSITY_CHANGE_TOLERANCE) {
        return;
    }
    v_.grid_intensity = intensity;
    emit changed();
}

void InterfacePreferences::set_show_grid(bool show) {
    if (v_.show_grid == show) {
        return;
    }
    v_.show_grid = show;
    emit changed();
}

void InterfacePreferences::set_show_sidebar(bool show) {
    if (v_.show_sidebar == show) {
        return;
    }
    v_.show_sidebar = show;
    emit changed();
}

void InterfacePreferences::set_show_measurements(bool show) {
    if (v_.show_measurements == show) {
        return;
    }
    v_.show_measurements = show;
    emit changed();
}

void InterfacePreferences::set_language(const QString& language) {
    if (v_.language == language) {
        return;
    }
    v_.language = language;
    emit changed();
    emit languageChanged();
}

} // namespace hantek::presentation
