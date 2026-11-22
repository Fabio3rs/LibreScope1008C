#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QPixmap>
#include <QImage>
#include <QDateTime>
#include <QFontDatabase>
#include <iostream>
#include <filesystem>
#include <thread>
#include <chrono>
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/generator_controller.hpp"
#include "qml/waveform_scenegraph_item.hpp"
#include "qml/generator_scenegraph_item.hpp"

using namespace hantek;

int main(int argc, char* argv[]) {
    std::cout << "=== Hantek 1008C - Qt Quick Scene Graph Visual Smoke Test ===\n" << std::flush;

    // qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_FONTDIR", "C:\\Windows\\Fonts");

    QGuiApplication app(argc, argv);

    if (std::filesystem::exists("C:/Windows/Fonts/segoeui.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
        app.setFont(QFont("Segoe UI", 9));
    } else if (std::filesystem::exists("C:/Windows/Fonts/arial.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/arial.ttf");
        app.setFont(QFont("Arial", 9));
    }

    qmlRegisterType<qml::WaveformSceneGraphItem>("HantekQml", 1, 0, "WaveformSceneGraphItem");
    qmlRegisterType<qml::GeneratorSceneGraphItem>("HantekQml", 1, 0, "GeneratorSceneGraphItem");
    qmlRegisterType<presentation::OscilloscopeController>("HantekQml", 1, 0, "OscilloscopeController");
    qmlRegisterType<presentation::GeneratorController>("HantekQml", 1, 0, "GeneratorController");

    presentation::OscilloscopeController scope_ctrl;
    presentation::GeneratorController gen_ctrl;

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("scopeController", &scope_ctrl);
    engine.rootContext()->setContextProperty("generatorController", &gen_ctrl);

    std::string qml_path = "qml/MainWindow.qml";
    if (!std::filesystem::exists(qml_path) && std::filesystem::exists("../qml/MainWindow.qml")) {
        qml_path = "../qml/MainWindow.qml";
    }

    std::cout << "[RUN ] Loading QML Tree (" << qml_path << ") ... " << std::flush;
    engine.load(QUrl::fromLocalFile(QString::fromStdString(qml_path)));
    if (engine.rootObjects().isEmpty()) {
        std::cerr << "FAIL: engine.rootObjects() is empty\n";
        return 1;
    }
    std::cout << "OK\n" << std::flush;

    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window) {
        std::cerr << "FAIL: Root object is not a QQuickWindow\n";
        return 1;
    }

    window->show();

    auto api = window->rendererInterface()->graphicsApi();
    const char* api_name = "Unknown";
    switch (api) {
        case QSGRendererInterface::Software: api_name = "Software"; break;
        case QSGRendererInterface::OpenGL: api_name = "OpenGL / OpenGL ES"; break;
        case QSGRendererInterface::Direct3D11: api_name = "Direct3D 11"; break;
        case QSGRendererInterface::Vulkan: api_name = "Vulkan"; break;
        case QSGRendererInterface::Metal: api_name = "Metal"; break;
        case QSGRendererInterface::Direct3D12: api_name = "Direct3D 12"; break;
        default: break;
    }
    std::cout << "[INFO] Active Graphics RHI API: " << api_name << "\n" << std::flush;

    // Passo 1: Layout & Verificação de Dimensões
    std::cout << "[RUN ] Window Layout & Presentation (1240x780) ... " << std::flush;
    if (window->width() < 800 || window->height() < 500) {
        std::cerr << "FAIL: Dimensões inválidas (" << window->width() << "x" << window->height() << ")\n";
        return 1;
    }
    std::cout << "OK (" << window->width() << "x" << window->height() << ")\n" << std::flush;

    // Passo 2: Carregamento de Captura AMR Real
    std::cout << "[RUN ] AMR Real Capture Loading (AM_ACTUATORS_CCSV.amr) ... " << std::flush;
    bool loaded = scope_ctrl.loadAmrFile("Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr");
    if (!loaded) {
        std::cerr << "FAIL: loadAmrFile returned false\n";
        return 1;
    }
    std::cout << "OK\n" << std::flush;

    // Passo 3: Ativação dos 8 canais simultâneos
    std::cout << "[RUN ] 8 Analog Channels Activation ... " << std::flush;
    for (int i = 0; i < 8; ++i) {
        scope_ctrl.setChannelActive(i, true);
    }
    std::cout << "OK (All 8 channels enabled)\n" << std::flush;

    // Passo 4: Preset Automotivo de Ignição Secundária
    std::cout << "[RUN ] Automotive Preset Selection (IGN_SECONDARY_PL) ... " << std::flush;
    bool preset_ok = scope_ctrl.applyPreset("IGN_SECONDARY_PL");
    if (!preset_ok) {
        std::cerr << "FAIL: applyPreset returned false\n";
        return 1;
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
        return 1;
    }

    std::filesystem::create_directories("docs/screenshots");
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMddTHHmmss");
    QString filename_latest = "docs/screenshots/QtQuick-MainWindow-Latest.png";
    QString filename_stamped = QString("docs/screenshots/QtQuick-MainWindow-%1.png").arg(timestamp);

    grabImg.save(filename_latest);
    grabImg.save(filename_stamped);
    std::cout << "OK (Salvo: " << filename_latest.toStdString() << ")\n" << std::flush;

    std::cout << "\nQt Quick Scene Graph Visual Smoke Test Passed Successfully!\n" << std::flush;
    return 0;
}
