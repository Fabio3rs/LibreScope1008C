#include "qml/capture_maintenance.hpp"
#include <gtest/gtest.h>
#include <functional>
#include <cmath>
#include <algorithm>
#include <QGuiApplication>
#include <bit>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QPixmap>
#include <QImage>
#include <QEventLoop>
#include <QTimer>
#ifdef QT_TESTLIB_LIB
#include <QTest>
#include <QSignalSpy>
#endif
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFontDatabase>
#include <QTemporaryDir>
#include <iostream>
#include <bit>
#include <filesystem>
#include <ranges>
#include <thread>
#include <chrono>
#include <random>
#include <memory>
#include <mutex>
#include <optional>
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/generator_controller.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "qml/waveform_scenegraph_item.hpp"
#include "qml/generator_scenegraph_item.hpp"

using namespace hantek;

// Every failure path reports its source line so CI logs identify the check.
// Qt Quick Layouts and popups settle their geometry in the polish step, which runs
// only when the window renders its next frame. Under X11 (xvfb) with Qt 6.11 that
// frame can come well after the property that triggered it changed, so an item
// can still report its previous position. Rendering one frame flushes the polish.
static bool settle(QQuickWindow* window) {
    QSignalSpy swapped(window, &QQuickWindow::frameSwapped);
    window->update();
    constexpr int FRAME_SWAP_TIMEOUT_MS = 2000;
    return swapped.wait(FRAME_SWAP_TIMEOUT_MS);
}

// window->size() changes as soon as resize() is called, but the scene (and every
// popup placed in it) is laid out again only when the platform confirms the new
// geometry, which Qt 6.11 under X11 delivers later. Taps and layout checks that
// follow a resize must wait for the scene, not for the window.
static bool resize_scene(QQuickWindow* window, QSize size) {
    window->resize(size);
    return QTest::qWaitFor([&] {
        return window->size() == size && window->contentItem()->size() == QSizeF(size);
    }) && settle(window);
}

// For sizes larger than the screen. Windows caps a window at roughly the screen
// size (1028x749 on the 1024x768 CI runner), so wait for the scene to match
// whatever size the platform granted.
static bool resize_scene_up_to(QQuickWindow* window, QSize size) {
    window->resize(size);
    constexpr int REQUESTED_WINDOW_SIZE_WAIT_MS = 1000;
    (void)QTest::qWaitFor([&] { return window->size() == size; }, REQUESTED_WINDOW_SIZE_WAIT_MS);
    return QTest::qWaitFor([&] {
        return window->contentItem()->size() == QSizeF(window->size());
    }) && settle(window);
}

static int smoke_failure(int line) {
    std::cerr << "FAIL: test_quick_smoke.cpp:" << line << std::endl;
    return 1;
}

static int run_quick_smoke(int argc, char* argv[]) {
    constexpr QSize TOUCH_KIOSK_VIEWPORT{800, 480};
    constexpr QSize COMPACT_VIEWPORT{1024, 600};
    constexpr QSize DESKTOP_BENCHMARK_VIEWPORT{1280, 720};
    constexpr auto EVENT_PUMP_INTERVAL = std::chrono::milliseconds{25};
    constexpr int SMOKE_FONT_POINTS = 9;
    constexpr int MIN_TOUCH_TARGET_PX = 44;
    constexpr int TOUCH_PRESS_TIMEOUT_MS = 500;

    std::cout << "=== Hantek 1008C - Qt Quick Scene Graph Visual Smoke Test ===\n" << std::flush;

    qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("QT_QPA_FONTDIR", "C:\\Windows\\Fonts");

    // The smoke drives QML file dialogs without interacting with the native shell.
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QGuiApplication app(argc, argv);
    Q_INIT_RESOURCE(qml);

    if (std::filesystem::exists("C:/Windows/Fonts/segoeui.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
        app.setFont(QFont("Segoe UI", SMOKE_FONT_POINTS));
    } else if (std::filesystem::exists("C:/Windows/Fonts/arial.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/arial.ttf");
        app.setFont(QFont("Arial", SMOKE_FONT_POINTS));
    }

    qmlRegisterType<qml::WaveformSceneGraphItem>("HantekQml", 1, 0, "WaveformSceneGraphItem");
    qmlRegisterType<qml::GeneratorSceneGraphItem>("HantekQml", 1, 0, "GeneratorSceneGraphItem");
    qmlRegisterType<presentation::OscilloscopeController>("HantekQml", 1, 0, "OscilloscopeController");
    qmlRegisterUncreatableType<presentation::GeneratorController>(
        "HantekQml", 1, 0, "GeneratorController", "Provided by the application");
    qmlRegisterSingletonType(QUrl("qrc:/qml/ScopeTheme.qml"), "HantekQml", 1, 0, "ScopeTheme");
    qmlRegisterSingletonType(QUrl("qrc:/qml/I18n.qml"), "HantekQml", 1, 0, "I18n");

    presentation::OscilloscopeController scope_ctrl;
    presentation::GeneratorController gen_ctrl(scope_ctrl);

    qml::CaptureMaintenance maintenance;
    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [](const QList<QQmlError>& warnings) {
        for (const auto& w : warnings) {
            std::cerr << "QML Error: " << w.toString().toStdString() << "\n";
        }
    });
    engine.rootContext()->setContextProperty("scopeController", &scope_ctrl);
    engine.rootContext()->setContextProperty("captureMaintenance", &maintenance);
    engine.rootContext()->setContextProperty("generatorController", &gen_ctrl);

    std::cout << "[RUN ] Loading QML Tree ... " << std::flush;
    engine.load(QUrl("qrc:/qml/MainWindow.qml"));
    if (engine.rootObjects().isEmpty()) {
        std::cerr << "FAIL: engine.rootObjects() is empty\n";
        return smoke_failure(__LINE__);
    }
    std::cout << "OK\n" << std::flush;

    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window) {
        std::cerr << "FAIL: Root object is not a QQuickWindow\n";
        return smoke_failure(__LINE__);
    }

    window->show();

    const auto args = app.arguments();
    if (const auto screenshots = args.indexOf("--exercise-readme-screenshots"); screenshots >= 0) {
        if (screenshots + 2 >= args.size()) {
            std::cerr << "Usage: --exercise-readme-screenshots OUTPUT_DIRECTORY LSREC_MANIFEST\n";
            return smoke_failure(__LINE__);
        }
        const auto output = QDir(args[screenshots + 1]);
        if (!QDir().mkpath(output.absolutePath())) {
            return smoke_failure(__LINE__);
        }
        const auto save = [&](const QString& name) {
            if (!settle(window)) {
                return false;
            }
            const auto image = window->grabWindow();
            return !image.isNull() && image.size() == window->size() &&
                image.save(output.filePath(name));
        };
        constexpr QSize DESKTOP_VIEWPORT{1600, 900};
        constexpr std::array LIVE_VOLTS_PER_DIV{10.0, 20.0, 20.0, 20.0, 50.0, 50.0, 50.0, 50.0};
        constexpr int LIVE_CHANNELS = static_cast<int>(LIVE_VOLTS_PER_DIV.size());
        constexpr double LIVE_CHANNEL_SPACING_DIV = 0.9;
        constexpr double LIVE_FIRST_CHANNEL_OFFSET_DIV = -3.15;
        scope_ctrl.preferences().set_theme("automotive_dark");
        scope_ctrl.preferences().set_show_measurements(true);
        scope_ctrl.set_mode(0);
        if (!resize_scene(window, DESKTOP_VIEWPORT)) {
            return smoke_failure(__LINE__);
        }
        for (int ch = 0; ch < LIVE_CHANNELS; ++ch) {
            scope_ctrl.setChannelActive(ch, true);
            const double scale = LIVE_VOLTS_PER_DIV.at(static_cast<size_t>(ch));
            scope_ctrl.setChannelVoltDiv(ch, scale);
            scope_ctrl.setChannelOffset(ch, ((LIVE_CHANNEL_SPACING_DIV * ch) + LIVE_FIRST_CHANNEL_OFFSET_DIV) * scale);
        }
        scope_ctrl.start();
        if (!QTest::qWaitFor([&] {
                for (int ch = 0; ch < LIVE_CHANNELS; ++ch) {
                    if (scope_ctrl.get_channel_data_copy(ch).empty() ||
                        scope_ctrl.getMeasurement(ch, "vpp") == "---") {
                        return false;
                    }
                }
                return true;
            }) || !save("LibreScope-Live.png")) {
            return smoke_failure(__LINE__);
        }

        constexpr int ANALYSIS_CHANNELS = 2;
        constexpr double ANALYSIS_CH1_VOLTS_PER_DIV = 5.0;
        constexpr double ANALYSIS_CH2_VOLTS_PER_DIV = 10.0;
        constexpr double ANALYSIS_OFFSET_DIV = 2.0;
        for (int ch = 0; ch < LIVE_CHANNELS; ++ch) {
            scope_ctrl.setChannelActive(ch, ch < ANALYSIS_CHANNELS);
        }
        scope_ctrl.setChannelVoltDiv(0, ANALYSIS_CH1_VOLTS_PER_DIV);
        scope_ctrl.setChannelVoltDiv(1, ANALYSIS_CH2_VOLTS_PER_DIV);
        scope_ctrl.setChannelOffset(0, -ANALYSIS_OFFSET_DIV * ANALYSIS_CH1_VOLTS_PER_DIV);
        scope_ctrl.setChannelOffset(1, ANALYSIS_OFFSET_DIV * ANALYSIS_CH2_VOLTS_PER_DIV);
        scope_ctrl.math().set_channel_a(0);
        scope_ctrl.math().set_channel_b(1);
        scope_ctrl.math().set_enabled(true);
        window->setProperty("showCursorsToggle", true);
        if (!QTest::qWaitFor([&] { return scope_ctrl.math().valid(); }) ||
            !save("LibreScope-Analysis.png")) {
            return smoke_failure(__LINE__);
        }

        scope_ctrl.stop();
        scope_ctrl.math().set_enabled(false);
        window->setProperty("showCursorsToggle", false);
        auto& replay = scope_ctrl.replay();
        if (!resize_scene(window, COMPACT_VIEWPORT) ||
            !replay.loadManifest(args[screenshots + 2]) ||
            !QTest::qWaitFor([&] { return replay.block_number() == 1 && !replay.overview_bins().isEmpty(); })) {
            return smoke_failure(__LINE__);
        }
        const int middle = replay.block_count() / 2;
        if (middle < 2 || !replay.seekBlock(middle) ||
            !QTest::qWaitFor([&] { return replay.block_number() == middle; })) {
            return smoke_failure(__LINE__);
        }
        auto* waveform = window->findChild<qml::WaveformSceneGraphItem*>("waveformItem");
        if (waveform == nullptr) {
            return smoke_failure(__LINE__);
        }
        constexpr int REPLAY_CHANNELS = 4;
        constexpr double REPLAY_CHANNEL_SPACING_DIV = 1.6;
        constexpr double REPLAY_FIRST_CHANNEL_OFFSET_DIV = -2.4;
        constexpr double REPLAY_ZOOM = 8.0;
        constexpr double WAVEFORM_CENTER = 0.5;
        for (int ch = 0; ch < REPLAY_CHANNELS; ++ch) {
            const double scale = LIVE_VOLTS_PER_DIV.at(static_cast<size_t>(ch));
            scope_ctrl.setChannelVoltDiv(ch, scale);
            scope_ctrl.setChannelOffset(ch, ((REPLAY_CHANNEL_SPACING_DIV * ch) + REPLAY_FIRST_CHANNEL_OFFSET_DIV) * scale);
        }
        waveform->zoomAt(REPLAY_ZOOM, WAVEFORM_CENTER);
        if (!save("LibreScope-Replay-1024x600.png")) {
            return smoke_failure(__LINE__);
        }
        return 0;
    }
    if (args.contains("--compact-workflow")) {
        window->resize(COMPACT_VIEWPORT);
        if (!settle(window)) {
            return smoke_failure(__LINE__);
        }
    }
    if (args.contains("--exercise-start-local-service")) {
        constexpr int SERVICE_UNAVAILABLE_TIMEOUT_MS = 5000;
        constexpr int SERVICE_STARTUP_TIMEOUT_MS = 12000;
        scope_ctrl.set_mode(2);
        auto* button = window->findChild<QQuickItem*>("startLocalServiceButton");
        if (!button || !QTest::qWaitFor(
                           [&] { return !scope_ctrl.service_error().isEmpty(); },
                           SERVICE_UNAVAILABLE_TIMEOUT_MS) ||
            !button->isVisible() || !QMetaObject::invokeMethod(button, "clicked") ||
            !QTest::qWaitFor([&] { return scope_ctrl.service_ready(); }, SERVICE_STARTUP_TIMEOUT_MS)) {
            std::cerr << scope_ctrl.service_status().toStdString() << '\n';
            return smoke_failure(__LINE__);
        }
        return window->close() ? 0 : 1;
    }
    const auto maintenanceArg = args.indexOf("--exercise-capture-maintenance");
    if (maintenanceArg >= 0) {
        constexpr int MAINTENANCE_STEP_TIMEOUT_MS = 5000;
        if (maintenanceArg + 3 >= args.size()) {
            return smoke_failure(__LINE__);
        }
        const auto source = QUrl::fromLocalFile(args[maintenanceArg + 1]);
        const auto destination = QUrl::fromLocalFile(args[maintenanceArg + 2]);
        const auto csv = QUrl::fromLocalFile(args[maintenanceArg + 3]);
        auto* dialog = window->findChild<QObject*>("captureMaintenanceDialog");
        if (!dialog || !QMetaObject::invokeMethod(dialog, "open") ||
            !dialog->setProperty("source", source)) {
            return smoke_failure(__LINE__);
        }
        const auto activate = [&](const char* name) {
            auto* button = dialog->findChild<QQuickItem*>(name);
            return button && button->isVisible() && button->isEnabled() &&
                   QMetaObject::invokeMethod(button, "clicked");
        };
        if (!activate("inspectCaptureButton") ||
            !QTest::qWaitFor([&] { return !maintenance.busy(); }, MAINTENANCE_STEP_TIMEOUT_MS) ||
            !maintenance.message().contains("Blocos validados:") ||
            !activate(args.contains("--rebuild-session")
                          ? "prepareSessionButton"
                          : "prepareCopyButton") ||
            !QTest::qWaitFor([&] { return maintenance.canSave(); }, MAINTENANCE_STEP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        maintenance.save(destination);
        if (!QTest::qWaitFor(
                [&] { return maintenance.savedFile() == destination; }, MAINTENANCE_STEP_TIMEOUT_MS) ||
            !activate("openRecoveredCaptureButton") ||
            !QTest::qWaitFor(
                [&] {
                    return scope_ctrl.replay().position_text() == "Bloco 0";
                },
                MAINTENANCE_STEP_TIMEOUT_MS) ||
            !scope_ctrl.replay().exportCsv(csv.toString(), "sample") ||
            !QTest::qWaitFor([&] { return QFile::exists(csv.toLocalFile()); },
                             MAINTENANCE_STEP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        return window->close() ? 0 : 1;
    }
    if (args.contains("--exercise-service-generator-readback")) {
        constexpr int READBACK_STEP_TIMEOUT_MS = 5000;
        constexpr int READBACK_PATTERN_POSITIONS = 1440;
        constexpr int READBACK_DIGITAL_TRACKS = 8;
        scope_ctrl.set_mode(2);
        auto* dialog = window->findChild<QObject*>("generatorDialog");
        if (!dialog || !QMetaObject::invokeMethod(dialog, "open")) {
            return smoke_failure(__LINE__);
        }
        auto* panel = dialog->findChild<QObject*>("generatorDevicePanelButton");
        auto* read = dialog->findChild<QObject*>("readGeneratorButton");
        if (!panel || !read || !panel->setProperty("checked", true) ||
            !QTest::qWaitFor(
                [&] {
                    return scope_ctrl.service_ready() &&
                           read->property("enabled").toBool();
                },
                READBACK_STEP_TIMEOUT_MS) ||
            !QMetaObject::invokeMethod(read, "clicked") ||
            !QTest::qWaitFor(
                [&] {
                    return !scope_ctrl.generator_output().request_pending() &&
                           scope_ctrl.generator_output().state_origin() ==
                               "device_reported" &&
                           gen_ctrl.pattern().point_count() == READBACK_PATTERN_POSITIONS;
                },
                READBACK_STEP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        for (size_t i = 0; i < READBACK_PATTERN_POSITIONS; ++i) {
            const auto expected = (73 * i + 19 * (i / 256)) & 255;
            for (size_t bit = 0; bit < READBACK_DIGITAL_TRACKS; ++bit) {
                if (gen_ctrl.pattern().get_bit(i, bit) !=
                    ((expected >> bit) & 1U)) {
                    return smoke_failure(__LINE__);
                }
            }
        }
        return window->close() ? 0 : 1;
    }
    const auto recoveredReplay = args.indexOf("--exercise-recovered-replay");
    if (recoveredReplay >= 0) {
        constexpr int REPLAY_STEP_TIMEOUT_MS = 5000;
        constexpr int TERMINAL_REPLAY_BLOCK_SAMPLES = 4000;
        if (recoveredReplay + 1 >= args.size()) {
            return smoke_failure(__LINE__);
        }
        auto* dialog = window->findChild<QObject*>("captureFileDialog");
        auto* status = window->findChild<QQuickItem*>("captureStatus");
        if (!dialog || !status ||
            !dialog->setProperty(
                "selectedFile",
                QUrl::fromLocalFile(args[recoveredReplay + 1])) ||
            !QMetaObject::invokeMethod(dialog, "accepted") ||
            !QTest::qWaitFor(
                [&] {
                    return scope_ctrl.replay().position_text() == "Bloco 0";
                },
                REPLAY_STEP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.single();
        if (!QTest::qWaitFor(
                [&] {
                    return scope_ctrl.replay().position_text().startsWith(
                        "Bloco 1");
                },
                REPLAY_STEP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        const auto last = scope_ctrl.get_channel_data_copy(0);
        scope_ctrl.single();
        if (last.size() != TERMINAL_REPLAY_BLOCK_SAMPLES ||
            !QTest::qWaitFor(
                [&] {
                    return status->isVisible() &&
                           status->property("text").toString().contains(
                               "Lacuna no fim da sessão");
                },
                REPLAY_STEP_TIMEOUT_MS) ||
            scope_ctrl.get_channel_data_copy(0) != last) {
            return smoke_failure(__LINE__);
        }
        return window->close() ? 0 : 1;
    }
    if (args.contains("--exercise-service-preview")) {
        constexpr int PREVIEW_SETUP_TIMEOUT_MS = 5000;
        constexpr int PREVIEW_TRANSITION_TIMEOUT_MS = 8000;
        scope_ctrl.set_mode(2);
        auto* preview = window->findChild<QQuickItem*>("previewButton");
        auto* run = window->findChild<QQuickItem*>("runButton");
        auto* badge = window->findChild<QObject*>("serviceBadge");
        if (!preview || !run || !badge ||
            !QTest::qWaitFor(
                [&] {
                    // x > 0: the row layout has placed the button that just
                    // appeared; before that a click at its centre lands on
                    // "Funções".
                    return scope_ctrl.service_ready() &&
                           !scope_ctrl.is_running() && preview->isVisible() &&
                           preview->x() > 0 &&
                           run->property("text").toString() == "Gravar";
                },
                PREVIEW_SETUP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                         preview->mapToScene(preview->boundingRect().center()).toPoint());
        // The signal arrives and keeps arriving, with no file and no recording.
        if (!QTest::qWaitFor(
                [&] {
                    return scope_ctrl.is_running() &&
                           scope_ctrl.service_status() == "acquiring" &&
                           !scope_ctrl.get_channel_data_copy(0).empty();
                },
                PREVIEW_TRANSITION_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        if (scope_ctrl.is_recording() ||
            !scope_ctrl.recording_manifest().isEmpty() ||
            preview->isVisible() ||
            run->property("text").toString() != "Parar" ||
            badge->property("text").toString() != "Ao vivo") {
            return smoke_failure(__LINE__);
        }
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                         run->mapToScene(run->boundingRect().center()).toPoint());
        if (!QTest::qWaitFor(
                [&] {
                    return !scope_ctrl.is_running() && preview->isVisible();
                },
                PREVIEW_TRANSITION_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        return window->close() ? 0 : 1;
    }
    if (args.contains("--exercise-service-single")) {
        constexpr int SINGLE_SETUP_TIMEOUT_MS = 5000;
        constexpr int SINGLE_COMPLETION_TIMEOUT_MS = 8000;
        scope_ctrl.set_mode(2);
        auto* single = window->findChild<QQuickItem*>("singleButton");
        if (!single ||
            !QTest::qWaitFor(
                [&] {
                    return scope_ctrl.service_ready() &&
                           scope_ctrl.service_mode() == "triggered" &&
                           !scope_ctrl.service_settings().isEmpty() &&
                           single->isVisible() && single->isEnabled();
                },
                SINGLE_SETUP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        bool armed = false;
        QObject::connect(&scope_ctrl, &presentation::OscilloscopeController::acquisitionStateChanged,
                         window, [&](const QString& state) { armed |= state == "armed"; });
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                         single->mapToScene(single->boundingRect().center()).toPoint());
        if (!QTest::qWaitFor(
                [&] {
                    return armed &&
                           scope_ctrl.acquisition_state() == "completed" &&
                           !scope_ctrl.get_channel_data_copy(0).empty();
                },
                SINGLE_COMPLETION_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        const auto report = args.indexOf("--save-live-reference-report");
        if (report >= 0) {
            const auto directory = QDir(args.value(report + 1));
            if (report + 1 >= args.size() || !directory.exists()) {
                return smoke_failure(__LINE__);
            }
            scope_ctrl.reference().capture(0);
            const auto session = directory.filePath("live-reference.json");
            if (!scope_ctrl.reference().valid() ||
                scope_ctrl.reference().unit() != "V" ||
                !scope_ctrl.exportHtmlReport(
                    directory.filePath("live-reference.html")) ||
                !scope_ctrl.saveSession(session)) {
                return smoke_failure(__LINE__);
            }
            presentation::OscilloscopeController restored;
            restored.stop();
            if (!restored.restoreSession(session).value("success").toBool() ||
                restored.reference().samples() !=
                    scope_ctrl.reference().samples() ||
                restored.reference().sample_rate() !=
                    scope_ctrl.reference().sample_rate()) {
                return smoke_failure(__LINE__);
            }
        }
        return window->close() ? 0 : 1;
    }
    if (args.contains("--exercise-service-recording")) {
        constexpr int RECORDING_SETUP_TIMEOUT_MS = 5000;
        constexpr int RECORDING_TRANSITION_TIMEOUT_MS = 8000;
        constexpr int RECORDING_FLUSH_INTERVAL_MS = 175;
        const bool retryWriteFailure = args.contains("--retry-recording-write-failure");
        const auto directoryArg = args.indexOf("--recording-directory");
        if (directoryArg >= 0 && directoryArg + 1 >= args.size()) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.set_mode(2);
        auto* dialog = window->findChild<QObject*>("serviceConfig");
        auto* run = window->findChild<QQuickItem*>("runButton");
        if (!dialog || !run ||
            !QTest::qWaitFor(
                [&] {
                    return scope_ctrl.service_ready() &&
                           scope_ctrl.service_channel_mask() == 3;
                },
                RECORDING_SETUP_TIMEOUT_MS) ||
            !QMetaObject::invokeMethod(dialog, "open")) {
            return smoke_failure(__LINE__);
        }
        auto* seconds = dialog->findChild<QObject*>("recordingSegmentTime");
        auto* segment = dialog->findChild<QObject*>("recordingSegment");
        auto* flush = dialog->findChild<QObject*>("recordingFlush");
        if (directoryArg >= 0 && !dialog->setProperty("recordingDirectory",
                                                      args[directoryArg + 1])) {
            return smoke_failure(__LINE__);
        }
        if (!seconds ||
            !seconds->setProperty("value", retryWriteFailure ? 0 : 1) ||
            (retryWriteFailure &&
             (!segment || !segment->setProperty("value", 0))) ||
            !flush || !flush->setProperty("value", RECORDING_FLUSH_INTERVAL_MS) ||
            !dialog->setProperty("selectedMask", 1) ||
            !QMetaObject::invokeMethod(dialog, "accept")) {
            return smoke_failure(__LINE__);
        }
        if (scope_ctrl.recording().property("flushMs").toInt() != RECORDING_FLUSH_INTERVAL_MS) {
            return smoke_failure(__LINE__);
        }
        if (!QTest::qWaitFor(
                [&] { return scope_ctrl.service_channel_mask() == 1; }, RECORDING_SETUP_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        const auto click_run = [&] {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                             run->mapToScene(run->boundingRect().center()).toPoint());
        };
        if (args.contains("--reject-disk-reserve")) {
            if (!QMetaObject::invokeMethod(dialog, "open")) {
                return smoke_failure(__LINE__);
            }
            auto* reserve = dialog->findChild<QObject*>("recordingDiskReserve");
            if (!reserve || !reserve->setProperty("value", 1048576) ||
                !QMetaObject::invokeMethod(dialog, "accept")) {
                return smoke_failure(__LINE__);
            }
            click_run();
            if (!QTest::qWaitFor(
                    [&] {
                        return scope_ctrl.service_ready() &&
                               !scope_ctrl.is_running() && run->isEnabled() &&
                               scope_ctrl.service_status().contains(
                                   "Espaco livre abaixo da reserva");
                    },
                    RECORDING_TRANSITION_TIMEOUT_MS)) {
                return smoke_failure(__LINE__);
            }
            if (!QMetaObject::invokeMethod(dialog, "open") ||
                !reserve->setProperty("value", 0) ||
                !QMetaObject::invokeMethod(dialog, "accept")) {
                return smoke_failure(__LINE__);
            }
        }
        click_run();
        if (retryWriteFailure || args.contains("--expect-recording-write-failure")) {
            if (!QTest::qWaitFor(
                    [&] {
                        return scope_ctrl.service_ready() &&
                               !scope_ctrl.is_running() && run->isEnabled() &&
                               scope_ctrl.service_status().contains(
                                   "I/O error");
                    },
                    RECORDING_TRANSITION_TIMEOUT_MS)) {
                return smoke_failure(__LINE__);
            }
            if (!retryWriteFailure) {
                return window->close() ? 0 : 1;
            }
            if (!QMetaObject::invokeMethod(dialog, "open") ||
                !seconds->setProperty("value", 1) ||
                !QMetaObject::invokeMethod(dialog, "accept")) {
                return smoke_failure(__LINE__);
            }
            click_run();
        }
        const auto read_manifest = [&] {
            QFile file(scope_ctrl.recording_manifest());
            if (!file.open(QIODevice::ReadOnly)) {
                return QJsonObject{};
            }
            return QJsonDocument::fromJson(file.readAll()).object();
        };
        if (!QTest::qWaitFor(
                [&] {
                    return scope_ctrl.service_status() == "recording" &&
                           !scope_ctrl.recording_manifest().isEmpty() &&
                           read_manifest().value("segments").toArray().size() >=
                               2;
                },
                RECORDING_TRANSITION_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        click_run();
        if (!QTest::qWaitFor(
                [&] {
                    return scope_ctrl.service_status() == "finished" &&
                           read_manifest().value("final").toBool();
                },
                RECORDING_TRANSITION_TIMEOUT_MS)) {
            return smoke_failure(__LINE__);
        }
        if (directoryArg >= 0) {
            auto* last = window->findChild<QQuickItem*>("openLastRecordingButton");
            const auto path = QFileInfo(QUrl(scope_ctrl.last_recording()).toLocalFile());
            if (path.absolutePath() !=
                    QDir::cleanPath(
                        QDir::fromNativeSeparators(args[directoryArg + 1])) ||
                !last || !last->isVisible() ||
                !QMetaObject::invokeMethod(last, "clicked") ||
                !QTest::qWaitFor(
                    [&] {
                        return scope_ctrl.replay().position_text().startsWith(
                            "Bloco ");
                    },
                    RECORDING_SETUP_TIMEOUT_MS)) {
                return smoke_failure(__LINE__);
            }
        }
        return window->close() ? 0 : 1;
    }
    const auto replayBench = args.indexOf("--benchmark-replay");
    if (replayBench >= 0) {
        if (replayBench + 1 >= args.size()) {
            return smoke_failure(__LINE__);
        }
        constexpr int FIRST_REPLAY_BLOCK_TIMEOUT_MS = 30000;
        constexpr int REPLAY_SEEK_TIMEOUT_MS = 5000;
        constexpr int RANDOM_SEEK_SEED = 42;
        constexpr int RANDOM_SEEK_ATTEMPTS = 128;
        using Clock = std::chrono::steady_clock;
        const auto measure_block = [&](int block, int timeout_ms, auto request) -> std::optional<double> {
            QEventLoop loop;
            QTimer timeout;
            timeout.setSingleShot(true);
            QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
            std::optional<Clock::time_point> delivered;
            const auto connection = QObject::connect(
                &scope_ctrl.replay(),
                &presentation::ReplaySession::positionChanged, &loop, [&] {
                    if (scope_ctrl.replay().block_number() != block) {
                        return;
                    }
                    delivered = Clock::now();
                    loop.quit();
                });
            const auto start = Clock::now();
            if (request() && !delivered) {
                timeout.start(timeout_ms);
                loop.exec();
            }
            QObject::disconnect(connection);
            if (!delivered) {
                return std::nullopt;
            }
            return std::chrono::duration<double, std::milli>(*delivered - start).count();
        };
        const auto opened = measure_block(1, FIRST_REPLAY_BLOCK_TIMEOUT_MS, [&] {
            return scope_ctrl.replay().loadManifest(args[replayBench + 1]);
        });
        if (!opened) {
            return smoke_failure(__LINE__);
        }
        std::cout << "Replay open to first block (ms): " << *opened << '\n';
        auto* overview = window->findChild<QQuickItem*>("replaySessionOverview");
        if (!overview || !overview->isVisible() ||
            scope_ctrl.replay().overview_bins().isEmpty()) {
            return smoke_failure(__LINE__);
        }
        std::mt19937 random(RANDOM_SEEK_SEED);
        const auto count = scope_ctrl.replay().block_count();
        std::vector<double> timings;
        for (int i = 0; i < RANDOM_SEEK_ATTEMPTS; ++i) {
            const int block = 1 + random() % count;
            if (block == scope_ctrl.replay().block_number()) {
                continue;
            }
            const auto elapsed = measure_block(block, REPLAY_SEEK_TIMEOUT_MS, [&] {
                return scope_ctrl.replay().seekBlock(block);
            });
            if (!elapsed) {
                return smoke_failure(__LINE__);
            }
            timings.push_back(*elapsed);
        }
        if (timings.empty()) {
            return smoke_failure(__LINE__);
        }
        std::ranges::sort(timings);
        std::cout << "Replay random seek p50/p95 (ms): " << timings[timings.size() / 2] << " / "
                  << timings[timings.size() * 95 / 100] << "; queries=" << timings.size()
                  << "; blocks=" << count << '\n';
        const auto gapArg = args.indexOf("--benchmark-replay-gap-block");
        if (gapArg >= 0) {
            bool valid = false;
            const int block = args.value(gapArg + 1).toInt(&valid);
            if (!valid || block < 2 || block > count) {
                return smoke_failure(__LINE__);
            }
            if (scope_ctrl.replay().block_number() == block &&
                !measure_block(block - 1, REPLAY_SEEK_TIMEOUT_MS, [&] {
                    return scope_ctrl.replay().seekBlock(block - 1);
                })) {
                return smoke_failure(__LINE__);
            }
            const auto elapsed = measure_block(block, REPLAY_SEEK_TIMEOUT_MS, [&] {
                return scope_ctrl.replay().seekBlock(block);
            });
            auto* next = window->findChild<QQuickItem*>("gapNeighborButton");
            if (!elapsed || !next || !QTest::qWaitFor([&] {
                    return next->isVisible() && next->isEnabled();
                })) {
                return smoke_failure(__LINE__);
            }
            const auto started = Clock::now();
            scope_ctrl.replay().showGapNeighbor();
            if (scope_ctrl.replay().block_number() != block - 1) {
                return smoke_failure(__LINE__);
            }
            scope_ctrl.replay().showGapNeighbor();
            if (scope_ctrl.replay().block_number() != block) {
                return smoke_failure(__LINE__);
            }
            std::cout << "Replay gap seek (ms): " << *elapsed << "; neighbor round trip (ms): "
                      << std::chrono::duration<double, std::milli>(Clock::now() - started).count() << '\n';
        }
        const auto exportArg = args.indexOf("--benchmark-replay-export");
        if (exportArg >= 0) {
            const bool displayed = args.contains("--benchmark-replay-displayed-block");
            constexpr int EXPORT_PROGRESS_TIMEOUT_MS = 30000;
            constexpr int EXPORT_COMPLETION_TIMEOUT_MS = 120000;
            QEventLoop completion;
            QTimer timeout;
            timeout.setSingleShot(true);
            QObject::connect(&timeout, &QTimer::timeout, &completion, &QEventLoop::quit);
            QObject::connect(&scope_ctrl.replay(),
                             &presentation::ReplaySession::exportChanged,
                             &completion, [&] {
                                 if (!scope_ctrl.replay().export_busy()) {
                                     completion.quit();
                                 }
                             });
            const auto start = Clock::now();
            if (exportArg + 1 >= args.size() ||
                !scope_ctrl.replay().exportCsv(
                    args[exportArg + 1], QStringLiteral("sample"), displayed)) {
                return smoke_failure(__LINE__);
            }
            const bool cancel = args.contains("--benchmark-replay-cancel");
            if (cancel) {
                if (!QTest::qWaitFor(
                        [&] {
                            const auto status =
                                scope_ctrl.replay().export_text();
                            return status.startsWith("Escrevendo CSV (") &&
                                   status != "Escrevendo CSV (0%)";
                        },
                        EXPORT_PROGRESS_TIMEOUT_MS)) {
                    return smoke_failure(__LINE__);
                }
                scope_ctrl.replay().cancelExport();
            }
            if (scope_ctrl.replay().export_busy()) {
                timeout.start(EXPORT_COMPLETION_TIMEOUT_MS);
                completion.exec();
            }
            if (scope_ctrl.replay().export_busy() ||
                QFile::exists(args[exportArg + 1]) == cancel ||
                (cancel &&
                 scope_ctrl.replay().export_text() != "Exportação cancelada")) {
                return smoke_failure(__LINE__);
            }
            std::cout << (cancel ? "Replay export cancellation (ms): " : "Replay export (ms): ")
                      << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << '\n';
        }
        return 0;
    }

    // Bench mode attaches to an already running recorder on LIBRESCOPE_ENDPOINT.
    if (app.arguments().contains("--observe-service")) {
        const auto started = std::chrono::steady_clock::now();
        constexpr auto SERVICE_PREVIEW_POLL_INTERVAL = std::chrono::milliseconds{10};
        scope_ctrl.set_mode(2);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        while (std::chrono::steady_clock::now() < deadline) {
            app.processEvents();
            const int mask = scope_ctrl.service_channel_mask();
            if (mask == 0) { std::this_thread::sleep_for(SERVICE_PREVIEW_POLL_INTERVAL); continue; }
            const int channel = std::countr_zero(static_cast<unsigned>(mask));
            const auto samples = scope_ctrl.get_channel_data_copy(channel);
            if (scope_ctrl.service_status() == "recording" && !samples.empty()) {
                const auto samples_ready = std::chrono::steady_clock::now();
                for (int ch = 0; ch < 8; ++ch) {
                    if (scope_ctrl.isChannelActive(ch) !=
                        bool(mask & (1 << ch))) {
                        return smoke_failure(__LINE__);
                    }
                }
                auto* wave = window->findChild<QQuickItem*>("waveformItem");
                if (!wave) {
                    return smoke_failure(__LINE__);
                }
                auto* rate = window->findChild<QQuickItem*>("channelRateReadout");
                if (!rate || !rate->isVisible() ||
                    rate->property("hz").toDouble() !=
                        scope_ctrl.get_sample_rate()) {
                    return smoke_failure(__LINE__);
                }
                std::cout << "Displayed rate: " << rate->property("text").toString().toStdString() << "\n";
                for (int ch = 0; ch < 8; ++ch) {
                    scope_ctrl.setChannelActive(ch, false);
                }
                const auto hidden = window->grabWindow();
                scope_ctrl.setChannelActive(channel, true);
                const auto frame = window->grabWindow();
                const auto frame_ready = std::chrono::steady_clock::now();
                if (hidden.isNull() || frame.isNull()) {
                    return smoke_failure(__LINE__);
                }
                const auto area = wave->mapRectToScene(wave->boundingRect()).adjusted(32, 12, -110, -12);
                const auto dpr = frame.devicePixelRatio();
                const auto pixels = QRectF(area.topLeft() * dpr, area.size() * dpr).toAlignedRect();
                if (pixels.isEmpty() || hidden.copy(pixels) == frame.copy(pixels)) {
                    std::cerr << "No rendered trace in service preview\n";
                    return smoke_failure(__LINE__);
                }
                std::cout << "Preview " << scope_ctrl.service_device().toStdString() << " CH" << channel + 1 << ": "
                          << samples.size() << " points at " << scope_ctrl.get_sample_rate()
                          << " Sa/s, frame " << frame.width() << "x" << frame.height() << "\n";
                using Milliseconds = std::chrono::duration<double, std::milli>;
                std::cout << "Service selection to samples: " << Milliseconds(samples_ready - started).count()
                          << " ms; to verified frame grab: " << Milliseconds(frame_ready - started).count() << " ms\n";
                return window->close() ? 0 : 1;
            }
            std::this_thread::sleep_for(SERVICE_PREVIEW_POLL_INTERVAL);
        }
        std::cerr << "No recording preview: " << scope_ctrl.service_status().toStdString() << "\n";
        return smoke_failure(__LINE__);
    }

    auto api = window->rendererInterface()->graphicsApi();
    const char* api_name = "Unknown";
    switch (api) {
        case QSGRendererInterface::Software: api_name = "Software"; break;
        case QSGRendererInterface::OpenGL: api_name = "OpenGL / OpenGL ES"; break;
        case QSGRendererInterface::Direct3D11: api_name = "Direct3D 11"; break;
        case QSGRendererInterface::Vulkan: api_name = "Vulkan"; break;
        case QSGRendererInterface::Metal: api_name = "Metal"; break;
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        case QSGRendererInterface::Direct3D12: api_name = "Direct3D 12"; break;
#endif
        default: break;
    }
    std::cout << "[INFO] Active Graphics RHI API: " << api_name << "\n" << std::flush;

    const auto framesBench = args.indexOf("--benchmark-frames");
    if (framesBench >= 0) {
        constexpr int DEFAULT_FRAME_BENCHMARK_SECONDS = 5;
        constexpr int MAX_FRAME_BENCHMARK_SECONDS = 120;
        constexpr int FRAME_BENCHMARK_WARMUP_MS = 1000;
        constexpr int FRAME_RESERVE_PER_SECOND = 120;
        constexpr int MILLISECONDS_PER_SECOND = 1000;
        constexpr double P50 = 0.5;
        constexpr double P95 = 0.95;
        constexpr double P99 = 0.99;
        int benchmarkSeconds = DEFAULT_FRAME_BENCHMARK_SECONDS;
        if (const auto duration = args.indexOf("--benchmark-seconds"); duration >= 0) {
            bool valid = false;
            benchmarkSeconds = args.value(duration + 1).toInt(&valid);
            if (!valid || benchmarkSeconds < 1 || benchmarkSeconds > MAX_FRAME_BENCHMARK_SECONDS) {
                return smoke_failure(__LINE__);
            }
        }
        const auto channelArg = args.value(framesBench + 1, QStringLiteral("8"));
        const bool analysis = channelArg == "service-dsp";
        constexpr int fftPoints = 16384;
        const bool service = channelArg == "service" || analysis;
        if (!service && channelArg != "1" && channelArg != "8") {
            return smoke_failure(__LINE__);
        }
        const int channelCount = service ? 8 : channelArg.toInt();
        using Clock = std::chrono::steady_clock;
        struct FrameTimes {
            std::mutex mutex;
            std::vector<Clock::time_point> swaps;
            size_t data_updates{};
        };
        QSize benchmarkSize = TOUCH_KIOSK_VIEWPORT;
        if (const auto sizeArg = args.indexOf("--benchmark-size"); sizeArg >= 0) {
            const auto size = args.value(sizeArg + 1);
            if (size == "1024x600") {
                benchmarkSize = COMPACT_VIEWPORT;
            } else if (size == "1280x720") {
                benchmarkSize = DESKTOP_BENCHMARK_VIEWPORT;
            } else if (size != "800x480") {
                return smoke_failure(__LINE__);
            }
        }
        window->resize(benchmarkSize);
        if (service) {
            scope_ctrl.set_mode(2);
            if (analysis) {
                scope_ctrl.spectrum().set_channel(0);
                scope_ctrl.spectrum().set_size(fftPoints);
                scope_ctrl.spectrum().set_enabled(true);
                scope_ctrl.math().set_channel_a(0);
                scope_ctrl.math().set_channel_b(1);
                scope_ctrl.math().set_operator(1);
                scope_ctrl.math().set_enabled(true);
            }
        } else {
            scope_ctrl.set_mode(0);
            for (int ch = 0; ch < 8; ++ch) {
                scope_ctrl.setChannelActive(ch, ch < channelCount);
            }
            scope_ctrl.start();
        }
        if (!QTest::qWaitFor([&] {
                if (service && (scope_ctrl.service_status() != "recording" ||
                                scope_ctrl.service_channel_mask() != 255)) {
                    return false;
                }
                for (int ch = 0; ch < 8; ++ch) {
                    const bool hasSamples =
                        !scope_ctrl.get_channel_data_copy(ch).empty();
                    if (hasSamples != (ch < channelCount)) {
                        return false;
                    }
                }
                return !analysis ||
                       (scope_ctrl.spectrum().valid() &&
                        scope_ctrl.math().valid() &&
                        std::llround(scope_ctrl.spectrum().window_duration() *
                                     scope_ctrl.get_sample_rate()) ==
                            fftPoints &&
                        scope_ctrl.math().samples_copy().size() >= fftPoints);
            })) {
            return smoke_failure(__LINE__);
        }
        QTest::qWait(FRAME_BENCHMARK_WARMUP_MS);
        if (analysis) {
            std::cout << "FFT input samples: " << fftPoints
                      << ", MATH samples: "
                      << scope_ctrl.math().samples_copy().size() << '\n';
        }
        const auto times = std::make_shared<FrameTimes>();
        times->swaps.reserve(static_cast<size_t>(benchmarkSeconds) * FRAME_RESERVE_PER_SECOND);
        const auto connection = QObject::connect(window, &QQuickWindow::frameSwapped, window, [times] {
            const auto swap = Clock::now();
            std::scoped_lock lock(times->mutex);
            times->swaps.push_back(swap);
        }, Qt::DirectConnection);
        const auto updates = QObject::connect(&scope_ctrl, &presentation::OscilloscopeController::dataUpdated,
                                              window, [times] { ++times->data_updates; });
        QTest::qWait(benchmarkSeconds * MILLISECONDS_PER_SECOND);
        QObject::disconnect(updates);
        QObject::disconnect(connection);
        std::vector<Clock::time_point> swaps;
        {
            std::scoped_lock lock(times->mutex);
            swaps = std::move(times->swaps);
        }
        if (swaps.size() < 2) {
            return smoke_failure(__LINE__);
        }
        std::vector<double> intervals;
        for (size_t i = 1; i < swaps.size(); ++i) {
            intervals.push_back(std::chrono::duration<double, std::milli>(
                                    swaps[i] - swaps[i - 1])
                                    .count());
        }
        const auto seconds = std::chrono::duration<double>(swaps.back() - swaps.front()).count();
        std::ranges::sort(intervals);
        const auto percentile = [&](double rank) {
            return intervals[static_cast<size_t>(std::ceil(intervals.size() * rank)) - 1];
        };
        std::cout << "Frame swaps: " << swaps.size() << ", FPS: " << intervals.size() / seconds
                  << ", data updates: " << times->data_updates
                  << ", interval P50/P95/P99/max (ms): " << percentile(P50) << " / " << percentile(P95)
                  << " / " << percentile(P99) << " / " << intervals.back()
                  << ", window: " << window->width() << "x" << window->height()
                  << ", source: " << (service ? "recording service" : "local simulator")
                  << ", FFT and MATH: " << (analysis ? "on" : "off")
                  << ", channels: " << channelCount << '\n';
        if (args.contains("--benchmark-touch")) {
            constexpr int BENCHMARK_TAP_COUNT = 12;
            constexpr int BENCHMARK_TAP_INTERVAL_MS = 400;
            constexpr int PANEL_LAYOUT_TIMEOUT_MS = 1000;
            auto* toggle = window->findChild<QQuickItem*>("channelPanelToggle");
            auto* waveform = window->findChild<QQuickItem*>("waveformItem");
            if (!toggle || !waveform) {
                return smoke_failure(__LINE__);
            }
            auto* touch = QTest::createTouchDevice();
            std::vector<double> latency;
            for (int tap = 0; tap < BENCHMARK_TAP_COUNT; ++tap) {
                QTest::qWait(BENCHMARK_TAP_INTERVAL_MS);
                if (!toggle->isVisible()) {
                    return smoke_failure(__LINE__);
                }
                const auto position = toggle->mapToScene(toggle->boundingRect().center()).toPoint();
                const auto oldWidth = waveform->width();
                const bool wasCollapsed = window->property("channelPanelCollapsed").toBool();
                QTest::touchEvent(window, touch).press(0, position, window);
                if (!QTest::qWaitFor(
                        [&] { return toggle->property("pressed").toBool(); },
                        TOUCH_PRESS_TIMEOUT_MS)) {
                    return smoke_failure(__LINE__);
                }
                const auto started = Clock::now();
                QTest::touchEvent(window, touch).release(0, position, window);
                if (!QTest::qWaitFor(
                        [&] {
                            return window->property("channelPanelCollapsed")
                                           .toBool() != wasCollapsed &&
                                   (wasCollapsed
                                        ? waveform->width() < oldWidth
                                        : waveform->width() > oldWidth);
                        },
                        PANEL_LAYOUT_TIMEOUT_MS)) {
                    return smoke_failure(__LINE__);
                }
                latency.push_back(std::chrono::duration<double, std::milli>(Clock::now() - started).count());
            }
            std::ranges::sort(latency);
            std::cout << "Touch release to waveform layout, samples: " << latency.size()
                      << ", P50/P95 (ms): " << latency[(latency.size() - 1) / 2]
                      << " / " << latency[static_cast<size_t>(std::ceil(latency.size() * P95)) - 1] << '\n';
        }
        if (!service) {
            scope_ctrl.stop();
        }
        return 0;
    }

    // Passo 1: Layout & Verificação de Dimensões
    std::cout << "[RUN ] Window Layout & Presentation (1240x780) ... " << std::flush;
    if (window->width() < 800 || window->height() < 500) {
        std::cerr << "FAIL: Dimensões inválidas (" << window->width() << "x" << window->height() << ")\n";
        return smoke_failure(__LINE__);
    }
    std::cout << "OK (" << window->width() << "x" << window->height() << ")\n" << std::flush;

    std::cout << "[RUN ] AMR Fixture Loading (AM_ACTUATORS_CCSV.amr) ... " << std::flush;
    bool loaded = scope_ctrl.loadAmrFile("Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr");
    if (!loaded || !scope_ctrl.replay().position_text().contains("Tempo inferido")) {
        std::cerr << "FAIL: could not load AMR fixture\n";
        return smoke_failure(__LINE__);
    }
    std::cout << "OK\n" << std::flush;

    // Passo 3: Ativação dos 8 canais simultâneos
    std::cout << "[RUN ] 8 Analog Channels Activation ... " << std::flush;
    for (int i = 0; i < 8; ++i) {
        scope_ctrl.setChannelActive(i, true);
    }
    // Measurement rows follow the active channels, so a 600 px screen spends
    // its rows on channels in use.
    // Repeater rows live only in the item tree, so walk it from the Flickable.
    QQuickItem* lastMeasurementRow = nullptr;
    if (auto* table = window->findChild<QQuickItem*>("measurementsPanel")) {
        std::function<void(QQuickItem *)> find = [&](QQuickItem *item) {
            if (item->objectName() == QLatin1String("measurementRow7")) {
                lastMeasurementRow = item;
            }
            for (auto *child : item->childItems()) {
                find(child);
            }
        };
        if (auto *content =
                table->property("contentItem").value<QQuickItem *>()) {
            find(content);
        }
    }
    if (!lastMeasurementRow ||
        !QTest::qWaitFor([&] { return lastMeasurementRow->isVisible(); })) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.setChannelActive(7, false);
    if (!QTest::qWaitFor([&] { return !lastMeasurementRow->isVisible(); })) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.setChannelActive(7, true);
    if (!QTest::qWaitFor([&] { return lastMeasurementRow->isVisible(); })) {
        return smoke_failure(__LINE__);
    }
    std::cout << "OK (All 8 channels enabled)\n" << std::flush;

    // Passo 4: Preset Automotivo de Ignição Secundária
    std::cout << "[RUN ] Automotive Preset Selection (IGN_SECONDARY_PL) ... " << std::flush;
    bool preset_ok = scope_ctrl.applyPreset("IGN_SECONDARY_PL");
    if (!preset_ok) {
        std::cerr << "FAIL: applyPreset returned false\n";
        return smoke_failure(__LINE__);
    }
    std::cout << "OK\n" << std::flush;

    // Passo 5: Bombeamento de eventos e renderização Scene Graph
    std::cout << "[RUN ] Scene Graph Frame Rendering & Synchronization ... " << std::flush;
    for (int i = 0; i < 25; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        app.processEvents();
    }
    std::cout << "OK\n" << std::flush;

    // Passo 6: Captura de tela offscreen da janela principal
    std::cout << "[RUN ] Offscreen Grab (QtQuick-MainWindow) ... " << std::flush;
    QImage grabImg = window->grabWindow();
    if (grabImg.isNull()) {
        std::cerr << "FAIL: grabWindow returned null image\n";
        return smoke_failure(__LINE__);
    }

    std::filesystem::create_directories("docs/screenshots");
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMddTHHmmss");
    QString filename_latest = "docs/screenshots/QtQuick-MainWindow-Latest.png";
    QString filename_stamped = QString("docs/screenshots/QtQuick-MainWindow-%1.png").arg(timestamp);

    grabImg.save(filename_latest);
    grabImg.save(filename_stamped);
    std::cout << "OK (Salvo: " << filename_latest.toStdString() << ")\n" << std::flush;

    // Passo 7: Modo Sintético com 8 Canais Simultâneos Escalonados
    std::cout << "[RUN ] 8 Simultaneous Channels Visualization & Offscreen Grab ... " << std::flush;
    scope_ctrl.set_mode(0); // Modo Sintético
    for (int i = 0; i < 8; ++i) {
        scope_ctrl.setChannelActive(i, true);
        scope_ctrl.setChannelVoltDiv(i, 1.0);
        // Distribui os offsets verticais simetricamente de +3.5V a -3.5V
        scope_ctrl.setChannelOffset(i, 3.5 - static_cast<double>(i) * 1.0);
    }
    const auto syntheticChannelsReady = [&] {
        for (int ch = 0; ch < 8; ++ch) {
            if (scope_ctrl.get_channel_data_copy(ch).empty()) {
                return false;
            }
        }
        return true;
    };
    if (!QTest::qWaitFor(syntheticChannelsReady)) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.setChannelActive(7, false);
    if (!QTest::qWaitFor([&] {
            return scope_ctrl.get_channel_data_copy(7).empty() &&
                   !scope_ctrl.get_channel_data_copy(0).empty();
        })) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.setChannelActive(7, true);
    if (!QTest::qWaitFor(syntheticChannelsReady)) {
        return smoke_failure(__LINE__);
    }
    auto* telemetryLabel = window->findChild<QObject*>("historyTelemetryLabel");
    auto* bannerRow = window->findChild<QObject*>("diagnosticBannerRow");
    // The layout hides the label below 760 px of banner width; window managers may shrink
    // the requested 1240x780 window (the Windows runner opens it at 1028x749).
    const double bannerWidth = bannerRow ? bannerRow->property("width").toDouble() : 0.0;
    const bool expectVisible = bannerWidth >= 760.0;
    if (!telemetryLabel || !bannerRow ||
        telemetryLabel->property("visible").toBool() != expectVisible ||
        !telemetryLabel->property("text").toString().contains("RAM:")) {
        std::cerr << "FAIL: historyTelemetryLabel missing, empty or visibility mismatch (banner width "
                  << bannerWidth << ", visible "
                  << (telemetryLabel && telemetryLabel->property("visible").toBool()) << ")\n";
        return smoke_failure(__LINE__);
    }
    QImage grabEight = window->grabWindow();
    if (!grabEight.isNull()) {
        QString eight_latest = "docs/screenshots/QtQuick-EightChannels-Latest.png";
        QString eight_stamped = QString("docs/screenshots/QtQuick-EightChannels-%1.png").arg(timestamp);
        grabEight.save(eight_latest);
        grabEight.save(eight_stamped);
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-EightChannels-Latest.png)\n" << std::flush;

    // Passo 8: Modal Vehicle Diagnosis (Presets e Formas de Onda Automotivas)
    std::cout << "[RUN ] Vehicle Diagnosis Dialog Presentation & Offscreen Grab ... " << std::flush;
    auto* diagDialog = window->findChild<QObject*>("vehicleDiagDialog");
    if (diagDialog) {
        QMetaObject::invokeMethod(diagDialog, "open");
        for (int i = 0; i < 12; ++i) {
            std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
            app.processEvents();
        }
        QImage grabDiag = window->grabWindow();
        if (!grabDiag.isNull()) {
            QString diag_latest = "docs/screenshots/QtQuick-VehicleDiagnosis-Latest.png";
            QString diag_stamped = QString("docs/screenshots/QtQuick-VehicleDiagnosis-%1.png").arg(timestamp);
            grabDiag.save(diag_latest);
            grabDiag.save(diag_stamped);
        }
        QMetaObject::invokeMethod(diagDialog, "close");
        for (int i = 0; i < 4; ++i) {
            app.processEvents();
        }
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-VehicleDiagnosis-Latest.png)\n" << std::flush;

    std::cout << "[RUN ] Shared digital generator editor ... " << std::flush;
    auto* genDialog = window->findChild<QObject*>("generatorDialog");
    if (!genDialog || !gen_ctrl.applyPreset("CKP_60_2")) {
        return smoke_failure(__LINE__);
    }
    {
        constexpr int FULL_PATTERN_POSITIONS = 1440;
        constexpr int LAST_PATTERN_POSITION = FULL_PATTERN_POSITIONS - 1;
        constexpr int LAST_DIGITAL_TRACK = 7;
        constexpr double INITIAL_PATTERN_STEP_US = 25.0;
        constexpr double EDITED_PATTERN_STEP_US = 50.0;
        QTemporaryDir files;
        if (!files.isValid()) {
            return smoke_failure(__LINE__);
        }
        const auto fixture = files.filePath("pattern input.squ");
        const auto saved = files.filePath("pattern output.squ");
        generator::DigitalPatternModel pattern(FULL_PATTERN_POSITIONS, INITIAL_PATTERN_STEP_US);
        if (!pattern.set_bit(LAST_PATTERN_POSITION, LAST_DIGITAL_TRACK, true) ||
            !pattern.save_squ_file(QFileInfo(fixture).filesystemFilePath())) {
            return smoke_failure(__LINE__);
        }

        QVariant result;
        if (!QMetaObject::invokeMethod(
                genDialog, "openSqu", Q_RETURN_ARG(QVariant, result),
                Q_ARG(QVariant, QUrl::fromLocalFile(fixture).toString())) ||
            !result.toBool() || gen_ctrl.pattern().point_count() != FULL_PATTERN_POSITIONS ||
            !gen_ctrl.pattern().get_bit(LAST_PATTERN_POSITION, LAST_DIGITAL_TRACK) ||
            gen_ctrl.pattern().step_us() != INITIAL_PATTERN_STEP_US) {
            return smoke_failure(__LINE__);
        }
        if (!QMetaObject::invokeMethod(
                genDialog, "openSqu", Q_RETURN_ARG(QVariant, result),
                Q_ARG(QVariant, files.filePath("missing.squ"))) ||
            result.toBool() ||
            genDialog->property("fileError").toString().isEmpty() ||
            !gen_ctrl.pattern().get_bit(LAST_PATTERN_POSITION, LAST_DIGITAL_TRACK)) {
            return smoke_failure(__LINE__);
        }
        const auto originalSize = window->size();
        if (!resize_scene(window, TOUCH_KIOSK_VIEWPORT)) {
            return smoke_failure(__LINE__);
        }
        QMetaObject::invokeMethod(genDialog, "open");
        auto* first = genDialog->findChild<QObject*>("generatorFirstPoint");
        auto* last = genDialog->findChild<QObject*>("generatorLastPoint");
        auto* high = genDialog->findChild<QQuickItem*>("generatorSetHigh");
        auto* low = genDialog->findChild<QQuickItem*>("generatorSetLow");
        if (!first || !last || !high || !low) {
            return smoke_failure(__LINE__);
        }
        // The dialog may still be placing itself after opening.
        const auto on_screen = [&](QQuickItem* button) {
            const auto box = button->mapRectToScene(QRectF(0, 0, button->width(), button->height()));
            return button->isVisible() && button->width() > 0 &&
                   QRectF(QPointF(0, 0), QSizeF(window->size())).contains(box);
        };
        if (!QTest::qWaitFor([&] {
                return on_screen(high) && on_screen(low);
            })) {
            return smoke_failure(__LINE__);
        }
        auto* touch = QTest::createTouchDevice();
        const auto tap = [&](QQuickItem* button) {
            settle(window);
            const auto center = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
            QTest::touchEvent(window, touch).press(0, center, window);
            QTest::qWait(35);
            QTest::touchEvent(window, touch).release(0, center, window);
            QTest::qWait(35);
        };
        first->setProperty("value", 1436);
        last->setProperty("value", LAST_PATTERN_POSITION);
        tap(high);
        const auto& edited = gen_ctrl.pattern();
        if (edited.get_bit(1434, 0) || !edited.get_bit(1435, 0) ||
            !edited.get_bit(1438, 0) || edited.get_bit(LAST_PATTERN_POSITION, 0)) {
            return smoke_failure(__LINE__);
        }
        first->setProperty("value", 1437);
        last->setProperty("value", 1438);
        tap(low);
        if (!edited.get_bit(1435, 0) || edited.get_bit(1436, 0) ||
            edited.get_bit(1437, 0) || !edited.get_bit(1438, 0) ||
            !edited.get_bit(LAST_PATTERN_POSITION, LAST_DIGITAL_TRACK) ||
            gen_ctrl.setRange(LAST_PATTERN_POSITION, FULL_PATTERN_POSITIONS, 0, true)) {
            return smoke_failure(__LINE__);
        }
        QMetaObject::invokeMethod(genDialog, "close");
        if (!resize_scene(window, originalSize)) {
            return smoke_failure(__LINE__);
        }
        if (!QMetaObject::invokeMethod(genDialog, "applyStep",
                                       Q_RETURN_ARG(QVariant, result),
                                       Q_ARG(QVariant, QString("50"))) ||
            !result.toBool() || gen_ctrl.pattern().step_us() != EDITED_PATTERN_STEP_US) {
            return smoke_failure(__LINE__);
        }
        if (!QMetaObject::invokeMethod(
                genDialog, "saveSqu", Q_RETURN_ARG(QVariant, result),
                Q_ARG(QVariant, QUrl::fromLocalFile(saved).toString())) ||
            !result.toBool()) {
            return smoke_failure(__LINE__);
        }
        const auto reloaded = generator::DigitalPatternModel::load_squ_file(
            QFileInfo(saved).filesystemFilePath());
        if (!reloaded || reloaded->step_us() != EDITED_PATTERN_STEP_US ||
            !reloaded->get_bit(1435, 0) || reloaded->get_bit(1436, 0) ||
            !reloaded->get_bit(1438, 0) ||
            !reloaded->get_bit(LAST_PATTERN_POSITION, LAST_DIGITAL_TRACK)) {
            return smoke_failure(__LINE__);
        }

        if (scope_ctrl.mode() != 0) {
            return smoke_failure(__LINE__);
        }
        QMetaObject::invokeMethod(genDialog, "open");
        auto* panel = genDialog->findChild<QObject*>("generatorDevicePanelButton");
        auto* upload = genDialog->findChild<QObject*>("uploadGeneratorButton");
        auto* read = genDialog->findChild<QObject*>("readGeneratorButton");
        auto* startGenerator = genDialog->findChild<QObject*>("startGeneratorButton");
        auto* stopGenerator = genDialog->findChild<QObject*>("stopGeneratorButton");
        auto* confirm = genDialog->findChild<QObject*>("confirmGeneratorOutput");
        if (!panel || !upload || !read || !startGenerator || !stopGenerator ||
            !confirm) {
            return smoke_failure(__LINE__);
        }
        panel->setProperty("checked", true);
        app.processEvents();
        if (!QMetaObject::invokeMethod(upload, "clicked") ||
            !scope_ctrl.generator_output().configured()) {
            return smoke_failure(__LINE__);
        }
        const auto backendSummary = genDialog->property("backendSummary").toString();
        if (backendSummary.isEmpty() || !gen_ctrl.setStepUs(75.0) ||
            genDialog->property("backendSummary").toString() != backendSummary ||
            !QMetaObject::invokeMethod(startGenerator, "clicked") ||
            !confirm->property("visible").toBool() || scope_ctrl.generator_output().running()) {
            return smoke_failure(__LINE__);
        }
        if (!QMetaObject::invokeMethod(confirm, "accept") || !scope_ctrl.generator_output().running() ||
            upload->property("enabled").toBool() ||
            !QMetaObject::invokeMethod(stopGenerator, "clicked") || scope_ctrl.generator_output().running()) {
            return smoke_failure(__LINE__);
        }
        if (!gen_ctrl.setBit(LAST_PATTERN_POSITION, LAST_DIGITAL_TRACK, false) ||
            !QMetaObject::invokeMethod(read, "clicked") ||
            !gen_ctrl.pattern().get_bit(LAST_PATTERN_POSITION, LAST_DIGITAL_TRACK)) {
            return smoke_failure(__LINE__);
        }
        panel->setProperty("checked", false);
        QMetaObject::invokeMethod(genDialog, "close");

        if (!gen_ctrl.applyPreset("CKP_60_2")) {
            return smoke_failure(__LINE__);
        }
        gen_ctrl.set_cursor1_percent(0.25);
        gen_ctrl.set_cursor2_percent(0.75);
        QMetaObject::invokeMethod(genDialog, "open");
        for (int i = 0; i < 15; ++i) {
            std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
            app.processEvents();
        }
        QImage grabGen = window->grabWindow();
        if (!grabGen.isNull()) {
            QString gen_latest = "docs/screenshots/QtQuick-Generator-Latest.png";
            QString gen_stamped = QString("docs/screenshots/QtQuick-Generator-%1.png").arg(timestamp);
            grabGen.save(gen_latest);
            grabGen.save(gen_stamped);
        }
        QMetaObject::invokeMethod(genDialog, "close");
        for (int i = 0; i < 4; ++i) {
            app.processEvents();
        }
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-Generator-Latest.png)\n" << std::flush;

    // Passo 10: Modal Menu de Funções (10 Cartões de Acesso Rápido)
    std::cout << "[RUN ] Function Selector Dialog Presentation & Offscreen Grab ... " << std::flush;
    auto* funcDialog = window->findChild<QObject*>("functionDialog");
    if (funcDialog) {
        QMetaObject::invokeMethod(funcDialog, "open");
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
            app.processEvents();
        }
        QImage grabFunc = window->grabWindow();
        if (!grabFunc.isNull()) {
            grabFunc.save("docs/screenshots/QtQuick-FunctionSelector-Latest.png");
        }
        QMetaObject::invokeMethod(funcDialog, "close");
        for (int i = 0; i < 4; ++i) {
            app.processEvents();
        }
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-FunctionSelector-Latest.png)\n" << std::flush;

    // Passo 11: Modal Ferramentas de Análise (FFT, Matemática, X-Y, REF)
    std::cout << "[RUN ] Analysis Tools Dialog Presentation & Offscreen Grab ... " << std::flush;
    auto* analysisDialog = window->findChild<QObject*>("analysisToolsDialog");
    auto* fftWindow = window->findChild<QObject*>("fftWindowSelector");
    auto* fftScale = window->findChild<QObject*>("fftScaleSelector");
    auto* deskew = window->findChild<QObject*>("xyDeskewSelector");
    const auto savedDeskew = scope_ctrl.xy().deskew_seconds();
    scope_ctrl.xy().set_deskew_seconds(-100e-9);
    if (!deskew || deskew->property("currentText").toString() != "-100 ns" ||
        !QMetaObject::invokeMethod(deskew, "activated", Q_ARG(int, 3)) ||
        scope_ctrl.xy().deskew_seconds() != 200e-9 ||
        deskew->property("currentText").toString() != "+200 ns") {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.xy().set_deskew_seconds(1.5e-6);
    if (deskew->property("currentIndex").toInt() != -1 ||
        !deskew->property("displayText").toString().startsWith("1500")) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.xy().set_deskew_seconds(savedDeskew);
    const auto savedWindow = scope_ctrl.spectrum().window();
    const auto savedScale = scope_ctrl.spectrum().scale();
    if (!fftWindow || !fftScale) {
        return smoke_failure(__LINE__);
    }
    using dsp::FftScaleType;
    using dsp::FftWindowType;
    const std::pair<FftWindowType, const char*> windows[] = {
        {FftWindowType::Rectangular, "Retangular"}, {FftWindowType::Hanning, "Hanning"},
        {FftWindowType::Hamming, "Hamming"}, {FftWindowType::Blackman, "Blackman"},
        {FftWindowType::Bartlett, "Bartlett"}, {FftWindowType::Flattop, "Flat-Top"},
    };
    const std::pair<FftScaleType, const char*> scales[] = {
        {FftScaleType::Linear, "Pico (V)"}, {FftScaleType::Decibels, "Pico (dB re 1 V)"},
        {FftScaleType::DecibelsRms, "RMS (dBV)"}, {FftScaleType::LinearRms, "RMS (V)"},
    };
    int choice = 0;
    for (const auto& [expected, label] : windows) {
        if (!QMetaObject::invokeMethod(fftWindow, "activated",
                                       Q_ARG(int, choice)) ||
            scope_ctrl.spectrum().window() != static_cast<int>(expected) ||
            fftWindow->property("currentText").toString() !=
                QLatin1String(label)) {
            return smoke_failure(__LINE__);
        }
        ++choice;
    }
    choice = 0;
    for (const auto& [expected, label] : scales) {
        if (!QMetaObject::invokeMethod(fftScale, "activated",
                                       Q_ARG(int, choice)) ||
            scope_ctrl.spectrum().scale() != static_cast<int>(expected) ||
            fftScale->property("currentText").toString() !=
                QLatin1String(label)) {
            return smoke_failure(__LINE__);
        }
        ++choice;
    }
    scope_ctrl.spectrum().set_window(savedWindow);
    scope_ctrl.spectrum().set_scale(savedScale);
    if (analysisDialog) {
        QMetaObject::invokeMethod(analysisDialog, "open");
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
            app.processEvents();
        }
        QImage grabAnalysis = window->grabWindow();
        if (!grabAnalysis.isNull()) {
            grabAnalysis.save("docs/screenshots/QtQuick-AnalysisTools-Latest.png");
        }
        QMetaObject::invokeMethod(analysisDialog, "close");
        for (int i = 0; i < 4; ++i) {
            app.processEvents();
        }
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-AnalysisTools-Latest.png)\n" << std::flush;

    // Passo 12: Visualização de Curvas Analíticas (MATH, REF e Lissajous X-Y no Scene Graph)
    std::cout << "[RUN ] Analytical Traces (MATH, REF, Lissajous X-Y) Verification ... " << std::flush;
    scope_ctrl.reference().set_enabled(true);
    scope_ctrl.reference().capture(0);
    scope_ctrl.math().set_enabled(true);
    scope_ctrl.math().set_operator(0); // A + B
    scope_ctrl.math().set_channel_a(0);
    scope_ctrl.math().set_channel_b(1);
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
        app.processEvents();
    }
    QImage grabMathRef = window->grabWindow();
    if (!grabMathRef.isNull()) {
        grabMathRef.save("docs/screenshots/QtQuick-Math-Ref-Traces.png");
    }

    // Ativa Modo X-Y (Lissajous)
    scope_ctrl.xy().set_enabled(true);
    scope_ctrl.xy().set_channel_x(0);
    scope_ctrl.xy().set_channel_y(1);
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
        app.processEvents();
    }
    QImage grabXy = window->grabWindow();
    if (!grabXy.isNull()) {
        grabXy.save("docs/screenshots/QtQuick-Lissajous-Latest.png");
    }
    scope_ctrl.xy().set_enabled(false);
    scope_ctrl.math().set_enabled(false);
    scope_ctrl.reference().set_enabled(false);
    for (int i = 0; i < 4; ++i) {
        app.processEvents();
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-Lissajous-Latest.png)\n" << std::flush;

    // Passo 13: Modal de Sessão & Preferências
    std::cout << "[RUN ] Session Management Dialog Presentation & Offscreen Grab ... " << std::flush;
    auto* sessionDialog = window->findChild<QObject*>("sessionDialog");
    if (sessionDialog) {
        QMetaObject::invokeMethod(sessionDialog, "open");
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
            app.processEvents();
        }
        QImage grabSession = window->grabWindow();
        if (!grabSession.isNull()) {
            grabSession.save("docs/screenshots/QtQuick-Session-Latest.png");
        }
        const QTemporaryDir sessionDir;
        auto* saveDialog = sessionDialog->findChild<QObject*>("saveSessionFileDialog");
        auto* restoreDialog = sessionDialog->findChild<QObject*>("restoreSessionFileDialog");
        if (!sessionDir.isValid() || !saveDialog || !restoreDialog) {
            return smoke_failure(__LINE__);
        }

        const auto acceptFile = [](QObject* dialog, const QString& path) {
            return dialog->setProperty("selectedFile", QUrl::fromLocalFile(path)) &&
                QMetaObject::invokeMethod(dialog, "accepted");
        };
        const auto sessionPath = sessionDir.filePath(QStringLiteral("sessão 測試 #%.json"));
        const auto originalScale = scope_ctrl.getChannelVoltDiv(0);
        if (!acceptFile(saveDialog, sessionPath) ||
            sessionDialog->property("fileError").toBool() ||
            !QFile::exists(sessionPath)) {
            std::cerr << "Session dialog did not save the configuration\n";
            return smoke_failure(__LINE__);
        }

        scope_ctrl.setChannelVoltDiv(0, originalScale == 5.0 ? 2.0 : 5.0);
        if (!acceptFile(restoreDialog, sessionPath) ||
            sessionDialog->property("fileError").toBool() ||
            scope_ctrl.getChannelVoltDiv(0) != originalScale) {
            std::cerr << "Session dialog did not restore the saved scale\n";
            return smoke_failure(__LINE__);
        }

        const auto corruptPath = sessionDir.filePath("corrupt.json");
        QFile corrupt(corruptPath);
        if (!corrupt.open(QIODevice::WriteOnly) || corrupt.write("{") != 1) {
            return smoke_failure(__LINE__);
        }
        corrupt.close();
        if (!acceptFile(restoreDialog, corruptPath) ||
            !sessionDialog->property("fileError").toBool() ||
            sessionDialog->property("fileStatus").toString().isEmpty() ||
            scope_ctrl.getChannelVoltDiv(0) != originalScale) {
            std::cerr << "Session dialog did not report the corrupt file without changing the configuration\n";
            return smoke_failure(__LINE__);
        }
        const auto setPath = sessionDir.filePath(QStringLiteral("ajustes #%.SET"));
        constexpr char signature[] = "H\0T\0K\0-\0D\0S\0O\0";
        QByteArray setup(0x24 + 30 + 7 * 4, '\0');
        std::copy_n(signature, sizeof(signature) - 1, setup.data());
        setup[0x24] = 1;
        setup[0x28] = 6;
        setup[0x2a] = 1;
        setup[0x2c] = 7;
        setup[0x2e] = 1;
        setup[0x32] = 1;
        QFile setFile(setPath);
        if (!setFile.open(QIODevice::WriteOnly) ||
            setFile.write(setup) != setup.size()) {
            return smoke_failure(__LINE__);
        }
        setFile.close();
        const auto secondScale = scope_ctrl.getChannelVoltDiv(1);
        scope_ctrl.setChannelActive(0, false);
        scope_ctrl.setChannelActive(1, true);
        if (!acceptFile(restoreDialog, setPath) ||
            sessionDialog->property("fileError").toBool() ||
            scope_ctrl.getChannelVoltDiv(0) != 100.0 ||
            scope_ctrl.getChannelUnit(0) != "A" ||
            !scope_ctrl.isChannelInverted(0) ||
            scope_ctrl.getChannelVoltDiv(1) != secondScale ||
            !scope_ctrl.isChannelActive(0) || scope_ctrl.isChannelActive(1) ||
            !sessionDialog->property("fileStatus")
                 .toString()
                 .contains("acoplamento e o limite de banda")) {
            return smoke_failure(__LINE__);
        }

        if (!setFile.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            setFile.write(setup.left(0x30)) != 0x30) {
            return smoke_failure(__LINE__);
        }
        setFile.close();
        if (!acceptFile(restoreDialog, setPath) ||
            !sessionDialog->property("fileError").toBool() ||
            scope_ctrl.getChannelVoltDiv(0) != 100.0 ||
            scope_ctrl.getChannelUnit(0) != "A") {
            return smoke_failure(__LINE__);
        }
        if (!acceptFile(restoreDialog, sessionPath) ||
            sessionDialog->property("fileError").toBool()) {
            return smoke_failure(__LINE__);
        }
        QMetaObject::invokeMethod(sessionDialog, "close");
        for (int i = 0; i < 4; ++i) {
            app.processEvents();
        }
    } else {
        return smoke_failure(__LINE__);
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-Session-Latest.png)\n" << std::flush;

    // Passo 14: Modal de Relatório e Exportação Técnica
    std::cout << "[RUN ] Report Export Dialog Presentation & Offscreen Grab ... " << std::flush;
    auto* reportDialog = window->findChild<QObject*>("reportExportDialog");
    if (reportDialog) {
        QMetaObject::invokeMethod(reportDialog, "open");
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
            app.processEvents();
        }
        QImage grabReport = window->grabWindow();
        if (!grabReport.isNull()) {
            grabReport.save("docs/screenshots/QtQuick-ReportExport-Latest.png");
        }
        const QTemporaryDir exportDir;
        auto* destination = reportDialog->findChild<QObject*>("reportDestinationDialog");
        auto* format = reportDialog->findChild<QObject*>("reportFormat");
        auto* selection = reportDialog->findChild<QObject*>("reportUseTimeSelection");
        if (!exportDir.isValid() || !destination || !format || !selection) {
            return smoke_failure(__LINE__);
        }

        const auto oldCursorMode = scope_ctrl.cursors().mode();
        const auto oldCursor1 = scope_ctrl.cursors().time1();
        const auto oldCursor2 = scope_ctrl.cursors().time2();
        const bool wasRunning = scope_ctrl.is_running();
        if (wasRunning) {
            scope_ctrl.stop();
        }
        constexpr double EXPORT_FIXTURE_RATE_HZ = 1000.0;
        constexpr double SELECTION_START_S = 0.0015;
        constexpr double SELECTION_END_S = 0.0035;
        constexpr double EMPTY_SELECTION_START_S = 0.020;
        constexpr double EMPTY_SELECTION_END_S = 0.030;
        constexpr int CSV_FORMAT_INDEX = 4;
        core::SampleBatch exportBatch;
        exportBatch.sample_rate_hz = EXPORT_FIXTURE_RATE_HZ;
        exportBatch.channels[0] = {1.0F, 2.0F, 3.0F, 4.0F, 5.0F};
        scope_ctrl.update_channel_measurements(exportBatch);
        scope_ctrl.cursors().set_mode(1);
        scope_ctrl.cursors().set_time1(SELECTION_START_S);
        scope_ctrl.cursors().set_time2(SELECTION_END_S);

        const auto targetPath = exportDir.filePath(QStringLiteral("recorte 測試 #%.csv"));
        if (!format->setProperty("currentIndex", CSV_FORMAT_INDEX) ||
            !selection->property("enabled").toBool() ||
            !selection->setProperty("checked", true) ||
            !destination->setProperty("selectedFile",
                                      QUrl::fromLocalFile(targetPath)) ||
            !QMetaObject::invokeMethod(destination, "accepted")) {
            return smoke_failure(__LINE__);
        }
        QFile exported(targetPath);
        if (!exported.open(QIODevice::ReadOnly)) {
            return smoke_failure(__LINE__);
        }
        const auto expectedCsv = exported.readAll();
        exported.close();
        if (expectedCsv != "Time_s,CH1_V\n0.002000000,3.000000\n0.003000000,4.000000\n") {
            std::cerr << "Report dialog did not export exactly the cursor interval\n";
            return smoke_failure(__LINE__);
        }

        if (!QMetaObject::invokeMethod(reportDialog, "open")) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.cursors().set_time1(EMPTY_SELECTION_START_S);
        scope_ctrl.cursors().set_time2(EMPTY_SELECTION_END_S);
        if (!selection->setProperty("checked", true) ||
            !QMetaObject::invokeMethod(destination, "accepted") ||
            !reportDialog->property("visible").toBool() ||
            !reportDialog->property("exportError").toString().contains("não contém amostras")) {
            std::cerr << "Report dialog did not display the empty interval error\n";
            return smoke_failure(__LINE__);
        }
        if (!exported.open(QIODevice::ReadOnly) || exported.readAll() != expectedCsv) {
            std::cerr << "Failed export changed the existing CSV\n";
            return smoke_failure(__LINE__);
        }
        exportBatch.time_quality = core::TimeQuality::Unknown;
        scope_ctrl.update_channel_measurements(exportBatch);
        if (selection->property("enabled").toBool()) {
            return smoke_failure(__LINE__);
        }
        const auto unknownTimeCsv = exportDir.filePath(QStringLiteral("sample-index.csv"));
        if (!scope_ctrl.exportData(unknownTimeCsv) ||
            scope_ctrl.exportData(unknownTimeCsv, "csv", 0.001, 0.003) ||
            !scope_ctrl.lastReportExportError().contains(
                "taxa de amostragem conhecida")) {
            return smoke_failure(__LINE__);
        }
        QFile sampleIndexCsv(unknownTimeCsv);
        if (!sampleIndexCsv.open(QIODevice::ReadOnly) ||
            sampleIndexCsv.readLine().trimmed() != "SampleIndex,CH1_V") {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.cursors().set_time1(oldCursor1);
        scope_ctrl.cursors().set_time2(oldCursor2);
        scope_ctrl.cursors().set_mode(oldCursorMode);
        if (wasRunning) {
            scope_ctrl.start();
        }
        QMetaObject::invokeMethod(reportDialog, "close");
        for (int i = 0; i < 4; ++i) {
            app.processEvents();
        }
    } else {
        return smoke_failure(__LINE__);
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-ReportExport-Latest.png)\n" << std::flush;

    // Passo 15: Modal de Preferências & Aparência (G35)
    std::cout << "[RUN ] Preferences Dialog Presentation & Offscreen Grab ... " << std::flush;
    auto* prefDialog = window->findChild<QObject*>("preferencesDialog");
    if (prefDialog) {
        QMetaObject::invokeMethod(prefDialog, "open");
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
            app.processEvents();
        }
        QImage grabPref = window->grabWindow();
        if (!grabPref.isNull()) {
            grabPref.save("docs/screenshots/QtQuick-Preferences.png");
        }
        auto* intensity = prefDialog->findChild<QObject*>("gridIntensitySlider");
        const auto oldIntensity = scope_ctrl.preferences().grid_intensity();
        scope_ctrl.preferences().set_grid_intensity(0.37);
        if (!intensity ||
            std::abs(intensity->property("value").toDouble() - 0.37) > 1e-6) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.preferences().set_grid_intensity(oldIntensity);
        auto* budgetCombo = prefDialog->findChild<QObject*>("historyBudgetCombo");
        if (budgetCombo) {
            const auto oldBudget = scope_ctrl.history_budget_bytes();
            scope_ctrl.set_history_budget_bytes(64 * 1024 * 1024);
            if (scope_ctrl.history_budget_bytes() != 64 * 1024 * 1024) {
                return smoke_failure(__LINE__);
            }
            scope_ctrl.set_history_budget_bytes(oldBudget);
        }
        QMetaObject::invokeMethod(prefDialog, "close");
        for (int i = 0; i < 4; ++i) {
            app.processEvents();
        }
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-Preferences.png)\n" << std::flush;

    // Passo 16: Troca Dinâmica de Temas e Paletas Adaptativas (G35)
    std::cout << "[RUN ] Dynamic Theme Switching & Palette Contrast (Light & High Contrast) ... " << std::flush;
    scope_ctrl.preferences().set_theme("light");
    for (int i = 0; i < 12; ++i) {
        std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
        app.processEvents();
    }
    QImage grabLight = window->grabWindow();
    if (!grabLight.isNull()) {
        grabLight.save("docs/screenshots/QtQuick-Theme-Light.png");
    }

    scope_ctrl.preferences().set_theme("high_contrast");
    for (int i = 0; i < 12; ++i) {
        std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
        app.processEvents();
    }
    QImage grabHc = window->grabWindow();
    if (!grabHc.isNull()) {
        grabHc.save("docs/screenshots/QtQuick-Theme-HighContrast.png");
    }

    scope_ctrl.preferences().set_theme("automotive_dark");
    for (int i = 0; i < 4; ++i) {
        app.processEvents();
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-Theme-Light.png e HighContrast.png)\n" << std::flush;

    // Passo 17: Estilos e Intensidade da Grade (Crosshairs, Dashed, Dotted, Solid)
    std::cout << "[RUN ] Configurable Reticle Grid Styles & Intensity ... " << std::flush;
    scope_ctrl.preferences().set_grid_style("crosshairs");
    scope_ctrl.preferences().set_grid_intensity(0.85);
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
        app.processEvents();
    }
    QImage grabCrosshairs = window->grabWindow();
    if (!grabCrosshairs.isNull()) {
        grabCrosshairs.save("docs/screenshots/QtQuick-Grid-Crosshairs.png");
    }

    scope_ctrl.preferences().set_grid_style("dashed");
    for (int i = 0; i < 4; ++i) {
        app.processEvents();
    }
    scope_ctrl.preferences().set_grid_style("dotted");
    for (int i = 0; i < 4; ++i) {
        app.processEvents();
    }
    scope_ctrl.preferences().set_grid_style("solid");
    scope_ctrl.preferences().set_grid_intensity(0.60);
    for (int i = 0; i < 4; ++i) {
        app.processEvents();
    }
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-Grid-Crosshairs.png)\n" << std::flush;

    // Passo 18: Internacionalização e Separador Decimal (pt-BR vs en-US)
    std::cout << "[RUN ] I18n and Decimal Separator Verification ... " << std::flush;
    scope_ctrl.preferences().set_language("pt-BR");
    app.processEvents();
    QString ptMeas = scope_ctrl.getMeasurement(0, "vpp");
    if (!ptMeas.contains(",") && ptMeas != "---") {
        std::cerr << "FAIL: pt-BR locale should format decimal values with comma, got: " << ptMeas.toStdString() << "\n";
        return smoke_failure(__LINE__);
    }

    scope_ctrl.preferences().set_language("en-US");
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(EVENT_PUMP_INTERVAL);
        app.processEvents();
    }
    QString enMeas = scope_ctrl.getMeasurement(0, "vpp");
    if (!enMeas.contains(".") && enMeas != "---") {
        std::cerr << "FAIL: en-US locale should format decimal values with dot, got: " << enMeas.toStdString() << "\n";
        return smoke_failure(__LINE__);
    }
    QImage grabEnglish = window->grabWindow();
    if (!grabEnglish.isNull()) {
        grabEnglish.save("docs/screenshots/QtQuick-Language-English.png");
    }

    scope_ctrl.preferences().set_language("pt-BR");
    for (int i = 0; i < 4; ++i) {
        app.processEvents();
    }
    std::cout << "OK (pt-BR: '" << ptMeas.toStdString() << "', en-US: '" << enMeas.toStdString() << "')\n" << std::flush;

    if (!resize_scene(window, TOUCH_KIOSK_VIEWPORT)) {
        return smoke_failure(__LINE__);
    }
    for (int i = 0; i < 30; ++i) {
        app.processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        auto* p = window->findChild<QQuickItem*>("channelPanel");
        if (window->size() == TOUCH_KIOSK_VIEWPORT && p && p->height() <= 420) {
            break;
        }
    }
    // Forçar ciclo de polish/layout e sincronização completa do Scene Graph
    window->grabWindow();
    for (int i = 0; i < 5; ++i) {
        app.processEvents();
    }

    auto* zoomIn = window->findChild<QQuickItem*>("zoomInButton");
    auto* wave = window->findChild<QQuickItem*>("waveformItem");
    auto* panel = window->findChild<QQuickItem*>("channelPanel");

    if (window->size() != TOUCH_KIOSK_VIEWPORT) {
        std::cerr << "FAIL: compact control layout - window size mismatch (expected 800x480, got "
                  << window->width() << "x" << window->height() << ")\n";
        return smoke_failure(__LINE__);
    }
    if (!zoomIn || !zoomIn->isVisible() || zoomIn->height() < MIN_TOUCH_TARGET_PX) {
        std::cerr << "FAIL: compact control layout - zoomInButton missing, invisible, or touch height < "
                  << MIN_TOUCH_TARGET_PX << " (h="
                  << (zoomIn ? zoomIn->height() : 0) << ")\n";
        return smoke_failure(__LINE__);
    }
    if (!wave) {
        std::cerr << "FAIL: compact control layout - waveformItem not found\n";
        return smoke_failure(__LINE__);
    }
    if (!panel) {
        std::cerr << "FAIL: compact control layout - channelPanel not found\n";
        return smoke_failure(__LINE__);
    }
    if (panel->property("contentHeight").toReal() <= panel->height()) {
        std::cerr << "FAIL: compact control layout - channelPanel contentHeight ("
                  << panel->property("contentHeight").toReal()
                  << ") <= panel height (" << panel->height() << ")\n";
        return smoke_failure(__LINE__);
    }
#ifdef QT_TESTLIB_LIB
    scope_ctrl.stop();
    // With the traces hidden, the projected band changes only when the trigger line enters it.
    for (int ch = 0; ch < 8; ++ch) {
        scope_ctrl.setChannelActive(ch, false);
    }
    scope_ctrl.set_trigger_channel(7);
    scope_ctrl.setChannelVoltDiv(7, 0.5);
    scope_ctrl.setChannelOffset(7, 0.25);
    scope_ctrl.set_trigger_level(20.0);
    const auto triggerBand = wave->mapRectToScene(QRectF(wave->width() * 0.15,
        wave->height() * 0.25 - 2, wave->width() * 0.5, 4));
    auto triggerPixels = [&] {
        const auto frame = window->grabWindow();
        const auto dpr = frame.devicePixelRatio();
        return frame.copy(QRectF(triggerBand.topLeft() * dpr, triggerBand.size() * dpr).toAlignedRect());
    };
    const auto offscreen = triggerPixels();
    scope_ctrl.set_trigger_level(1.25);
    if (offscreen.isNull() || offscreen == triggerPixels()) {
        std::cerr << "FAIL: trigger line missing at CH8 projected voltage\n";
        return smoke_failure(__LINE__);
    }
    scope_ctrl.set_trigger_channel(0);
    scope_ctrl.set_trigger_level(0);
    scope_ctrl.setChannelActive(0, true);
    // Compare the marker against the expected zero-voltage row on a frozen trace.
    for (int ch = 1; ch < 8; ++ch) {
        scope_ctrl.setChannelActive(ch, false);
    }
    scope_ctrl.setChannelVoltDiv(0, 2.0);
    for (double offset : {-2.0, 2.0}) {
        scope_ctrl.setChannelOffset(0, offset);
        const qreal zeroY = wave->height() * (0.5 + offset / 16.0);
        const auto region = wave->mapRectToScene(QRectF(1, zeroY - 5, 10, 10));
        auto markerImage = [&] {
            const auto image = window->grabWindow();
            const auto dpr = image.devicePixelRatio();
            return image.copy(QRectF(region.topLeft() * dpr, region.size() * dpr).toAlignedRect());
        };
        wave->setProperty("showGroundMarkers", false);
        const auto hidden = markerImage();
        wave->setProperty("showGroundMarkers", true);
        if (hidden.isNull() || hidden == markerImage()) {
            std::cerr << "FAIL: missing ground marker at projected zero volts\n";
            return smoke_failure(__LINE__);
        }
    }
    scope_ctrl.setChannelOffset(0, 0);
    auto* touchscreen = QTest::createTouchDevice();
    auto* kioskToggle = window->findChild<QQuickItem*>("kioskToggleButton");
    if (!kioskToggle || !kioskToggle->isVisible() || kioskToggle->height() < MIN_TOUCH_TARGET_PX) {
        std::cerr << "FAIL: kiosk control unavailable in compact layout\n";
        return smoke_failure(__LINE__);
    }
    const auto compactSize = window->size();
    const auto compactZoomRect = zoomIn->mapRectToScene(zoomIn->boundingRect());
    const auto tapKioskToggle = [&] {
        const auto center = kioskToggle->mapToScene(
            QPointF(kioskToggle->width() / 2, kioskToggle->height() / 2)).toPoint();
        QTest::touchEvent(window, touchscreen).press(0, center, window);
        QTest::touchEvent(window, touchscreen).release(0, center, window);
    };
    tapKioskToggle();
    if (!QTest::qWaitFor([&] { return window->visibility() == QWindow::FullScreen; })) {
        std::cerr << "FAIL: touch did not enter kiosk mode\n";
        return smoke_failure(__LINE__);
    }
    tapKioskToggle();
    // Windowed visibility can change before the compositor restores the compact geometry.
    if (!QTest::qWaitFor([&] {
        return window->visibility() == QWindow::Windowed && window->isExposed() &&
            window->size() == compactSize && zoomIn->isVisible() &&
            zoomIn->mapRectToScene(zoomIn->boundingRect()) == compactZoomRect;
    })) {
        std::cerr << "FAIL: touch did not restore the exposed compact layout\n";
        return smoke_failure(__LINE__);
    }
    const auto initialZoom = wave->property("zoom").toDouble();
    // Compare only the interior of the frozen waveform, excluding controls.
    const auto interior = wave->mapRectToScene(wave->boundingRect()).adjusted(32, 12, -110, -12);
    auto traceImage = [&] {
        auto image = window->grabWindow();
        const auto dpr = image.devicePixelRatio();
        return image.copy(QRectF(interior.topLeft() * dpr, interior.size() * dpr).toAlignedRect());
    };
    const auto beforeZoom = traceImage();
    const auto center = zoomIn->mapToScene(zoomIn->boundingRect().center()).toPoint();
    QTest::touchEvent(window, touchscreen).press(0, center, window);
    const bool zoomPressed = QTest::qWaitFor(
        [&] { return zoomIn->property("pressed").toBool(); }, TOUCH_PRESS_TIMEOUT_MS);
    QTest::touchEvent(window, touchscreen).release(0, center, window);
    if (!zoomPressed || !QTest::qWaitFor([&] { return wave->property("zoom").toDouble() > initialZoom; })) {
        std::cerr << "FAIL: touchscreen zoom button (press delivered=" << zoomPressed << ")\n";
        return smoke_failure(__LINE__);
    }
    const auto afterZoom = traceImage();
    if (beforeZoom.isNull() || beforeZoom == afterZoom) {
        std::cerr << "FAIL: zoom did not change the rendered trace\n";
        return smoke_failure(__LINE__);
    }
    wave->setProperty("pan", 0.2);
    if (traceImage() == afterZoom) {
        std::cerr << "FAIL: pan did not change the rendered trace\n";
        return smoke_failure(__LINE__);
    }
    // A double tap on the trace restores the full view. The pan MouseArea holds
    // the touch grab, so the reset must come from it (a TapHandler on the
    // parent never saw the second tap on the Pi's touchscreen).
    const auto traceCenter = interior.center().toPoint();
    for (int tap = 0; tap < 2; ++tap) {
        QTest::touchEvent(window, touchscreen).press(0, traceCenter, window);
        QTest::touchEvent(window, touchscreen).release(0, traceCenter, window);
        QTest::qWait(60);
    }
    if (!QTest::qWaitFor([&] {
            return wave->property("zoom").toDouble() == 1.0 && wave->property("pan").toDouble() == 0.0;
        })) {
        std::cerr << "FAIL: double tap did not reset zoom and pan (zoom=" << wave->property("zoom").toDouble()
                  << " pan=" << wave->property("pan").toDouble() << ")\n";
        return smoke_failure(__LINE__);
    }
    wave->setProperty("zoom", initialZoom);
    if (traceImage() != beforeZoom) {
        std::cerr << "FAIL: full trace did not return after resetting zoom\n";
        return smoke_failure(__LINE__);
    }
    const auto from = panel->mapToScene(QPointF(panel->width()/2, panel->height()-24)).toPoint();
    const auto initialScroll = panel->property("contentY").toDouble();
    QTest::touchEvent(window, touchscreen).press(0, from, window);
    for (int step = 1; step <= 6; ++step) {
        QTest::touchEvent(window, touchscreen).move(0, from - QPoint(0, step*25), window);
        QTest::qWait(15);
    }
    QTest::touchEvent(window, touchscreen).release(0, from - QPoint(0,150), window);
    if (!QTest::qWaitFor([&] { return panel->property("contentY").toDouble() > initialScroll; }, 500)) {
        std::cerr << "FAIL: channel controls did not scroll on touch (start="
                  << initialScroll << ", end=" << panel->property("contentY").toDouble()
                  << ", viewport=" << panel->height()
                  << ", content=" << panel->property("contentHeight").toDouble()
                  << ", gesture origin=" << from.x() << ',' << from.y() << ")\n";
        return smoke_failure(__LINE__);
    }
    auto* dialog = window->findChild<QObject*>("serviceConfig");
    if (!dialog || !QMetaObject::invokeMethod(dialog, "open")) {
        return smoke_failure(__LINE__);
    }
    QTest::qWait(150);
    auto* segmentTime = dialog->findChild<QQuickItem*>("recordingSegmentTime");
    if (!segmentTime || segmentTime->height() < MIN_TOUCH_TARGET_PX ||
        segmentTime->property("value").toInt() != 0) {
        return smoke_failure(__LINE__);
    }
    const auto increaseTime = segmentTime->mapToScene(
        QPointF(segmentTime->width() - 22, segmentTime->height() / 2)).toPoint();
    QTest::touchEvent(window, touchscreen).press(0, increaseTime, window);
    QTest::touchEvent(window, touchscreen).release(0, increaseTime, window);
    if (!QTest::qWaitFor([&] { return segmentTime->property("value").toInt() == 1; })) {
        std::cerr << "FAIL: touch did not increment the recording segment duration\n";
        return smoke_failure(__LINE__);
    }
    auto* configScroll = dialog->findChild<QQuickItem*>("serviceConfigScroll");
    auto* flushInterval = dialog->findChild<QQuickItem*>("recordingFlush");
    if (!configScroll || !flushInterval || flushInterval->height() < MIN_TOUCH_TARGET_PX) {
        return smoke_failure(__LINE__);
    }
    const auto flushVisible = [&] {
        const auto center = flushInterval->mapToItem(configScroll, flushInterval->boundingRect().center());
        return center.y() >= 0 && center.y() < configScroll->height();
    };
    if (flushVisible()) {
        return smoke_failure(__LINE__);
    }
    const auto dragStart = configScroll->mapToScene(QPointF(8, configScroll->height() - 20)).toPoint();
    const int dragDistance = int(configScroll->height()) - 40;
    for (int drag = 0; drag < 4 && !flushVisible(); ++drag) {
        QTest::touchEvent(window, touchscreen).press(0, dragStart, window);
        for (int step = 1; step <= 6; ++step) {
            QTest::touchEvent(window, touchscreen).move(0, dragStart - QPoint(0, step * dragDistance / 6), window);
            QTest::qWait(15);
        }
        QTest::touchEvent(window, touchscreen).release(0, dragStart - QPoint(0, dragDistance), window);
        if (!QTest::qWaitFor(
                [&] { return !configScroll->property("moving").toBool(); },
                1500)) {
            return smoke_failure(__LINE__);
        }
    }
    if (!flushVisible()) {
        return smoke_failure(__LINE__);
    }
    const auto increaseFlush = flushInterval->mapToScene(
        QPointF(flushInterval->width() - 22, flushInterval->height() / 2)).toPoint();
    QTest::touchEvent(window, touchscreen).press(0, increaseFlush, window);
    QTest::touchEvent(window, touchscreen).release(0, increaseFlush, window);
    if (!QTest::qWaitFor([&] { return flushInterval->property("value").toInt() == 50; })) {
        std::cerr << "FAIL: touch did not increment the periodic flush interval\n";
        return smoke_failure(__LINE__);
    }
    if (!configScroll->setProperty("contentY", 0)) {
        return smoke_failure(__LINE__);
    }
    auto* inputs = dialog->findChild<QQuickItem*>("serviceInputs");
    if (!inputs) {
        return smoke_failure(__LINE__);
    }
    for (auto* input : inputs->childItems()) {
        if (input->objectName() != "serviceInput8") {
            continue;
        }
        const auto pos = input->mapToScene(input->boundingRect().center()).toPoint();
        QTest::touchEvent(window, touchscreen).press(0, pos, window);
        QTest::touchEvent(window, touchscreen).release(0, pos, window);
        app.processEvents();
    }
    if (dialog->property("selectedMask").toInt() != 128) {
        std::cerr << "FAIL: CH8 touch selection did not update the service mask\n";
        return smoke_failure(__LINE__);
    }
    auto* device = dialog->findChild<QObject*>("serviceAcquisitionDevice");
    auto* mode = dialog->findChild<QObject*>("serviceAcquisitionMode");
    auto* rate = dialog->findChild<QObject*>("serviceAcquisitionRate");
    auto* raw = dialog->findChild<QQuickItem*>("serviceRawStorage");
    if (!device || !mode || !rate || !raw || raw->isVisible()) {
        return smoke_failure(__LINE__);
    }
    device->setProperty("currentIndex", 1);
    QMetaObject::invokeMethod(device, "activated", Q_ARG(int, 1));
    // Wait for the newly visible USB controls to be laid out before hit testing.
    if (!QTest::qWaitFor([&] { return raw->width() > 0 && raw->height() >= MIN_TOUCH_TARGET_PX; })) {
        std::cerr << "FAIL: USB storage selector did not acquire touch geometry\n";
        return smoke_failure(__LINE__);
    }
    auto* source = dialog->findChild<QQuickItem*>("serviceTriggerSource");
    auto* position = dialog->findChild<QQuickItem*>("servicePreTrigger");
    auto* level = dialog->findChild<QQuickItem*>("serviceTriggerLevel");
    if (!level || !level->isVisible() || level->height() < MIN_TOUCH_TARGET_PX) {
        return smoke_failure(__LINE__);
    }
    level->setProperty("text", "-");
    if (dialog->property("canApply").toBool()) {
        return smoke_failure(__LINE__);
    }
    level->setProperty("text", "-0,4");
    if (!dialog->property("canApply").toBool() ||
        level->property("volts").toDouble() != -0.4) {
        return smoke_failure(__LINE__);
    }
    if (!position || !position->isVisible() ||
        position->property("value").toInt() != 50) {
        return smoke_failure(__LINE__);
    }
    const auto initialRate = rate->property("currentValue").toInt();
    if (initialRate <= 0 || !position->isEnabled()) {
        return smoke_failure(__LINE__);
    }
    auto* peakNotice = dialog->findChild<QQuickItem*>("peakRateNotice");
    if (!peakNotice || peakNotice->isVisible()) {
        return smoke_failure(__LINE__);
    }
    const int initialRateRow = rate->property("currentIndex").toInt();
    rate->setProperty("currentIndex", 0);
    if (!peakNotice->isVisible()) {
        return smoke_failure(__LINE__);
    }
    rate->setProperty("currentIndex", initialRateRow);
    if (peakNotice->isVisible()) {
        return smoke_failure(__LINE__);
    }
    position->setProperty("value", 37);
    QMetaObject::invokeMethod(position, "valueModified");
    if (rate->property("count").toInt() != 9 ||
        rate->property("currentValue").toInt() != initialRate) {
        return smoke_failure(__LINE__);
    }
    position->setProperty("value", 50);
    QMetaObject::invokeMethod(position, "valueModified");
    rate->setProperty("currentIndex", 0);
    if (rate->property("count").toInt() != 10 || position->isEnabled()) {
        return smoke_failure(__LINE__);
    }
    if (!raw->isVisible()) {
        return smoke_failure(__LINE__);
    }
    const auto rawPos = raw->mapToScene(raw->boundingRect().center()).toPoint();
    QTest::touchEvent(window, touchscreen).press(0, rawPos, window);
    QTest::touchEvent(window, touchscreen).release(0, rawPos, window);
    app.processEvents();
    if (!raw->property("checked").toBool()) {
        std::cerr << "FAIL: touch did not select raw storage at " << rawPos.x() << ',' << rawPos.y() << '\n';
        return smoke_failure(__LINE__);
    }
    if (!source || !source->isVisible() ||
        source->property("count").toInt() != 2) {
        return smoke_failure(__LINE__);
    }
    QMetaObject::invokeMethod(source, "activated", Q_ARG(int, 1));
    if (dialog->property("triggerChannel").toInt() != 8) {
        return smoke_failure(__LINE__);
    }
    dialog->setProperty("selectedMask", 1);
    if (dialog->property("triggerChannel").toInt() != 0) {
        return smoke_failure(__LINE__);
    }
    mode->setProperty("currentIndex", 1);
    QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 1));
    if (source->isVisible() || position->isVisible() || level->isVisible() || rate->property("count").toInt() != 3 || rate->property("currentValue").toInt() != 8) {
        std::cerr << "FAIL: Roll rate selector lost the USB rate index\n";
        return smoke_failure(__LINE__);
    }
    mode->setProperty("currentIndex", 2);
    QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 2));
    if (rate->property("count").toInt() != 1 || rate->property("currentValue").toInt() != 10) {
        std::cerr << "FAIL: Scan rate selector did not select index 10\n";
        return smoke_failure(__LINE__);
    }
    auto* draftRate = dialog->findChild<QQuickItem*>("serviceDraftChannelRate");
    if (!draftRate || !draftRate->isVisible() ||
        draftRate->property("hz").toDouble() != 800) {
        return smoke_failure(__LINE__);
    }
    dialog->setProperty("selectedMask", 137);
    auto* rangeChannel = dialog->findChild<QObject*>("serviceRangeChannel");
    auto* inputRange = dialog->findChild<QObject*>("serviceInputRange");
    if (!rangeChannel || !inputRange ||
        rangeChannel->property("count").toInt() != 3) {
        return smoke_failure(__LINE__);
    }
    rangeChannel->setProperty("currentIndex", 2);
    if (rangeChannel->property("currentValue").toInt() != 8) {
        return smoke_failure(__LINE__);
    }
    QMetaObject::invokeMethod(inputRange, "activated", Q_ARG(int, 1));
    rangeChannel->setProperty("currentIndex", 0);
    if (inputRange->property("currentIndex").toInt() != 2) {
        return smoke_failure(__LINE__);
    }
    rangeChannel->setProperty("currentIndex", 2);
    if (inputRange->property("currentIndex").toInt() != 1) {
        return smoke_failure(__LINE__);
    }
    if (draftRate->property("hz").toDouble() != 200 ||
        !draftRate->property("text").toString().contains("200")) {
        return smoke_failure(__LINE__);
    }
    dialog->setProperty("selectedMask", 0);
    if (draftRate->property("hz").toDouble() != 0) {
        return smoke_failure(__LINE__);
    }
    QMetaObject::invokeMethod(dialog, "close");
    QTest::qWait(150);
#endif
    if (!window->grabWindow().save("docs/screenshots/QtQuick-Compact.png")) {
        return smoke_failure(__LINE__);
    }

#ifdef QT_TESTLIB_LIB
    QTemporaryDir gapDir;
    const auto gapFile = gapDir.filePath("gap.lsrec");
    const auto findChannelControl = [panel](const QString& name) -> QQuickItem* {
        QList<QQuickItem*> pending{panel};
        while (!pending.empty()) {
            auto* item = pending.takeLast();
            if (item->objectName() == name) {
                return item;
            }
            pending.append(item->childItems());
        }
        return nullptr;
    };
    recording::CaptureWriter writer;
    const auto currentFile = gapDir.filePath("current.lsrec");
    {
        recording::CaptureTransformExtension transform{};
        transform.channels[0].unit = static_cast<uint8_t>(core::PhysicalUnit::Amperes);
        transform.channels[0].v_per_lsb = 0.01F;
        core::SampleBatch current;
        current.sample_rate_hz = 1000;
        current.raw_channels[0] = {2048, 2148, 2048, 2148};
        if (!writer.open(QFileInfo(currentFile).filesystemFilePath(), 1000, 1,
                         recording::SampleStorageFormat::RawAdc12_Int16, 1000,
                         0, recording::CaptureCreation::Exclusive, {}, false,
                         transform) ||
            !writer.write_batch(current) || !writer.close()) {
            return smoke_failure(__LINE__);
        }
        if (!scope_ctrl.replay().loadLsrec(currentFile)) {
            return smoke_failure(__LINE__);
        }
        if (!QTest::qWaitFor([&] { return scope_ctrl.replay().position_text() == "Bloco 0"; }) ||
            scope_ctrl.getChannelUnit(0) != "A" ||
            scope_ctrl.getMeasurement(0, "vmax") != "1,00 A") {
            std::cerr << "Current replay position=" << scope_ctrl.replay().position_text().toStdString()
                      << " unit=" << scope_ctrl.getChannelUnit(0).toStdString()
                      << " vmax=" << scope_ctrl.getMeasurement(0, "vmax").toStdString() << '\n';
            return smoke_failure(__LINE__);
        }
        const auto* rate = window->findChild<QQuickItem*>("channelRateReadout");
        const auto* simulatorRate = window->findChild<QQuickItem*>("simulatorRateSelector");
        const auto* sourceStatus = window->findChild<QQuickItem*>("sourceStatus");
        if (!rate || !rate->isVisible() ||
            rate->property("hz").toDouble() != 1000 ||
            !rate->property("text").toString().contains(" kSa/s") ||
            !simulatorRate || simulatorRate->isVisible() || !sourceStatus ||
            sourceStatus->isVisible()) {
            return smoke_failure(__LINE__);
        }
        auto* scale = findChannelControl("channelScale0");
        if (!scale) {
            return smoke_failure(__LINE__);
        }
        const auto previousScale = scope_ctrl.getChannelVoltDiv(0);
        scope_ctrl.setChannelVoltDiv(0, 1.0);
        if (!QTest::qWaitFor([&] {
                return scale->property("displayText").toString() == "1 A" &&
                       scale->property("currentText").toString() == "1 A";
            })) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.setChannelVoltDiv(0, previousScale);
        auto* delta = window->findChild<QQuickItem*>("cursorLevelDelta");
        if (!delta) {
            return smoke_failure(__LINE__);
        }
        const auto priorTrigger = scope_ctrl.trigger_channel();
        const auto priorCursors = window->property("showCursorsToggle");
        scope_ctrl.set_trigger_channel(0);
        window->setProperty("showCursorsToggle", true);
        if (!QTest::qWaitFor([&] {
                return delta->isVisible() &&
                       delta->property("text").toString().endsWith(" A");
            })) {
            return smoke_failure(__LINE__);
        }
        auto* overlay = window->findChild<QQuickItem*>("waveformCursors");
        if (!overlay || !overlay->property("hasValidData").toBool()) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.set_trigger_channel(1);
        if (!QTest::qWaitFor([&] {
                return overlay->property("activeChannel").toInt() == 1 &&
                       overlay->property("sampleCount").toInt() == 0 &&
                       !overlay->property("hasValidData").toBool() &&
                       overlay->property("rawTimeSpan").toDouble() == 0.0;
            })) {
            return smoke_failure(__LINE__);
        }
        window->setProperty("showCursorsToggle", priorCursors);
        scope_ctrl.set_trigger_channel(priorTrigger);
        const auto live_profile = scope_ctrl.getChannelCalibrationProfile(0);
        scope_ctrl.setChannelCustomProbe(0, "Live voltage probe", 1.0, "V", 0.0);
        if (scope_ctrl.getMeasurement(0, "vmax") != "1,00 A" ||
            !scope_ctrl.applyChannelCalibrationProfile(0, live_profile)) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.reference().capture(0);
        if (!scope_ctrl.reference().valid() ||
            scope_ctrl.reference().unit() != "A") {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.reference().clear();
        const auto offset = scope_ctrl.getChannelOffset(0);
        scope_ctrl.setChannelOffset(0, 0.5);
        QFile report(gapDir.filePath("current.html"));
        if (!scope_ctrl.exportHtmlReport(report.fileName(),
                                         {{"include_waveform_image", false}}) ||
            !report.open(QIODevice::ReadOnly)) {
            return smoke_failure(__LINE__);
        }
        const auto html = report.readAll();
        if (!html.contains("<td>0.5 A</td>") ||
            !html.contains("<td>1.000 A</td>")) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.setChannelOffset(0, offset);
    }
    core::SampleBatch block{};
    scope_ctrl.math().set_channel_a(0);
    scope_ctrl.math().set_operator(0);
    scope_ctrl.math().set_scalar_b(1);
    scope_ctrl.math().set_use_scalar_b(true);
    scope_ctrl.math().set_enabled(true);
    scope_ctrl.spectrum().set_channel(0);
    scope_ctrl.spectrum().set_size(256);
    scope_ctrl.spectrum().set_enabled(true);
    constexpr double tau = 6.283185307179586;
    auto make_tone = [&](float baseline, int bin) {
        block.channels[0].resize(256);
        for (size_t i = 0; i < block.channels[0].size(); ++i) {
            block.channels[0][i] =
                baseline +
                10.0F * static_cast<float>(std::sin(tau * bin * i / 256));
        }
    };
    make_tone(1.0F, 16);
    if (!writer.open(QFileInfo(gapFile).filesystemFilePath(), 1000, 1) ||
        !writer.write_batch(block)) {
        return smoke_failure(__LINE__);
    }
    block.sequence_id = 2;
    make_tone(3.0F, 32);
    if (!writer.write_batch(block) || !writer.close() ||
        !scope_ctrl.replay().loadLsrec(gapFile)) {
        return smoke_failure(__LINE__);
    }
    if (!QTest::qWaitFor(
            [&] { return scope_ctrl.replay().position_text() == "Bloco 0"; }) ||
        scope_ctrl.getChannelUnit(0) != "V") {
        return smoke_failure(__LINE__);
    }
    const auto csvPath = gapDir.filePath(QStringLiteral("janela % # \u6ce2.csv"));
    if (!scope_ctrl.exportCsv(
            QUrl::fromLocalFile(csvPath).toString(QUrl::FullyEncoded))) {
        return smoke_failure(__LINE__);
    }
    QFile csv(csvPath);
    if (!csv.open(QIODevice::ReadOnly) ||
        !csv.readLine().startsWith("SampleIndex,CH1_")) {
        return smoke_failure(__LINE__);
    }
    csv.close();
    const auto replayCsvPath = gapDir.filePath(QStringLiteral("captura completa \u6ce2.csv"));
    if (!scope_ctrl.replay().exportCsv(
            QUrl::fromLocalFile(replayCsvPath).toString()) ||
        !QTest::qWaitFor([&] { return !scope_ctrl.replay().export_busy(); })) {
        return smoke_failure(__LINE__);
    }
    QFile replayCsv(replayCsvPath);
    if (!replayCsv.open(QIODevice::ReadOnly)) {
        return smoke_failure(__LINE__);
    }
    int rows = 0, gaps = 0;
    while (!replayCsv.atEnd()) {
        const auto line = replayCsv.readLine().trimmed();
        if (line.isEmpty() || line[0] < '0' || line[0] > '9') {
            continue;
        }
        ++rows;
        gaps += line.endsWith(",1");
    }
    if (rows != 512 || gaps != 1) {
        return smoke_failure(__LINE__);
    }
    replayCsv.close();
    scope_ctrl.single();
    auto* neighbor = window->findChild<QQuickItem*>("gapNeighborButton");
    if (!neighbor || !QTest::qWaitFor([&] {
            return neighbor->isVisible() && neighbor->height() >= MIN_TOUCH_TARGET_PX;
        })) {
        return smoke_failure(__LINE__);
    }
    auto* captureStatus = window->findChild<QQuickItem*>("captureStatus");
    if (!captureStatus || !captureStatus->property("text").toString().contains("retomada 2") ||
        captureStatus->property("truncated").toBool()) {
        if (captureStatus) {
            std::cerr
                << "captureStatus text='"
                << captureStatus->property("text").toString().toStdString()
                << "' truncated="
                << captureStatus->property("truncated").toBool()
                << " width=" << captureStatus->width() << " implicit="
                << captureStatus->property("implicitWidth").toDouble()
                << " font="
                << captureStatus->property("font")
                       .value<QFont>()
                       .family()
                       .toStdString()
                << '\n';
        }
        return smoke_failure(__LINE__);
    }
    const auto savedCursorMode = scope_ctrl.cursors().mode();
    const auto savedCursorSource = scope_ctrl.cursors().source();
    const auto savedCursor1Time = scope_ctrl.cursors().time1();
    const auto savedCursor2Time = scope_ctrl.cursors().time2();
    scope_ctrl.cursors().set_source_index(0);
    scope_ctrl.cursors().set_mode(4);
    scope_ctrl.cursors().set_time1(0.0);
    scope_ctrl.cursors().set_time2(0.256);
    for (const auto sequence : {0, 2}) {
        // Let the banner finish its layout before locating the button, and
        // space the taps: Qt 6.4 merges a second zero-duration tap at the
        // same point into a double tap.
        QTest::qWait(400);
        const auto pos = neighbor->mapToScene(neighbor->boundingRect().center()).toPoint();
        QTest::touchEvent(window, touchscreen).press(0, pos, window);
        QTest::qWait(40);
        QTest::touchEvent(window, touchscreen).release(0, pos, window);
        if (!QTest::qWaitFor([&]{ return scope_ctrl.replay().position_text().startsWith(QString("Bloco %1").arg(sequence)); })) {
            std::function<QQuickItem*(QQuickItem*, QPointF)> top = [&](QQuickItem* item, QPointF scene) -> QQuickItem* {
                const auto children = item->childItems();
                for (auto child : std::views::reverse(children)) {
                    if (!child->isVisible() ||
                        !child->contains(child->mapFromScene(scene))) {
                        continue;
                    }
                    if (auto *hit = top(child, scene)) {
                        return hit;
                    }
                }
                return item->acceptTouchEvents() || item->acceptedMouseButtons() ? item : nullptr;
            };
            auto* hit = top(window->contentItem(), pos);
            std::cerr << "top input item at tap: " << (hit ? hit->metaObject()->className() : "none") << " '"
                      << (hit ? hit->objectName().toStdString() : "") << "' neighbor visible=" << neighbor->isVisible()
                      << " enabled=" << neighbor->isEnabled() << " size=" << neighbor->width() << "x" << neighbor->height()
                      << '\n';
            for (auto *p = hit; p; p = p->parentItem()) {
                std::cerr << "  " << p->metaObject()->className() << " '"
                          << p->objectName().toStdString() << "' "
                          << p->property("text").toString().toStdString()
                          << " scene=" << p->mapToScene(QPointF()).x() << ","
                          << p->mapToScene(QPointF()).y() << " " << p->width()
                          << "x" << p->height() << '\n';
            }
            if (auto *row = neighbor->parentItem()) {
                for (auto *child : row->childItems()) {
                    std::cerr << "  banner child "
                              << child->metaObject()->className() << " '"
                              << child->objectName().toStdString()
                              << "' x=" << child->mapToScene(QPointF()).x()
                              << " w=" << child->width()
                              << " implicit=" << child->implicitWidth()
                              << " visible=" << child->isVisible() << '\n';
                }
            }
            std::cerr << "gap neighbor touch at " << pos.x() << "," << pos.y() << " left position '"
                      << scope_ctrl.replay().position_text().toStdString() << "', expected block " << sequence << '\n';
            return smoke_failure(__LINE__);
        }
        const auto math = scope_ctrl.math().samples_copy();
        const double expected = sequence == 0 ? 2.0 : 4.0;
        if (!scope_ctrl.math().valid() || math.size() != 256 ||
            math.front() != expected) {
            return smoke_failure(__LINE__);
        }
        const auto expectedCursor = sequence == 0 ? QStringLiteral("1.000 V") : QStringLiteral("3.000 V");
        if (scope_ctrl.cursors().volt1_readout() != expectedCursor ||
            scope_ctrl.cursors().volt2_readout() != QStringLiteral("---")) {
            return smoke_failure(__LINE__);
        }
        const auto frequency = sequence == 0 ? 62.5 : 125.0;
        if (!QTest::qWaitFor([&] {
                return scope_ctrl.spectrum().valid() &&
                       std::abs(scope_ctrl.spectrum().peak_frequency() -
                                frequency) < 3.91;
            })) {
            return smoke_failure(__LINE__);
        }
    }
    scope_ctrl.cursors().set_mode(savedCursorMode);
    scope_ctrl.cursors().set_source_index(savedCursorSource);
    scope_ctrl.cursors().set_time1(savedCursor1Time);
    scope_ctrl.cursors().set_time2(savedCursor2Time);
    if (!analysisDialog || !QMetaObject::invokeMethod(analysisDialog, "open")) {
        return smoke_failure(__LINE__);
    }
    auto* spectrum = analysisDialog->findChild<QQuickItem*>("fftSpectrum");
    if (!spectrum || !QTest::qWaitFor([&] {
            return spectrum->isVisible() && spectrum->width() > 100 &&
                   scope_ctrl.spectrum().magnitudes().size() == 129;
        })) {
        std::cerr << "FAIL: replay FFT was not exposed to the spectrum plot\n";
        return smoke_failure(__LINE__);
    }
    QSignalSpy spectrumPainted(spectrum, SIGNAL(painted()));
    const auto paintStart = std::chrono::steady_clock::now();
    if (!spectrumPainted.isValid() || !QMetaObject::invokeMethod(spectrum, "requestPaint") ||
        !QTest::qWaitFor([&] { return !spectrumPainted.isEmpty(); })) {
        std::cerr << "FAIL: replay FFT Canvas did not complete a paint\n";
        return smoke_failure(__LINE__);
    }
    std::cout << "Replay FFT Canvas request-to-painted: "
              << std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - paintStart).count() << " ms\n";
    const auto realWindowDuration = scope_ctrl.spectrum().window_duration();
    scope_ctrl.spectrum().set_size(65536);
    if (!QTest::qWaitFor([&] {
            return spectrum->isVisible() && scope_ctrl.spectrum().valid() &&
                   scope_ctrl.spectrum().magnitudes().size() == 32769 &&
                   scope_ctrl.spectrum().window_duration() == realWindowDuration;
        })) {
        return smoke_failure(__LINE__);
    }
    spectrumPainted.clear();
    const auto deepPaintStart = std::chrono::steady_clock::now();
    if (!QMetaObject::invokeMethod(spectrum, "requestPaint") ||
        !QTest::qWaitFor([&] { return !spectrumPainted.isEmpty(); })) {
        std::cerr << "FAIL: 65536-point FFT Canvas did not complete a paint\n";
        return smoke_failure(__LINE__);
    }
    std::cout << "65536-point FFT Canvas request-to-painted: "
              << std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - deepPaintStart).count() << " ms\n";
    const int fft_latency_runs = std::clamp(qEnvironmentVariableIntValue("LIBRESCOPE_FFT_LATENCY_RUNS"), 0, 20);
    for (int run = 0; run < fft_latency_runs; ++run) {
        for (const int size : {256, 65536}) {
            const auto requested = std::chrono::steady_clock::now();
            scope_ctrl.spectrum().set_size(size);
            if (!QTest::qWaitFor([&] {
                    return scope_ctrl.spectrum().valid() &&
                           scope_ctrl.spectrum().magnitudes().size() ==
                               size / 2 + 1;
                })) {
                return smoke_failure(__LINE__);
            }
            spectrumPainted.clear();
            if (!QMetaObject::invokeMethod(spectrum, "requestPaint") ||
                !QTest::qWaitFor([&] { return !spectrumPainted.isEmpty(); })) {
                return smoke_failure(__LINE__);
            }
            const auto elapsed = std::chrono::steady_clock::now() - requested;
            std::cout << "FFT size-to-painted " << size << ' '
                      << std::chrono::duration<double, std::milli>(elapsed).count() << " ms\n";
        }
    }
    QMetaObject::invokeMethod(analysisDialog, "close");
    scope_ctrl.spectrum().set_enabled(false);
    scope_ctrl.math().set_enabled(false);
#endif

    // Teste e Capturas Multi-Resolução Responsivas (UX-03 & UX-11)
    std::cout << "[RUN ] Responsive Layout & Multi-Resolution Screenshots ... " << std::flush;
    window->grabWindow().save("docs/screenshots/QtQuick-800x480.png");
    if (!QMetaObject::invokeMethod(sessionDialog, "open")) {
        return smoke_failure(__LINE__);
    }
    constexpr int MIN_SESSION_ACTION_PX = 48;
    for (const auto* name : {"saveSessionButton", "restoreSessionButton", "resetSessionButton"}) {
        auto* action = sessionDialog->findChild<QQuickItem*>(name);
        if (!action || !action->isVisible() || action->width() < MIN_SESSION_ACTION_PX ||
            action->height() < MIN_SESSION_ACTION_PX ||
            !QRectF(window->contentItem()->boundingRect()).contains(action->mapRectToScene(action->boundingRect()))) {
            std::cerr << "Session action unavailable at 800x480: " << name << '\n';
            return smoke_failure(__LINE__);
        }
    }
    QMetaObject::invokeMethod(sessionDialog, "close");
    app.processEvents();

    // Validação Rigorosa de Cursores T1/T2 e V1/V2 (UX-04 e UX-05)
    std::cout << "[RUN ] Cursor Mathematics & Touch Coordinates Verification ... " << std::flush;
    window->setProperty("showCursorsToggle", true);
    for (int i = 0; i < 5; ++i) {
        app.processEvents();
    }

    auto* cursors = window->findChild<QQuickItem*>("waveformCursors");
    if (!cursors || !cursors->isVisible()) {
        std::cerr << "FAIL: waveformCursors not found or not visible\n";
        return smoke_failure(__LINE__);
    }

    // Validação matemática com dados da fixture AMR
    const double sampleRate = cursors->property("sampleRate").toDouble();
    const double rawSpan = cursors->property("rawTimeSpan").toDouble();
    const int sampleCount = cursors->property("sampleCount").toInt();
    if (sampleRate <= 0.0 || rawSpan <= 0.0 || sampleCount <= 0) {
        std::cerr << "FAIL: cursor metadata invalid (rate=" << sampleRate 
                  << ", span=" << rawSpan << ", count=" << sampleCount << ")\n";
        return smoke_failure(__LINE__);
    }

    // 1. Verificação de Round-trip X/Tempo e Y/Tensão
    constexpr double ROUND_TRIP_X_NORM = 0.35;
    constexpr double ROUND_TRIP_Y_NORM = 0.40;
    constexpr double ROUND_TRIP_NORM_TOLERANCE = 1e-4;
    QVariant tVal, xVal, vVal, yVal;
    QMetaObject::invokeMethod(cursors, "xNormToTime", Q_RETURN_ARG(QVariant, tVal), Q_ARG(QVariant, ROUND_TRIP_X_NORM));
    QMetaObject::invokeMethod(cursors, "timeToXNorm", Q_RETURN_ARG(QVariant, xVal), Q_ARG(QVariant, tVal.toDouble()));
    if (std::abs(xVal.toDouble() - ROUND_TRIP_X_NORM) > ROUND_TRIP_NORM_TOLERANCE) {
        std::cerr << "FAIL: cursor time-to-x round-trip error (got " << xVal.toDouble() << ")\n";
        return smoke_failure(__LINE__);
    }

    QMetaObject::invokeMethod(cursors, "yNormToVolts", Q_RETURN_ARG(QVariant, vVal), Q_ARG(QVariant, ROUND_TRIP_Y_NORM));
    QMetaObject::invokeMethod(cursors, "voltsToYNorm", Q_RETURN_ARG(QVariant, yVal), Q_ARG(QVariant, vVal.toDouble()));
    if (std::abs(yVal.toDouble() - ROUND_TRIP_Y_NORM) > ROUND_TRIP_NORM_TOLERANCE) {
        std::cerr << "FAIL: cursor volts-to-y round-trip error (got " << yVal.toDouble() << ")\n";
        return smoke_failure(__LINE__);
    }

    // 2. Verificação de Δt proporcional ao span e zoom (Zoom 1x, 2x, 5x, 10x)
    cursors->setProperty("t1Norm", 0.25);
    cursors->setProperty("t2Norm", 0.75);
    for (double testZoom : {1.0, 2.0, 5.0, 10.0}) {
        wave->setProperty("zoom", testZoom);
        app.processEvents();
        const double expectedDt = 0.5 * (rawSpan / testZoom);
        const double actualDt = cursors->property("dtSeconds").toDouble();
        if (std::abs(actualDt - expectedDt) > 1e-6) {
            std::cerr << "FAIL: cursor dt at zoom " << testZoom << " expected " 
                      << expectedDt << " got " << actualDt << "\n";
            return smoke_failure(__LINE__);
        }
    }
    wave->setProperty("zoom", 1.0);
    wave->setProperty("pan", 0.0);
    app.processEvents();

    // 3. Verificação de Tensão e Offset
    constexpr double CURSOR_VOLTAGE_TOLERANCE_V = 0.01;
    scope_ctrl.setChannelVoltDiv(0, 1.0);
    scope_ctrl.setChannelOffset(0, 0.0);
    cursors->setProperty("activeChannel", 0);
    cursors->setProperty("v1Norm", 0.25); // 0.25 do topo = +2.0V
    cursors->setProperty("v2Norm", 0.75); // 0.75 do topo = -2.0V
    app.processEvents();
    if (std::abs(cursors->property("v1Volts").toDouble() - 2.0) > CURSOR_VOLTAGE_TOLERANCE_V ||
        std::abs(cursors->property("v2Volts").toDouble() - (-2.0)) > CURSOR_VOLTAGE_TOLERANCE_V ||
        std::abs(cursors->property("dvVolts").toDouble() - 4.0) > CURSOR_VOLTAGE_TOLERANCE_V) {
        std::cerr << "FAIL: cursor voltage math at offset 0.0\n";
        return smoke_failure(__LINE__);
    }

    // Com offset de +1.5V
    scope_ctrl.setChannelOffset(0, 1.5);
    app.processEvents();
    if (std::abs(cursors->property("v1Volts").toDouble() - 3.5) > CURSOR_VOLTAGE_TOLERANCE_V ||
        std::abs(cursors->property("v2Volts").toDouble() - (-0.5)) > CURSOR_VOLTAGE_TOLERANCE_V ||
        std::abs(cursors->property("dvVolts").toDouble() - 4.0) > CURSOR_VOLTAGE_TOLERANCE_V) {
        std::cerr << "FAIL: cursor voltage math with offset +1.5V\n";
        return smoke_failure(__LINE__);
    }
    scope_ctrl.setChannelOffset(0, 0.0);

    // 4. Verificação de zoom com âncora (Anchored Zoom)
    wave->setProperty("zoom", 1.0);
    wave->setProperty("pan", 0.0);
    QMetaObject::invokeMethod(wave, "zoomAt", Q_ARG(double, 2.0), Q_ARG(double, 0.8));
    if (std::abs(wave->property("pan").toDouble() - 0.3) > 1e-3) {
        std::cerr << "FAIL: anchored zoom did not preserve anchor point (pan=" 
                  << wave->property("pan").toDouble() << " expected 0.3)\n";
        return smoke_failure(__LINE__);
    }
    wave->setProperty("zoom", 1.0);
    wave->setProperty("pan", 0.0);

    const auto pinchCenter = wave->mapToScene(QPointF(wave->width() * 0.65, wave->height() * 0.55)).toPoint();
    const auto pinchAnchor = wave->mapFromScene(pinchCenter).x() / wave->width();
    constexpr int PINCH_START_HALF_SPREAD_PX = 24;
    constexpr int PINCH_HALF_SPREAD_STEP_PX = 10;
    constexpr int PINCH_EVENT_INTERVAL_MS = 20;
    const QPoint initialSpread(PINCH_START_HALF_SPREAD_PX, 0);
    constexpr int pinchSteps = 8;
    const QPoint pinchStep(PINCH_HALF_SPREAD_STEP_PX, 0);
    QTest::touchEvent(window, touchscreen)
        .press(0, pinchCenter - initialSpread, window)
        .press(1, pinchCenter + initialSpread, window);
    QTest::qWait(PINCH_EVENT_INTERVAL_MS);
    for (int step = 1; step <= pinchSteps; ++step) {
        const auto spread = initialSpread + step * pinchStep;
        QTest::touchEvent(window, touchscreen)
            .move(0, pinchCenter - spread, window)
            .move(1, pinchCenter + spread, window);
        QTest::qWait(PINCH_EVENT_INTERVAL_MS);
    }
    const QPoint finalSpread = initialSpread + pinchSteps * pinchStep;
    QTest::touchEvent(window, touchscreen)
        .release(0, pinchCenter - finalSpread, window)
        .release(1, pinchCenter + finalSpread, window);
    if (!QTest::qWaitFor([&] { return wave->property("zoom").toDouble() > 1.5; }, 500)) {
        std::cerr << "FAIL: two-finger pinch did not zoom the waveform (zoom="
                  << wave->property("zoom").toDouble() << ")\n";
        return smoke_failure(__LINE__);
    }
    const auto pinchZoom = wave->property("zoom").toDouble();
    const auto pinchPan = wave->property("pan").toDouble();
    if (std::abs(0.5 + (pinchAnchor - 0.5 + pinchPan) / pinchZoom - pinchAnchor) > 0.01) {
        std::cerr << "FAIL: two-finger pinch did not preserve its anchor\n";
        return smoke_failure(__LINE__);
    }
    wave->setProperty("zoom", 1.0);
    wave->setProperty("pan", 0.0);
    app.processEvents();

    window->grabWindow().save("docs/screenshots/QtQuick-Cursors.png");
    window->setProperty("showCursorsToggle", false);
    std::cout << "OK (Salvo: docs/screenshots/QtQuick-Cursors.png)\n" << std::flush;

    // Resolução 1024x600 (Raspberry Pi Alvo Prioritário)
    if (!resize_scene(window, COMPACT_VIEWPORT)) {
        return smoke_failure(__LINE__);
    }
    for (int i = 0; i < 8; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        app.processEvents();
    }
    if (window->size() != COMPACT_VIEWPORT) {
        std::cerr << "FAIL: 1024x600 resize failed\n";
        return smoke_failure(__LINE__);
    }
    if (!window->grabWindow().save("docs/screenshots/QtQuick-1024x600.png")) {
        return smoke_failure(__LINE__);
    }

    auto* panelToggle = window->findChild<QQuickItem*>("channelPanelToggle");
    const auto expandedWidth = wave->width();
    const auto tapChannelControl = [&](QQuickItem *control) {
        if (!settle(window)) {
            return false;
        }
        if (!control || !control->isVisible() || control->width() < MIN_TOUCH_TARGET_PX ||
            control->height() < MIN_TOUCH_TARGET_PX) {
            return false;
        }
        const auto rect = control->mapRectToScene(control->boundingRect());
        if (!QRectF(QPointF{}, QSizeF(window->size())).contains(rect)) {
            return false;
        }
        const auto position = rect.center().toPoint();
        QTest::touchEvent(window, touchscreen).press(0, position, window);
        const bool pressed = QTest::qWaitFor(
            [&] { return control->property("pressed").toBool(); }, TOUCH_PRESS_TIMEOUT_MS);
        QTest::touchEvent(window, touchscreen).release(0, position, window);
        return pressed;
    };
    if (!tapChannelControl(panelToggle) || !QTest::qWaitFor([&] {
            return window->property("channelPanelCollapsed").toBool() &&
                   wave->width() > expandedWidth;
        })) {
        return smoke_failure(__LINE__);
    }
    if (!window->grabWindow().save(
            "docs/screenshots/QtQuick-1024x600-Collapsed.png")) {
        return smoke_failure(__LINE__);
    }
    if (!tapChannelControl(panelToggle) || !QTest::qWaitFor([&] {
            return !window->property("channelPanelCollapsed").toBool() &&
                   wave->width() == expandedWidth;
        })) {
        return smoke_failure(__LINE__);
    }

    panel->setProperty("contentY", 0.0);
    auto* scaleSelector = findChannelControl("channelScale0");
    if (!scaleSelector) {
        return smoke_failure(__LINE__);
    }
    auto* scaleText = scaleSelector->property("contentItem").value<QQuickItem*>();
    if (!scaleText) {
        return smoke_failure(__LINE__);
    }
    const auto priorScale = scope_ctrl.getChannelVoltDiv(0);
    scope_ctrl.setChannelVoltDiv(0, 0.1);
    if (!QTest::qWaitFor([&] {
        return scaleSelector->property("displayText").toString() == "100 mV" &&
               !scaleText->property("truncated").toBool();
    })) {
        std::cerr << "Scale at 1024x600: " << scaleSelector->property("displayText").toString().toStdString()
                  << ", selector width=" << scaleSelector->width()
                  << ", text width=" << scaleText->width()
                  << ", truncated=" << scaleText->property("truncated").toBool() << '\n';
        return smoke_failure(__LINE__);
    }
    scope_ctrl.setChannelVoltDiv(0, 12.0);
    if (scaleSelector->property("displayText").toString() != "12 V") {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.setChannelVoltDiv(0, priorScale);
    const auto priorOffset = scope_ctrl.getChannelOffset(0);
    if (!tapChannelControl(findChannelControl("increaseChannelOffset0")) ||
        !QTest::qWaitFor([&] {
            return scope_ctrl.getChannelOffset(0) == priorOffset + 0.5;
        }) ||
        !tapChannelControl(findChannelControl("decreaseChannelOffset0")) ||
        !QTest::qWaitFor(
            [&] { return scope_ctrl.getChannelOffset(0) == priorOffset; })) {
        return smoke_failure(__LINE__);
    }

    if (!resize_scene(window, TOUCH_KIOSK_VIEWPORT)) {
        return smoke_failure(__LINE__);
    }
    if (!QTest::qWaitFor([&] {
            return std::abs(wave->width() - (expandedWidth - 224)) < 1.0;
        })) {
        return smoke_failure(__LINE__);
    }
    const auto compactExpandedWidth = wave->width();
    if (!tapChannelControl(panelToggle) || !QTest::qWaitFor([&] {
            return window->property("channelPanelCollapsed").toBool() &&
                   std::abs(wave->width() - compactExpandedWidth - (264 - 60)) <
                       1.0;
        })) {
        return smoke_failure(__LINE__);
    }
    if (!tapChannelControl(panelToggle) || !QTest::qWaitFor([&] {
            return !window->property("channelPanelCollapsed").toBool() &&
                   wave->width() == compactExpandedWidth;
        })) {
        return smoke_failure(__LINE__);
    }

    // Resolução 1280x720 (Desktop HD)
    if (!resize_scene_up_to(window, QSize(1280, 720))) {
        return smoke_failure(__LINE__);
    }
    for (int i = 0; i < 6; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        app.processEvents();
    }
    window->grabWindow().save("docs/screenshots/QtQuick-1280x720.png");

    // Resolução 1920x1080 (Desktop Full HD)
    if (!resize_scene_up_to(window, QSize(1920, 1080))) {
        return smoke_failure(__LINE__);
    }
    for (int i = 0; i < 6; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        app.processEvents();
    }
    window->grabWindow().save("docs/screenshots/QtQuick-1920x1080.png");

    std::cout << "OK (800x480, 1024x600, 1280x720, 1920x1080 e Cursores)\n" << std::flush;

    const auto manifestPath = gapDir.filePath(QStringLiteral("sessao.json"));
    for (const auto sequence : {0, 2}) {
        const auto name = QStringLiteral("segmento%1.lsrec").arg(sequence);
        block.sequence_id = sequence;
        block.host_timestamp_ns = 1'000'000'000 + sequence * 50'000'000;
        block.channels[0].assign(256, 1.0F + sequence);
        const double segmentRate = sequence == 0 ? 1000 : 2000;
        if (!writer.open(QFileInfo(gapDir.filePath(name)).filesystemFilePath(),
                         segmentRate, 1,
                         recording::SampleStorageFormat::Float32_Volts, 0,
                         sequence) ||
            !writer.write_batch(block) || !writer.close()) {
            return smoke_failure(__LINE__);
        }
    }
    QFile manifest(manifestPath);
    if (!manifest.open(QIODevice::WriteOnly) ||
        manifest.write(
            R"({"segments":[{"file_name":"segmento0.lsrec"},{"file_name":"segmento2.lsrec","missing_segments_before":1}]})") <
            0) {
        return smoke_failure(__LINE__);
    }
    manifest.close();
    {
        presentation::OscilloscopeController loadingReplay;
        if (!loadingReplay.replay().loadManifest(
                QUrl::fromLocalFile(manifestPath).toString())) {
            return smoke_failure(__LINE__);
        }
        loadingReplay.single();
        if (loadingReplay.is_running() || !QTest::qWaitFor([&] {
                return loadingReplay.replay().position_text() == "Bloco 0";
            })) {
            return smoke_failure(__LINE__);
        }
    }
    if (!scope_ctrl.replay().loadManifest(
            QUrl::fromLocalFile(manifestPath).toString()) ||
        !QTest::qWaitFor(
            [&] { return scope_ctrl.replay().position_text() == "Bloco 0"; })) {
        return smoke_failure(__LINE__);
    }
    const auto* replayRate = window->findChild<QQuickItem*>("channelRateReadout");
    if (!replayRate || replayRate->property("hz").toDouble() != 1000 ||
        scope_ctrl.history_blocks_count() != 1) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.single();
    if (!QTest::qWaitFor([&] {
            const auto position = scope_ctrl.replay().position_text();
            return position.startsWith("Bloco 2") && position.contains("Lacuna");
        })) {
        return smoke_failure(__LINE__);
    }
    if (replayRate->property("hz").toDouble() != 2000 ||
        scope_ctrl.replay().gap_neighbor_action().isEmpty()) {
        return smoke_failure(__LINE__);
    }
    auto* blockSelector = window->findChild<QQuickItem*>("replayBlockSelector");
    auto* cacheUsage = window->findChild<QQuickItem*>("replayCacheUsage");
    if (!cacheUsage || !cacheUsage->isVisible() ||
        scope_ctrl.replay().cache_size() == 0 ||
        !cacheUsage->property("text").toString().contains("KiB")) {
        return smoke_failure(__LINE__);
    }
    if (scope_ctrl.replay().block_count() != 2 ||
        scope_ctrl.replay().block_number() != 2 ||
        scope_ctrl.replay().seekBlock(3) || !blockSelector ||
        !QTest::qWaitFor([&] {
            return blockSelector->isVisible() &&
                   blockSelector->height() >= MIN_TOUCH_TARGET_PX &&
                   blockSelector->property("value").toInt() == 2;
        })) {
        return smoke_failure(__LINE__);
    }
    const auto previousBlock = blockSelector->mapToScene(QPointF(22, blockSelector->height() / 2)).toPoint();
    QTest::touchEvent(window, touchscreen).press(0, previousBlock, window);
    QTest::touchEvent(window, touchscreen).release(0, previousBlock, window);
    if (!QTest::qWaitFor(
            [&] { return scope_ctrl.replay().position_text() == "Bloco 0"; }) ||
        scope_ctrl.replay().block_number() != 1 ||
        !scope_ctrl.replay().gap_neighbor_action().isEmpty() ||
        scope_ctrl.history_blocks_count() != 1 ||
        scope_ctrl.get_channel_data_copy(0) != std::vector<float>(256, 1.0F)) {
        return smoke_failure(__LINE__);
    }
    auto* overview = window->findChild<QQuickItem*>("replaySessionOverview");
    const auto overviewBins = scope_ctrl.replay().overview_bins();
    if (overviewBins.size() != 2 ||
        scope_ctrl.replay().overview_source() != 1 ||
        overviewBins[1].toList().value(1).toFloat() != 3.0F || !overview ||
        !QTest::qWaitFor(
            [&] { return overview->isVisible() && overview->width() > 0; })) {
        return smoke_failure(__LINE__);
    }
    const auto gapColor = overview->property("gapColor").value<QColor>();
    if (!gapColor.isValid() || !QTest::qWaitFor([&] {
            const auto frame = window->grabWindow();
            if (frame.isNull()) {
                return false;
            }
            const auto sample = [&](double fraction) {
                const auto point = overview->mapToScene(QPointF(overview->width() * fraction, 1));
                return frame.pixelColor((point * frame.devicePixelRatio()).toPoint());
            };
            return sample(0.75) == gapColor && sample(0.25) != gapColor;
        })) {
        std::cerr << "Replay overview gap marker missing or painted in the wrong bin\n";
        return smoke_failure(__LINE__);
    }
    const auto laterBin = overview->mapToScene(QPointF(overview->width() * 0.75, overview->height() / 2)).toPoint();
    QTest::touchEvent(window, touchscreen).press(0, laterBin, window);
    QTest::touchEvent(window, touchscreen).release(0, laterBin, window);
    if (!QTest::qWaitFor(
            [&] { return scope_ctrl.replay().block_number() == 2; })) {
        return smoke_failure(__LINE__);
    }
    auto* replayTimeButton = window->findChild<QQuickItem*>("replayTimeButton");
    if (!replayTimeButton || !replayTimeButton->isVisible()) {
        return smoke_failure(__LINE__);
    }
    const auto timeButtonCenter = replayTimeButton->mapToScene(
        QPointF(replayTimeButton->width() / 2, replayTimeButton->height() / 2)).toPoint();
    QTest::touchEvent(window, touchscreen).press(0, timeButtonCenter, window);
    QTest::touchEvent(window, touchscreen).release(0, timeButtonCenter, window);
    auto* replayTimeDialog = window->findChild<QObject*>("replayTimeDialog");
    auto* replayTimeInput = window->findChild<QObject*>("replayTimeInput");
    auto* replayTimeDuration = window->findChild<QQuickItem*>("replayTimeDuration");
    if (!replayTimeDialog || !replayTimeInput ||
        !QTest::qWaitFor([&] { return replayTimeDialog->property("opened").toBool(); })) {
        std::cerr << "Replay time dialog did not open\n";
        return smoke_failure(__LINE__);
    }
    if (!replayTimeDuration || !replayTimeDuration->isVisible() ||
        !replayTimeDuration->property("text").toString().contains(QStringLiteral("0,384"))) {
        std::cerr << "Replay time dialog did not display the recorded duration\n";
        return smoke_failure(__LINE__);
    }
    replayTimeInput->setProperty("text", QStringLiteral("999"));
    QTest::keyClick(window, Qt::Key_Return);
    if (replayTimeDialog->property("errorText").toString().isEmpty() ||
        scope_ctrl.replay().block_number() != 2 ||
        !replayTimeDialog->property("opened").toBool()) {
        std::cerr << "Replay time dialog did not reject an out-of-range time\n";
        return smoke_failure(__LINE__);
    }
    scope_ctrl.preferences().set_language("en-US");
    if (replayTimeDialog->property("title").toString() !=
            "Go to recording time" ||
        !replayTimeDuration->property("text").toString().contains("0.384") ||
        !replayTimeDialog->property("errorText")
             .toString()
             .startsWith("Enter a time")) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.preferences().set_language("es-ES");
    if (replayTimeDialog->property("title").toString() !=
            "Ir al tiempo de la grabación" ||
        !replayTimeDuration->property("text").toString().contains("0,384")) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.preferences().set_language("pt-BR");
    replayTimeInput->setProperty("text", QStringLiteral("0,125"));
    QTest::keyClick(window, Qt::Key_Return);
    if (!QTest::qWaitFor([&] {
            return scope_ctrl.replay().block_number() == 1 &&
                   !replayTimeDialog->property("visible").toBool();
        })) {
        std::cerr << "Replay time dialog did not seek using the decimal comma\n";
        return smoke_failure(__LINE__);
    }
    const auto sessionCsv = gapDir.filePath(QStringLiteral("sessao.csv"));
    if (!scope_ctrl.replay().exportCsv(sessionCsv) ||
        scope_ctrl.replay().export_text() != "Indexando para exportação" ||
        !QTest::qWaitFor([&] { return !scope_ctrl.replay().export_busy(); }) ||
        scope_ctrl.replay().export_text() !=
            "Captura exportada com uma lacuna") {
        return smoke_failure(__LINE__);
    }
    QFile sessionOutput(sessionCsv);
    if (!sessionOutput.open(QIODevice::ReadOnly)) {
        return smoke_failure(__LINE__);
    }
    bool sawHeader = false;
    int sessionRows = 0;
    while (!sessionOutput.atEnd()) {
        const auto line = sessionOutput.readLine().trimmed();
        if (!sawHeader) {
            sawHeader = line == "Time_s,CH1_V,Gap";
            continue;
        }
        if (line.startsWith('#')) {
            continue;
        }
        const auto fields = line.split(',');
        const auto expectedValue = sessionRows < 256 ? "1.00000" : "3.00000";
        const auto expectedGap = sessionRows == 256 ? "1" : "0";
        if (fields.size() != 3 || fields[1] != expectedValue ||
            fields[2] != expectedGap) {
            return smoke_failure(__LINE__);
        }
        ++sessionRows;
    }
    if (!sawHeader || sessionRows != 512) {
        return smoke_failure(__LINE__);
    }
    const auto absoluteCsv = gapDir.filePath(QStringLiteral("sessao-host.csv"));
    const auto replayWindowSize = window->size();
    if (!resize_scene(window, TOUCH_KIOSK_VIEWPORT)) {
        return smoke_failure(__LINE__);
    }
    auto* exportButton = window->findChild<QQuickItem*>("replayExportButton");
    auto* hostTimeItem = window->findChild<QQuickItem*>("replayExportHostTimeItem");
    auto* exportDialog = window->findChild<QObject*>("replayExportFileDialog");
    const auto exportFitsBanner = [&] {
        if (!exportButton || !exportButton->isVisible() ||
            !exportButton->parentItem() || exportButton->height() < MIN_TOUCH_TARGET_PX ||
            exportButton->width() < MIN_TOUCH_TARGET_PX) {
            return false;
        }
        const auto* row = exportButton->parentItem();
        const auto bounds = exportButton->boundingRect();
        return row->boundingRect().contains(exportButton->mapRectToItem(row, bounds)) &&
               QRectF(QPointF{}, QSizeF(window->size())).contains(exportButton->mapRectToScene(bounds));
    };
    if (!exportDialog || !QTest::qWaitFor(exportFitsBanner) || !tapChannelControl(exportButton)) {
        if (exportButton) {
            const auto rect = exportButton->mapRectToScene(exportButton->boundingRect());
            std::cerr << "Replay export button visible=" << exportButton->isVisible()
                      << " rect=" << rect.x() << ',' << rect.y() << ' '
                      << rect.width() << 'x' << rect.height() << '\n';
        }
        return smoke_failure(__LINE__);
    }
    if (!QTest::qWaitFor(
            [&] { return hostTimeItem && hostTimeItem->isVisible(); }) ||
        !tapChannelControl(hostTimeItem)) {
        return smoke_failure(__LINE__);
    }
    if (!QTest::qWaitFor([&] {
            return exportDialog->property("visible").toBool() &&
                exportDialog->property("timeReference").toString() == "absolute";
        })) {
        return smoke_failure(__LINE__);
    }
    if (!QMetaObject::invokeMethod(exportDialog, "close") ||
        !exportDialog->setProperty("selectedFile",
                                   QUrl::fromLocalFile(absoluteCsv)) ||
        !QMetaObject::invokeMethod(exportDialog, "accepted")) {
        return smoke_failure(__LINE__);
    }
    if (!QTest::qWaitFor([&] { return !scope_ctrl.replay().export_busy(); }) ||
        scope_ctrl.replay().export_text() !=
            "Captura exportada com uma lacuna | Retrocessos no tempo do host (1)") {
        return smoke_failure(__LINE__);
    }
    QFile absoluteOutput(absoluteCsv);
    if (!absoluteOutput.open(QIODevice::ReadOnly)) {
        return smoke_failure(__LINE__);
    }
    const auto absoluteContents = absoluteOutput.readAll();
    if (!absoluteContents.contains("HostTime_s,CH1_V,Gap\n") ||
        !absoluteContents.contains("# HostTimeRegressionAtSampleIndex: 256\n1.100000000,3.00000,1\n")) {
        return smoke_failure(__LINE__);
    }
    if (!resize_scene(window, replayWindowSize)) {
        return smoke_failure(__LINE__);
    }

    // With 257 blocks the first overview bin contains two blocks.
    block.sequence_id = 0;
    block.channels[0].assign(256, 1.0F);
    const auto groupedPath = gapDir.filePath(QStringLiteral("grouped.lsrec"));
    if (!writer.open(QFileInfo(groupedPath).filesystemFilePath(), 1000, 1,
                     recording::SampleStorageFormat::Float32_Volts) ||
        !writer.write_batch(block)) {
        return smoke_failure(__LINE__);
    }
    block.channels[0].assign(256, 3.0F);
    for (uint64_t sequence = 2; sequence <= 257; ++sequence) {
        block.sequence_id = sequence;
        if (!writer.write_batch(block)) {
            return smoke_failure(__LINE__);
        }
    }
    if (!writer.close()) {
        return smoke_failure(__LINE__);
    }
    const auto groupedManifestPath = gapDir.filePath(QStringLiteral("grouped.json"));
    QFile groupedCapture(groupedPath);
    const auto& trailer = recording::USB_GAP_TRAILER;
    if (!groupedCapture.open(QIODevice::Append) ||
        groupedCapture.write(reinterpret_cast<const char *>(trailer.data()),
                             trailer.size()) !=
            static_cast<qint64>(trailer.size())) {
        return smoke_failure(__LINE__);
    }
    groupedCapture.close();
    QFile groupedManifest(groupedManifestPath);
    if (!groupedManifest.open(QIODevice::WriteOnly) ||
        groupedManifest.write(
            R"({"segments":[{"file_name":"grouped.lsrec"}]})") < 0) {
        return smoke_failure(__LINE__);
    }
    groupedManifest.close();
    if (!scope_ctrl.replay().loadManifest(QUrl::fromLocalFile(groupedManifestPath).toString()) ||
        !QTest::qWaitFor([&] { return scope_ctrl.replay().block_count() == 257 &&
                                     scope_ctrl.replay().position_text() == "Bloco 0"; }) ||
        !scope_ctrl.replay().seekOverviewBin(0) ||
        !QTest::qWaitFor([&] { const auto position = scope_ctrl.replay().position_text();
            return position.startsWith("Bloco 2") && position.contains("Lacuna"); })) {
        std::cerr << "Grouped overview did not seek to the discontinuity\n";
        return smoke_failure(__LINE__);
    }
    scope_ctrl.spectrum().set_channel(0);
    scope_ctrl.spectrum().set_size(256);
    scope_ctrl.spectrum().set_window(static_cast<int>(FftWindowType::Rectangular));
    scope_ctrl.spectrum().set_scale(static_cast<int>(FftScaleType::Linear));
    scope_ctrl.spectrum().set_enabled(true);
    scope_ctrl.math().set_channel_a(0);
    scope_ctrl.math().set_operator(static_cast<int>(dsp::MathOperator::Multiply));
    scope_ctrl.math().set_scalar_b(2);
    scope_ctrl.math().set_use_scalar_b(true);
    scope_ctrl.math().set_enabled(true);
    const auto replayAnalysisMatches = [&](double dc) {
        const std::vector<float> expectedMath(256, static_cast<float>(2 * dc));
        return QTest::qWaitFor([&] {
            const auto magnitudes = scope_ctrl.spectrum().magnitudes();
            return scope_ctrl.spectrum().valid() && magnitudes.size() == 129 &&
                std::abs(scope_ctrl.spectrum().window_duration() - 0.256) < 1e-9 &&
                magnitudes.front().toDouble() == dc && magnitudes[1].toDouble() == 0.0 &&
                scope_ctrl.math().samples_copy() == expectedMath;
        });
    };
    if (!replayAnalysisMatches(3.0) ||
        scope_ctrl.replay().gap_neighbor_action().isEmpty() ||
        scope_ctrl.get_channel_data_copy(0) != std::vector<float>(256, 3.0F) ||
        scope_ctrl.getMeasurement(0, "vmean") != QStringLiteral("3,00 V")) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.replay().showGapNeighbor();
    if (!replayAnalysisMatches(1.0) ||
        !scope_ctrl.replay().position_text().startsWith("Bloco 0") ||
        scope_ctrl.replay().block_number() != 1 ||
        blockSelector->property("value").toInt() != 1 ||
        scope_ctrl.get_channel_data_copy(0) != std::vector<float>(256, 1.0F) ||
        scope_ctrl.getMeasurement(0, "vmean") != QStringLiteral("1,00 V")) {
        return smoke_failure(__LINE__);
    }
    const auto displayedCsv = gapDir.filePath(QStringLiteral("bloco exibido.csv"));
    if (!groupedManifest.rename(groupedManifestPath + ".moved")) {
        return smoke_failure(__LINE__);
    }
    if (!resize_scene(window, TOUCH_KIOSK_VIEWPORT)) {
        return smoke_failure(__LINE__);
    }
    auto* displayedItem = window->findChild<QQuickItem*>("replayExportDisplayedBlockItem");
    if (!QTest::qWaitFor([&] { return exportFitsBanner(); }) ||
        !tapChannelControl(exportButton) || !QTest::qWaitFor([&] {
            return displayedItem && displayedItem->isVisible();
        }) ||
        !tapChannelControl(displayedItem) || !QTest::qWaitFor([&] {
            return exportDialog->property("visible").toBool() &&
                   exportDialog->property("displayedBlockOnly").toBool() &&
                   exportDialog->property("timeReference").toString() ==
                       "sample";
        }) ||
        !QMetaObject::invokeMethod(exportDialog, "close") ||
        !exportDialog->setProperty("selectedFile",
                                   QUrl::fromLocalFile(displayedCsv)) ||
        !QMetaObject::invokeMethod(exportDialog, "accepted") ||
        !QTest::qWaitFor([&] { return !scope_ctrl.replay().export_busy(); })) {
        return smoke_failure(__LINE__);
    }
    if (!resize_scene(window, replayWindowSize)) {
        return smoke_failure(__LINE__);
    }
    QFile displayedExport(displayedCsv);
    if (!displayedExport.open(QIODevice::ReadOnly)) {
        return smoke_failure(__LINE__);
    }
    const auto displayedContents = displayedExport.readAll();
    if (!displayedContents.contains("SampleIndex,CH1_V,Gap\n0,1.00000,0\n") ||
        !displayedContents.endsWith("\n255,1.00000,0\n")) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.replay().showGapNeighbor();
    if (!replayAnalysisMatches(3.0) ||
        !scope_ctrl.replay().position_text().startsWith("Bloco 2") ||
        scope_ctrl.replay().block_number() != 2 ||
        blockSelector->property("value").toInt() != 2 ||
        scope_ctrl.get_channel_data_copy(0) != std::vector<float>(256, 3.0F) ||
        scope_ctrl.getMeasurement(0, "vmean") != QStringLiteral("3,00 V")) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.spectrum().set_enabled(false);
    scope_ctrl.math().set_enabled(false);
    QFile resumedExport(gapDir.filePath(QStringLiteral("bloco após lacuna.csv")));
    if (!scope_ctrl.replay().exportCsv(resumedExport.fileName(),
                                       QStringLiteral("sample"), true) ||
        !QTest::qWaitFor([&] { return !scope_ctrl.replay().export_busy(); }) ||
        scope_ctrl.replay().export_text() !=
            QStringLiteral("Captura exportada com uma lacuna") ||
        !resumedExport.open(QIODevice::ReadOnly)) {
        return smoke_failure(__LINE__);
    }
    const auto resumedContents = resumedExport.readAll();
    if (!resumedContents.contains(
            "SampleIndex,CH1_V,Gap\n256,3.00000,1\n257,3.00000,0\n") ||
        !resumedContents.endsWith("\n511,3.00000,0\n")) {
        return smoke_failure(__LINE__);
    }
    if (!scope_ctrl.replay().seekOverviewBin(255) ||
        !QTest::qWaitFor([&] { const auto position = scope_ctrl.replay().position_text();
            return position.startsWith("Bloco 257") && position.contains("Lacuna no fim"); })) {
        std::cerr << "Terminal gap was not announced on the last block\n";
        return smoke_failure(__LINE__);
    }

    const auto terminalPath = gapDir.filePath(QStringLiteral("captura com lacuna terminal.lsrec"));
    block.sequence_id = 0;
    block.channels[0].assign(256, 3.0F);
    if (!writer.open(QFileInfo(terminalPath).filesystemFilePath(), 1000, 1) ||
        !writer.write_batch(block) ||
        !writer.close(true, recording::ClosureReason::Recovered, true, true) ||
        !scope_ctrl.replay().loadLsrec(terminalPath) || !QTest::qWaitFor([&] {
            return scope_ctrl.replay().position_text() == "Bloco 0";
        })) {
        return smoke_failure(__LINE__);
    }
    scope_ctrl.single();
    if (!QTest::qWaitFor([&] {
            return captureStatus->isVisible() &&
                   captureStatus->property("text").toString().contains("Lacuna no fim da sessão");
        }) ||
        scope_ctrl.get_channel_data_copy(0) != std::vector<float>(256, 3.0F) ||
        scope_ctrl.getMeasurement(0, "vmean") != QStringLiteral("3,00 V")) {
        return smoke_failure(__LINE__);
    }

    const auto recoveredPath = gapDir.filePath(QStringLiteral("sessão recuperada.JSON"));
    QFile recoveredManifest(recoveredPath);
    const QByteArray recoveredJson =
        R"({"trailing_omitted_segments":1,"segments":[{"file_name":"segmento2.lsrec","missing_segments_before":2}]})";
    if (!recoveredManifest.open(QIODevice::WriteOnly) ||
        recoveredManifest.write(recoveredJson) != recoveredJson.size()) {
        return smoke_failure(__LINE__);
    }
    recoveredManifest.close();
    auto* captureDialog = window->findChild<QObject*>("captureFileDialog");
    if (!captureStatus || !captureDialog ||
        !captureDialog->property("nameFilters")
             .toStringList()
             .value(0)
             .contains("*.JSON") ||
        !captureDialog->setProperty("selectedFile",
                                    QUrl::fromLocalFile(recoveredPath)) ||
        !QMetaObject::invokeMethod(captureDialog, "accepted") ||
        !QTest::qWaitFor([&] {
            const auto position = captureStatus->property("text").toString();
            return captureStatus->isVisible() && scope_ctrl.replay().block_number() == 1 &&
                   scope_ctrl.replay().block_count() == 1 &&
                   position.contains("Lacuna antes da sequência 2") && position.contains("Lacuna no fim") &&
                   position.contains("Duração da lacuna desconhecida");
        }) ||
        scope_ctrl.get_channel_data_copy(0) != std::vector<float>(256, 3.0F)) {
        std::cerr << "Recovered session did not show both gaps and the intact waveform\n";
        return smoke_failure(__LINE__);
    }
    const auto recoveredCsvPath = gapDir.filePath(QStringLiteral("recovered.csv"));
    if (!scope_ctrl.replay().exportCsv(recoveredCsvPath) ||
        !QTest::qWaitFor([&] { return !scope_ctrl.replay().export_busy(); }) ||
        scope_ctrl.replay().export_text() !=
            "Captura exportada com 2 lacunas") {
        return smoke_failure(__LINE__);
    }
    QFile recoveredCsv(recoveredCsvPath);
    if (!recoveredCsv.open(QIODevice::ReadOnly)) {
        return smoke_failure(__LINE__);
    }
    bool sawTerminalGap = false;
    bool sawRecoveredHeader = false;
    int recoveredRows = 0;
    while (!recoveredCsv.atEnd()) {
        const auto row = recoveredCsv.readLine().trimmed();
        if (row.startsWith('#')) {
            sawTerminalGap |= row == "# TerminalGapAtSampleIndex: 256";
        } else if (!sawRecoveredHeader) {
            sawRecoveredHeader = row == "Time_s,CH1_V,Gap";
        } else {
            const auto fields = row.split(',');
            if (fields.size() != 3 || fields[1] != "3.00000" ||
                fields[2] != (recoveredRows == 0 ? "1" : "0")) {
                return smoke_failure(__LINE__);
            }
            ++recoveredRows;
        }
    }
    if (!sawTerminalGap || recoveredRows != 256) {
        std::cerr << "Recovered session export did not preserve samples and gaps\n";
        return smoke_failure(__LINE__);
    }
    const auto recoveredBlockPath = gapDir.filePath(QStringLiteral("bloco final recuperado.csv"));
    QFile recoveredBlockCsv(recoveredBlockPath);
    if (!scope_ctrl.replay().exportCsv(recoveredBlockPath,
                                       QStringLiteral("sample"), true) ||
        !QTest::qWaitFor([&] { return !scope_ctrl.replay().export_busy(); }) ||
        scope_ctrl.replay().export_text() !=
            "Captura exportada com 2 lacunas" ||
        !recoveredBlockCsv.open(QIODevice::ReadOnly)) {
        return smoke_failure(__LINE__);
    }
    const auto recoveredBlockContents = recoveredBlockCsv.readAll();
    if (!recoveredBlockContents.contains("# TerminalGapAtSampleIndex: 256\n") ||
        !recoveredBlockContents.contains(
            "SampleIndex,CH1_V,Gap\n0,3.00000,1\n") ||
        !recoveredBlockContents.endsWith("\n255,3.00000,0\n")) {
        return smoke_failure(__LINE__);
    }
    QFile brokenReplayManifest(gapDir.filePath(QStringLiteral("broken-replay.json")));
    if (!brokenReplayManifest.open(QIODevice::WriteOnly) ||
        brokenReplayManifest.write("{") != 1) {
        return smoke_failure(__LINE__);
    }
    brokenReplayManifest.close();
    const auto* playbackButton = window->findChild<QQuickItem*>("runButton");
    if (!scope_ctrl.replay().loadManifest(brokenReplayManifest.fileName()) ||
        !scope_ctrl.replay().indexing() || !playbackButton ||
        playbackButton->isEnabled() || blockSelector->isEnabled() ||
        !QTest::qWaitFor([&] {
            const auto status = captureStatus->property("text").toString();
            return status.startsWith("Falha ao abrir sessão") && status.contains("Ferramentas da captura");
        }) ||
        scope_ctrl.replay().indexing() || !playbackButton->isEnabled() ||
        !blockSelector->isEnabled() || scope_ctrl.replay().block_count() != 1 ||
        scope_ctrl.get_channel_data_copy(0) != std::vector<float>(256, 3.0F)) {
        std::cerr << "Invalid manifest did not leave the previous replay available with recovery guidance\n";
        return smoke_failure(__LINE__);
    }

    {
        if (replayRate->property("hz").toDouble() != 2000) {
            return smoke_failure(__LINE__);
        }
        QFile nativeCsv(gapDir.filePath(QStringLiteral("captura legada Ω.CSV")));
        if (!nativeCsv.open(QIODevice::WriteOnly) ||
            nativeCsv.write("#CLOCK=0.0005\r\n#SIZE=3\r\n#PROBE=0\r\n#VOLTDIV=6\r\n-1,0,0\r\n0,0,0\r\n2,0,0\r\n") < 0) {
            return smoke_failure(__LINE__);
        }
        nativeCsv.close();
        const auto backgroundExport = gapDir.filePath(QStringLiteral("background-export.csv"));
        if (!scope_ctrl.replay().exportCsv(backgroundExport)) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.setChannelCustomProbe(0, QStringLiteral("Pinça de teste"), 20.0, QStringLiteral("A"), 0.5);
        if (!captureDialog ||
            !captureDialog->setProperty(
                "selectedFile", QUrl::fromLocalFile(nativeCsv.fileName())) ||
            !QMetaObject::invokeMethod(captureDialog, "accepted") ||
            !scope_ctrl.replay().csv_loaded() ||
            scope_ctrl.sample_timing_available() ||
            scope_ctrl.get_channel_data_copy(0) !=
                std::vector<float>({-1, 0, 2}) ||
            scope_ctrl.getChannelUnit(0) != QStringLiteral("V") ||
            scope_ctrl.getMeasurement(0, "vpp") != "3,00 V" ||
            replayRate->property("text").toString() != QStringLiteral("—")) {
            return smoke_failure(__LINE__);
        }
        if (scope_ctrl.can_export_replay() ||
            !scope_ctrl.replay().export_busy() || !exportFitsBanner() ||
            exportButton->property("text").toString() !=
                QStringLiteral("Cancelar exportação") ||
            !captureStatus->property("text").toString().contains(
                scope_ctrl.replay().export_text())) {
            return smoke_failure(__LINE__);
        }
        if (!QTest::qWaitFor(
                [&] { return !scope_ctrl.replay().export_busy(); }) ||
            exportButton->isVisible()) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.reference().capture(0);
        if (!scope_ctrl.reference().valid() ||
            scope_ctrl.reference().sample_rate() != 0.0 ||
            scope_ctrl.reference().unit() != QStringLiteral("V") ||
            scope_ctrl.reference().samples_copy() !=
                std::vector<float>({-1, 0, 2})) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.start();
        scope_ctrl.single();
        if (scope_ctrl.is_running() ||
            scope_ctrl.replay().loadScopeCsv(nativeCsv.fileName() +
                                             ".missing") ||
            scope_ctrl.replay().position_text() !=
                QStringLiteral("Não foi possível abrir o CSV.") ||
            scope_ctrl.get_channel_data_copy(0) !=
                std::vector<float>({-1, 0, 2})) {
            return smoke_failure(__LINE__);
        }
        QFile malformedCsv(nativeCsv.fileName());
        if (!malformedCsv.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            malformedCsv.write(
                "#CLOCK=0.0005\n#SIZE=2\n#PROBE=0\n#VOLTDIV=6\n1,0,0\n") < 0) {
            return smoke_failure(__LINE__);
        }
        malformedCsv.close();
        if (!QMetaObject::invokeMethod(captureDialog, "accepted") ||
            !captureStatus->property("text").toString().contains("#SIZE") ||
            scope_ctrl.get_channel_data_copy(0) !=
                std::vector<float>({-1, 0, 2})) {
            return smoke_failure(__LINE__);
        }

        QFile nativeDrc(gapDir.filePath(QStringLiteral("captura legada Ω.0.DRC")));
        QFile nextDrc(gapDir.filePath(QStringLiteral("captura legada Ω.2.DRC")));
        QByteArray drc(0x14 + 30 + 7 * 4 + 2968, '\0');
        drc[0x14] = 1;
        constexpr char firstFrame[]{2, 0, 0, 0, 6, 0, 17, 0, 20, 0, 32, 0};
        constexpr char nextFrame[]{2, 0, 0, 0, 6, 0, 17, 0, 45, 0, 60, 0};
        const auto writeSegment = [&](QFile &file, QByteArray frame) {
            if (!file.open(QIODevice::WriteOnly)) {
                return false;
            }
            const auto complete = file.write(drc) == drc.size() && file.write(frame) == frame.size();
            file.close();
            return complete;
        };
        if (!writeSegment(nativeDrc,
                          QByteArray(firstFrame, sizeof(firstFrame))) ||
            !writeSegment(nextDrc,
                          QByteArray(nextFrame, sizeof(nextFrame)) +
                              QByteArray(firstFrame, sizeof(firstFrame) - 1))) {
            return smoke_failure(__LINE__);
        }
        if (!captureDialog->setProperty(
                "selectedFile", QUrl::fromLocalFile(nativeDrc.fileName())) ||
            !QMetaObject::invokeMethod(captureDialog, "accepted") ||
            !QTest::qWaitFor(
                [&] { return scope_ctrl.replay().drc_loaded(); }) ||
            scope_ctrl.replay().block_count() != 2 ||
            scope_ctrl.replay().block_number() != 1 ||
            scope_ctrl.sample_timing_available() ||
            scope_ctrl.getChannelUnit(0) != "V" ||
            !scope_ctrl.replay().seekBlock(2) ||
            scope_ctrl.replay().block_number() != 2 ||
            !scope_ctrl.replay().position_text().contains("Lacuna antes") ||
            !scope_ctrl.replay().position_text().contains("Lacuna após") ||
            !scope_ctrl.replay().position_text().contains(
                "Segmentos com erro de leitura: 1") ||
            scope_ctrl.get_channel_data_copy(0) !=
                std::vector<float>({std::bit_cast<float>(0x3db535b4U),
                                    std::bit_cast<float>(0x3df0f303U)})) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.start();
        if (scope_ctrl.is_running() || scope_ctrl.replay().seekTime(0.0)) {
            return smoke_failure(__LINE__);
        }
        QFile dfrAlias(gapDir.filePath(QStringLiteral("captura legada Ω.DFR")));
        if (!dfrAlias.open(QIODevice::WriteOnly)) {
            return smoke_failure(__LINE__);
        }
        dfrAlias.close();
        if (!captureDialog->setProperty(
                "selectedFile", QUrl::fromLocalFile(dfrAlias.fileName())) ||
            !QMetaObject::invokeMethod(captureDialog, "accepted") ||
            !QTest::qWaitFor([&] {
                return scope_ctrl.replay().drc_loaded() &&
                       scope_ctrl.replay().block_count() == 2 &&
                       scope_ctrl.replay().block_number() == 1;
            })) {
            return smoke_failure(__LINE__);
        }
        const auto drcCsv = gapDir.filePath(QStringLiteral("sessão DRC.csv"));
        if (!exportButton->isVisible() ||
            !QMetaObject::invokeMethod(exportButton, "clicked") ||
            !QTest::qWaitFor(
                [&] { return exportDialog->property("visible").toBool(); }) ||
            !QMetaObject::invokeMethod(exportDialog, "close") ||
            !exportDialog->setProperty("selectedFile",
                                       QUrl::fromLocalFile(drcCsv)) ||
            !QMetaObject::invokeMethod(exportDialog, "accepted") ||
            !QTest::qWaitFor(
                [&] { return !scope_ctrl.replay().export_busy(); }) ||
            scope_ctrl.replay().export_text() !=
                QStringLiteral("Captura exportada com 2 lacunas")) {
            return smoke_failure(__LINE__);
        }
        QFile drcOutput(drcCsv);
        if (!drcOutput.open(QIODevice::ReadOnly)) {
            return smoke_failure(__LINE__);
        }
        const auto drcCsvContents = drcOutput.readAll();
        if (!drcCsvContents.contains(
                "Unit,GapBeforeFrame,TerminalGapAfterFrame\n") ||
            !drcCsvContents.contains("\n0,1,0,0,6,17,20,") ||
            !drcCsvContents.contains("\n1,1,0,0,6,17,45,") ||
            !drcCsvContents.endsWith(",V,1,1\n")) {
            return smoke_failure(__LINE__);
        }
        if (!captureDialog->setProperty(
                "selectedFile", QUrl::fromLocalFile(nativeCsv.fileName()))) {
            return smoke_failure(__LINE__);
        }

        presentation::OscilloscopeController xy;
        xy.stop();
        core::SampleBatch unknownClock;
        unknownClock.sample_rate_hz = 50'000;
        unknownClock.time_quality = core::TimeQuality::Unknown;
        unknownClock.channels[0].assign(256, 1.0F);
        unknownClock.channels[1].assign(256, 2.0F);
        auto hostClock = unknownClock;
        hostClock.sample_rate_hz = 2000;
        hostClock.time_quality = core::TimeQuality::HostMonotonic;
        scope_ctrl.update_channel_measurements(hostClock);
        if (!replayRate->property("text").toString().startsWith(
                QStringLiteral("≈ "))) {
            return smoke_failure(__LINE__);
        }
        hostClock.time_quality = core::TimeQuality::HardwareClock;
        scope_ctrl.update_channel_measurements(hostClock);
        if (replayRate->property("text").toString().startsWith(
                QStringLiteral("≈ "))) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.update_channel_measurements(unknownClock);
        if (replayRate->property("hz").toDouble() != 0 ||
            replayRate->property("text").toString() != QStringLiteral("—")) {
            return smoke_failure(__LINE__);
        }
        const auto unknownPath = gapDir.filePath(QStringLiteral("unknown-clock.lsrec"));
        auto timedBlock = unknownClock;
        timedBlock.sequence_id = 1;
        timedBlock.time_quality = core::TimeQuality::HardwareClock;
        timedBlock.channels[0].assign(256, 3.0F);
        if (!writer.open(QFileInfo(unknownPath).filesystemFilePath(), 50'000,
                         3) ||
            !writer.write_batch(unknownClock) ||
            !writer.write_batch(timedBlock) || !writer.close()) {
            return smoke_failure(__LINE__);
        }
        const auto unknownCsv = gapDir.filePath(QStringLiteral("unknown-clock.csv"));
        if (!scope_ctrl.replay().loadLsrec(unknownPath) ||
            !QTest::qWaitFor([&] {
                return scope_ctrl.replay().position_text() == "Bloco 0";
            }) ||
            scope_ctrl.replay().csv_loaded() ||
            scope_ctrl.replay().drc_loaded() ||
            scope_ctrl.sample_timing_available() ||
            !scope_ctrl.replay().exportCsv(unknownCsv) || !QTest::qWaitFor([&] {
                return !scope_ctrl.replay().export_busy();
            }) ||
            scope_ctrl.replay().export_text() != "Captura exportada") {
            return smoke_failure(__LINE__);
        }
        QFile unknownExport(unknownCsv);
        if (!unknownExport.open(QIODevice::ReadOnly)) {
            return smoke_failure(__LINE__);
        }
        const auto unknownContents = unknownExport.readAll();
        if (!unknownContents.contains(
                "SampleIndex,CH1_V,CH2_V,Gap\n0,1.00000,2.00000,0\n") ||
            !unknownContents.contains(
                "\n255,1.00000,2.00000,0\n256,3.00000,2.00000,0\n") ||
            !unknownContents.endsWith("\n511,3.00000,2.00000,0\n")) {
            return smoke_failure(__LINE__);
        }
        QFile unknownReport(gapDir.filePath(QStringLiteral("unknown-clock.html")));
        if (!scope_ctrl.exportHtmlReport(unknownReport.fileName(),
                                         {{"include_waveform_image", false}}) ||
            !unknownReport.open(QIODevice::ReadOnly)) {
            return smoke_failure(__LINE__);
        }
        const auto reportContents = unknownReport.readAll();
        if (!reportContents.contains("Índice de amostra</span>") ||
            !reportContents.contains(">Unknown</span>")) {
            return smoke_failure(__LINE__);
        }
        if (!scope_ctrl.reference().valid() ||
            scope_ctrl.reference().sample_rate() != 0.0 ||
            scope_ctrl.reference().samples_copy() !=
                std::vector<float>({-1, 0, 2})) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.reference().clear();
        QFile mixedTimingManifest(gapDir.filePath(QStringLiteral("mixed-clock.json")));
        const QByteArray mixedTimingJson = R"({"segments":[{"file_name":"unknown-clock.lsrec"}]})";
        if (!mixedTimingManifest.open(QIODevice::WriteOnly) ||
            mixedTimingManifest.write(mixedTimingJson) !=
                mixedTimingJson.size()) {
            return smoke_failure(__LINE__);
        }
        mixedTimingManifest.close();
        auto* displayedTime = window->findChild<QQuickItem*>("replayExportDisplayedTimeItem");
        if (!scope_ctrl.replay().loadManifest(mixedTimingManifest.fileName()) ||
            !QTest::qWaitFor([&] {
                return !scope_ctrl.replay().indexing() &&
                       scope_ctrl.replay().position_text() == "Bloco 0";
            }) ||
            !displayedTime || displayedTime->isEnabled() ||
            !scope_ctrl.replay().seekBlock(2) || !QTest::qWaitFor([&] {
                return scope_ctrl.replay().position_text() == "Bloco 1" &&
                       scope_ctrl.sample_timing_available();
            })) {
            return smoke_failure(__LINE__);
        }
        QFile timedExport(gapDir.filePath(QStringLiteral("timed-block.csv")));
        if (!QTest::qWaitFor(exportFitsBanner) ||
            !tapChannelControl(exportButton) || !QTest::qWaitFor([&] {
                return displayedTime->isVisible() && displayedTime->isEnabled();
            }) ||
            !tapChannelControl(displayedTime) || !QTest::qWaitFor([&] {
                return exportDialog->property("visible").toBool() &&
                       exportDialog->property("displayedBlockOnly").toBool() &&
                       exportDialog->property("timeReference")
                           .toString()
                           .isEmpty();
            }) ||
            !QMetaObject::invokeMethod(exportDialog, "close") ||
            !exportDialog->setProperty(
                "selectedFile", QUrl::fromLocalFile(timedExport.fileName())) ||
            !QMetaObject::invokeMethod(exportDialog, "accepted") ||
            !QTest::qWaitFor(
                [&] { return !scope_ctrl.replay().export_busy(); }) ||
            !timedExport.open(QIODevice::ReadOnly) ||
            !timedExport.readAll().contains(
                "Time_s,CH1_V,CH2_V,Gap\n0.000000000,3.00000,2.00000,0\n")) {
            return smoke_failure(__LINE__);
        }
        scope_ctrl.set_mode(0);
        scope_ctrl.stop();
        if (!QMetaObject::invokeMethod(captureDialog, "accepted") ||
            !captureStatus->property("visible").toBool() ||
            !captureStatus->property("text").toString().contains("#SIZE") ||
            scope_ctrl.mode() != 0 || scope_ctrl.replay().csv_loaded()) {
            return smoke_failure(__LINE__);
        }
        auto knownClock = unknownClock;
        knownClock.time_quality = core::TimeQuality::HardwareClock;
        for (size_t i = 0; i < knownClock.channels[0].size(); ++i) {
            knownClock.channels[0][i] = std::sin(static_cast<double>(i) * 0.1);
        }
        xy.spectrum().set_enabled(true);
        xy.math().set_enabled(true);
        xy.xy().set_enabled(true);
        xy.update_channel_measurements(knownClock);
        if (!xy.math().valid() || !xy.xy().valid()) {
            return smoke_failure(__LINE__);
        }
        if (!xy.sample_timing_available() || xy.sample_timing_inferred()) {
            return smoke_failure(__LINE__);
        }
        if (!QTest::qWaitFor([&] { return xy.spectrum().valid(); })) {
            return smoke_failure(__LINE__);
        }
        xy.cursors().set_mode(3);
        xy.cursors().set_time1(0.001);
        xy.cursors().set_time2(0.002);
        xy.cursors().set_voltage1(1);
        xy.cursors().set_voltage2(2);
        if (xy.cursors().delta_time() == "---") {
            return smoke_failure(__LINE__);
        }
        xy.update_channel_measurements(unknownClock);
        if (xy.sample_timing_available() || xy.sample_timing_inferred()) {
            return smoke_failure(__LINE__);
        }
        if (xy.spectrum().valid() || xy.math().valid() || xy.xy().valid()) {
            return smoke_failure(__LINE__);
        }
        if (xy.cursors().delta_time() != "---" ||
            xy.cursors().delta_voltage() == "---") {
            return smoke_failure(__LINE__);
        }
        xy.cursors().set_mode(4);
        if (xy.cursors().delta_time() != "---" ||
            xy.cursors().delta_voltage() != "---") {
            return smoke_failure(__LINE__);
        }
        xy.reference().capture(0);
        if (!xy.reference().valid() || xy.reference().sample_rate() != 0.0) {
            return smoke_failure(__LINE__);
        }
        xy.cursors().set_source_index(9);
        if (xy.cursors().delta_time() != "---" ||
            xy.cursors().delta_voltage() != "---") {
            return smoke_failure(__LINE__);
        }
        xy.cursors().set_source_index(0);
        xy.cursors().set_mode(0);
        xy.math().set_enabled(false);
        xy.xy().set_enabled(false);
        xy.spectrum().set_enabled(false);
        for (const auto& diagnosis : {xy.automotive().runIgnitionAnalysis(), xy.automotive().runCrankshaftAnalysis(),
                                     xy.automotive().runInjectorAnalysis(), xy.automotive().runCkpCmpCorrelation()}) {
            const auto reason = diagnosis.value("quality_assessment", diagnosis.value("diagnostic_summary"));
            if (diagnosis.value("valid").toBool() ||
                !reason.toString().contains("Taxa de amostragem")) {
                return smoke_failure(__LINE__);
            }
        }
        QQuickWindow xyWindow;
        xyWindow.setColor(Qt::black);
        xyWindow.resize(400, 240);
        auto* waveform = new qml::WaveformSceneGraphItem(xyWindow.contentItem());
        waveform->setSize(QSizeF(400, 240));
        waveform->set_controller(&xy);
        waveform->set_show_grid(false);
        waveform->set_show_ground_markers(false);
        xy.setChannelVoltDiv(0, 1);
        xy.setChannelVoltDiv(1, 1);
        xy.setChannelOffset(0, 0);
        xy.setChannelOffset(1, 0);
        xy.xy().set_channel_x(0);
        xy.xy().set_channel_y(1);
        xy.xy().set_enabled(true);
        core::SampleBatch gapped;
        gapped.sample_rate_hz = 1000;
        gapped.channels[0] = {-3, -2, 0, 2, 3};
        gapped.channels[1] = {0, 0, std::numeric_limits<float>::quiet_NaN(), 0, 0};
        xy.update_channel_measurements(gapped);
        xyWindow.show();
        const auto cyan = [](const QImage &image, double relX) {
            if (image.isNull()) {
                return false;
            }
            const auto x = static_cast<int>(image.width() * relX);
            for (int y = image.height() / 2 - 2; y <= image.height() / 2 + 2; ++y) {
                const auto color = image.pixelColor(x, y);
                if (color.red() < 32 && color.green() > 100 &&
                    color.blue() > 140) {
                    return true;
                }
            }
            return false;
        };
        QImage xyFrame;
        if (!QTest::qWaitFor([&] {
                xyFrame = xyWindow.grabWindow();
                return cyan(xyFrame, 0.25) && cyan(xyFrame, 0.75);
            }) || cyan(xyFrame, 0.5)) {
            std::cerr << "FAIL: X-Y renderer did not preserve the gap between two valid traces\n";
            return smoke_failure(__LINE__);
        }
        constexpr double narrowScale = 1e-100;
        xy.setChannelVoltDiv(0, narrowScale);
        xy.setChannelVoltDiv(1, narrowScale);
        xy.setChannelVoltDiv(0, std::numeric_limits<double>::infinity());
        xy.setChannelOffset(1, std::numeric_limits<double>::quiet_NaN());
        if (xy.getChannelVoltDiv(0) != narrowScale ||
            xy.getChannelOffset(1) != 0.0) {
            return smoke_failure(__LINE__);
        }
        gapped.channels[0] = {0, std::numeric_limits<float>::max()};
        gapped.channels[1] = {0, 0};
        xy.update_channel_measurements(gapped);
        if (!QTest::qWaitFor([&] {
                xyFrame = xyWindow.grabWindow();
                return cyan(xyFrame, 0.51) && cyan(xyFrame, 0.75) && !cyan(xyFrame, 0.25);
            }, 1000)) {
            std::cerr << "center/right/left: " << cyan(xyFrame, 0.51) << '/'
                      << cyan(xyFrame, 0.75) << '/' << cyan(xyFrame, 0.25) << '\n';
            std::cerr << "FAIL: X-Y trace did not extend from the origin with an extreme scale\n";
            return smoke_failure(__LINE__);
        }
        xy.setChannelVoltDiv(0, 1);
        xy.setChannelVoltDiv(1, 1);
        xy.xy().set_enabled(false);
        xy.math().set_channel_a(0);
        xy.math().set_channel_b(1);
        xy.math().set_operator(static_cast<int>(dsp::MathOperator::Divide));
        xy.math().set_enabled(true);
        gapped.channels[0].assign(9, 0);
        gapped.channels[1] = {1, 1, 1, 0, 0, 0, 1, 1, 1};
        xy.update_channel_measurements(gapped);
        const auto magenta = [](const QImage &image, double relX) {
            if (image.isNull()) {
                return false;
            }
            const auto x = static_cast<int>(image.width() * relX);
            for (int y = image.height() / 2 - 2; y <= image.height() / 2 + 2; ++y) {
                const auto color = image.pixelColor(x, y);
                if (color.red() > 140 && color.green() < 100 &&
                    color.blue() > 150) {
                    return true;
                }
            }
            return false;
        };
        if (!QTest::qWaitFor([&] {
                xyFrame = xyWindow.grabWindow();
                return magenta(xyFrame, 0.125) && magenta(xyFrame, 0.875);
            }) || magenta(xyFrame, 0.5)) {
            std::cerr << "FAIL: MATH renderer did not preserve the division-by-zero gap\n";
            return smoke_failure(__LINE__);
        }
    }

    scope_ctrl.stop();
    std::cout << "\nAll Qt Quick Scene Graph Visual Smoke Tests Passed Successfully!\n" << std::flush;
    return 0;
}

TEST(QuickSmokeTest, MainWindowAndSceneGraph) {
    int argc = 1;
    char arg0[] = "librescope_quick_tests";
    char* argv[] = {arg0, nullptr};
    EXPECT_EQ(run_quick_smoke(argc, argv), 0);
}

#include <string_view>

int main(int argc, char* argv[]) {
    if (argc >= 2) {
        const std::string_view arg1(argv[1]);
        if (arg1 == "--observe-service" || arg1.starts_with("--exercise-") ||
            arg1 == "--benchmark-replay" || arg1 == "--benchmark-frames") {
            return run_quick_smoke(argc, argv);
        }
    }
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
