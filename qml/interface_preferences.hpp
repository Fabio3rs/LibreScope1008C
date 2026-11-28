#pragma once

#include <QSettings>
#include "hantek/presentation/oscilloscope_controller.hpp"

namespace hantek::qml {

inline void bind_interface_preferences(presentation::OscilloscopeController& controller, QSettings& settings) {
    auto& scope = controller.preferences();
    settings.beginGroup("interface");
    constexpr const char* keys[] = {
        "theme", "gridStyle", "gridIntensity", "showGrid",
        "showSidebar", "showMeasurements", "language"
    };
    for (const auto* key : keys) {
        if (settings.contains(key)) scope.setProperty(key, settings.value(key));
    }
    QObject::connect(&scope, &presentation::InterfacePreferences::changed,
                     &settings, [&scope, &settings, keys] {
        for (const auto* key : keys) {
            const auto current = scope.property(key);
            if (settings.value(key) != current) settings.setValue(key, current);
        }
    });
}

} // namespace hantek::qml
