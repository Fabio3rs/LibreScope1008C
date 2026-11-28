// OscilloscopeController: Digital pattern generator: pattern editing and simulated or service output.
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/dsp/measurements.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QFutureWatcher>
#include <QPromise>
#include <QUrl>
#include <QtConcurrentRun>
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/storage/scope_csv.hpp"
#include <QJsonDocument>
#include <QJsonArray>
#include "hantek/service/socket_name.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/protocol/packets.hpp"
#include <QLocale>
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include "hantek/storage/scope_set.hpp"
#include <cmath>
#include <filesystem>
#include <tuple>
#include "hantek/core/amr_parser.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/automotive/catalog.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"

namespace hantek::presentation {






generator::DigitalPatternModel OscilloscopeController::generator_pattern_snapshot() const {
    return generator_.editor().snapshot();
}


// ============================================================================
// Persistência de Sessões, Configurações e Preferências (G32)
// ============================================================================

void OscilloscopeController::set_theme(const QString& t) {
    if (theme_ != t) {
        theme_ = t;
        emit preferencesChanged();
        emit channelConfigChanged(-1);
    }
}

void OscilloscopeController::set_grid_style(const QString& s) {
    if (grid_style_ != s) {
        grid_style_ = s;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_grid_intensity(double i) {
    i = std::clamp(i, 0.05, 1.0);
    if (std::abs(grid_intensity_ - i) > 1e-4) {
        grid_intensity_ = i;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_grid(bool show) {
    if (show_grid_ != show) {
        show_grid_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_sidebar(bool show) {
    if (show_sidebar_ != show) {
        show_sidebar_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_show_measurements(bool show) {
    if (show_measurements_ != show) {
        show_measurements_ = show;
        emit preferencesChanged();
    }
}

void OscilloscopeController::set_language(const QString& lang) {
    if (language_ != lang) {
        language_ = lang;
        emit preferencesChanged();
        emit measurementsUpdated();
    }
}

} // namespace hantek::presentation
