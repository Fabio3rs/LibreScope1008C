#include <QGuiApplication>
#include "capture_maintenance.hpp"
#include "usb_calibration_tool.hpp"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QFontDatabase>
#include <iostream>
#include <filesystem>
#include <memory>
#include <optional>
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/generator_controller.hpp"
#include "qml/waveform_scenegraph_item.hpp"
#include "qml/generator_scenegraph_item.hpp"
#include "qml/interface_preferences.hpp"

using namespace hantek;

int main(int argc, char* argv[]) {
    // Configura estilo cross-platform e atributos de apresentação gráfica para baixa latência
    qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    QQuickWindow::setDefaultAlphaBuffer(false);

    const QStringList raw_args = [argc, argv]() {
        QStringList list;
        for (int i = 0; i < argc; ++i) {
            list.append(QString::fromLocal8Bit(argv[i]));
        }
        return list;
    }();

    if (raw_args.contains("--help") || raw_args.contains("-h")) {
        std::cout << "Uso: hantek_quick [opções]\n\n"
                  << "Opções de interface e execução:\n"
                  << "  --kiosk          Inicia em modo tela cheia dedicado (kiosk touch-first)\n"
                  << "  --no-cursor      Oculta o cursor do mouse (para telas exclusivamente touch)\n"
                  << "  --software       Força o backend de renderização por software do Scene Graph\n"
                  << "  --service        Inicia conectado ao serviço local (librescope_acqd --serve)\n"
                  << "  --endpoint NOME  Nome do serviço local (padrão: librescope)\n"
                  << "  --settings ARQ   Guarda as preferências da interface neste arquivo INI\n"
                  << "  --help, -h       Exibe esta mensagem de ajuda\n\n"
                  << "Variáveis de ambiente suportadas:\n"
                  << "  QSG_RHI_BACKEND  opengl | vulkan | d3d11\n"
                  << "  QT_QUICK_BACKEND software\n";
        return 0;
    }

    if (raw_args.contains("--software")) {
        qputenv("QT_QUICK_BACKEND", "software");
    }
    // wayfire (Raspberry Pi OS Bookworm) draws its own title bar and Qt 6.4
    // adds a second one, taking ~30 px of a 600 px screen. An explicit
    // setting from the user still wins.
    if (!qEnvironmentVariableIsSet("QT_WAYLAND_DISABLE_WINDOWDECORATION") &&
        qgetenv("DESKTOP_SESSION").contains("wayfire")) {
        qputenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1");
    }

    QGuiApplication app(argc, argv);
    Q_INIT_RESOURCE(qml);
    app.setApplicationName("Hantek 1008C Native (Qt Quick)");
    app.setOrganizationName("HantekLinux");

    const bool is_kiosk = app.arguments().contains("--kiosk");
    const bool no_cursor = app.arguments().contains("--no-cursor");
    if (no_cursor) {
        QGuiApplication::setOverrideCursor(Qt::BlankCursor);
    }

    // Diagnóstico RHI e API gráfica do Scene Graph
    const char* rhi_env = std::getenv("QSG_RHI_BACKEND");
    std::cout << "========================================================\n"
              << " Hantek 1008C Native - Qt Quick Scene Graph Frontend\n"
              << "========================================================\n"
              << " Qt Version: " << qVersion() << "\n"
              << " Configured QSG_RHI_BACKEND: " << (rhi_env ? rhi_env : "(Default RHI Auto-Detect)") << "\n";

    // Carrega fontes de sistema
    constexpr int WINDOWS_UI_FONT_POINTS = 9;
    if (std::filesystem::exists("C:/Windows/Fonts/segoeui.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
        app.setFont(QFont("Segoe UI", WINDOWS_UI_FONT_POINTS));
    } else if (std::filesystem::exists("C:/Windows/Fonts/arial.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/arial.ttf");
        app.setFont(QFont("Arial", WINDOWS_UI_FONT_POINTS));
    }

    // Registra os componentes C++ Scene Graph e Singletons para uso no QML
    qmlRegisterType<qml::WaveformSceneGraphItem>("HantekQml", 1, 0, "WaveformSceneGraphItem");
    qmlRegisterType<qml::GeneratorSceneGraphItem>("HantekQml", 1, 0, "GeneratorSceneGraphItem");
    qmlRegisterType<presentation::OscilloscopeController>("HantekQml", 1, 0, "OscilloscopeController");
    qmlRegisterUncreatableType<presentation::GeneratorController>(
        "HantekQml", 1, 0, "GeneratorController", "Provided by the application");
    qmlRegisterSingletonType(QUrl("qrc:/qml/ScopeTheme.qml"), "HantekQml", 1, 0, "ScopeTheme");
    qmlRegisterSingletonType(QUrl("qrc:/qml/I18n.qml"), "HantekQml", 1, 0, "I18n");

    presentation::OscilloscopeController scope_ctrl;
    presentation::GeneratorController gen_ctrl(scope_ctrl);

    // Per-instance resources: --endpoint selects the local service and
    // --settings keeps interface preferences in an INI file instead of the
    // user's default store, so independent instances do not share state.
    const auto args = app.arguments();
    const auto option = [&](const QString& name) {
        const auto index = args.indexOf(name);
        return index >= 0 && index + 1 < args.size() ? std::optional<QString>(args[index + 1]) : std::nullopt;
    };
    if (args.contains("--endpoint") && !option("--endpoint")) {
        std::cerr << "--endpoint requires a service name\n";
        return 2;
    }
    if (args.contains("--settings") && !option("--settings")) {
        std::cerr << "--settings requires a file path\n";
        return 2;
    }
    if (const auto endpoint = option("--endpoint")) {
        scope_ctrl.set_service_endpoint(*endpoint);
    }
    // A kiosk opened while the daemon records headless should show that
    // session, not the built-in simulator.
    if (args.contains("--service")) {
        scope_ctrl.set_mode(2);
    }
    const auto settings_file = option("--settings");
    auto preferences = settings_file ? std::make_unique<QSettings>(*settings_file, QSettings::IniFormat)
                                     : std::make_unique<QSettings>();
    qml::bind_interface_preferences(scope_ctrl, *preferences);

    qml::CaptureMaintenance capture_maintenance;
    qml::UsbCalibrationTool usb_calibration(scope_ctrl);
    QQmlApplicationEngine engine;

    // Registra caminhos de importação do QML
    engine.addImportPath("qml");

    // Injeta os controladores no contexto raiz do QML
    engine.rootContext()->setContextProperty("scopeController", &scope_ctrl);
    engine.rootContext()->setContextProperty("captureMaintenance", &capture_maintenance);
    engine.rootContext()->setContextProperty("usbCalibrationTool", &usb_calibration);
    engine.rootContext()->setContextProperty("generatorController", &gen_ctrl);

    const QUrl url("qrc:/qml/MainWindow.qml");
    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        std::cerr << "ERRO: Falha ao carregar interface QML!\n";
        return -1;
    }

    // Wait for the compositor and Scene Graph to configure the first frame.
    auto* rootWin = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (rootWin) {
        QObject::connect(rootWin, &QQuickWindow::frameSwapped, rootWin, [rootWin, is_kiosk] {
            std::cout << " Active Graphics API: " << rootWin->rendererInterface()->graphicsApi() << "\n"
                      << " Render Window Size: " << rootWin->width() << "x" << rootWin->height() << "\n"
                      << " Device Pixel Ratio: " << rootWin->devicePixelRatio() << "\n"
                      << " Kiosk Mode: " << (is_kiosk ? "ENABLED" : "disabled") << "\n"
                      << "========================================================\n" << std::flush;
        }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        if (is_kiosk) {
            rootWin->showFullScreen();
        }
    }

    return app.exec();
}
