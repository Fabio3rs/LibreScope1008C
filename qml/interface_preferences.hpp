#pragma once

#include <QSettings>
#include "hantek/presentation/oscilloscope_controller.hpp"

namespace hantek::qml {

inline void bind_interface_preferences(presentation::OscilloscopeController& controller, QSettings& settings) {
    auto& scope = controller.preferences();
    controller.recording_object()->setProperty("directory", settings.value("recording/directory"));
    controller.set_last_recording(settings.value("recording/last").toString());
    QObject::connect(controller.recording_object(), &presentation::RecordingSettings::directoryChanged,
                     &settings, [&controller, &settings] {
        settings.setValue("recording/directory", controller.recording_object()->property("directory"));
    });
    QObject::connect(&controller, &presentation::OscilloscopeController::lastRecordingChanged,
                     &settings, [&controller, &settings] {
        settings.setValue("recording/last", controller.last_recording());
    });
    constexpr const char* keys[] = {
        "theme", "gridStyle", "gridIntensity", "showGrid",
        "showSidebar", "showMeasurements", "language"
    };
    for (const auto* key : keys) {
        if (settings.contains(QString("interface/") + key)) {
            scope.setProperty(key, settings.value(QString("interface/") + key));
        }
    }
    QObject::connect(&scope, &presentation::InterfacePreferences::changed,
                     &settings, [&scope, &settings, keys] {
        for (const auto* key : keys) {
            const auto current = scope.property(key);
            const auto path = QString("interface/") + key;
            if (settings.value(path) != current) {
                settings.setValue(path, current);
            }
        }
    });
}

} // namespace hantek::qml
