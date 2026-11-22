#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QFontDatabase>
#include <iostream>
#include <filesystem>
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/generator_controller.hpp"
#include "qml/waveform_scenegraph_item.hpp"
#include "qml/generator_scenegraph_item.hpp"

using namespace hantek;

int main(int argc, char* argv[]) {
    // Configura estilo cross-platform e atributos de apresentação gráfica para baixa latência
    qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    QQuickWindow::setDefaultAlphaBuffer(false);

    QGuiApplication app(argc, argv);
    app.setApplicationName("Hantek 1008C Native (Qt Quick)");
    app.setOrganizationName("HantekLinux");

    // Diagnóstico RHI e API gráfica do Scene Graph
    const char* rhi_env = std::getenv("QSG_RHI_BACKEND");
    std::cout << "========================================================\n"
              << " Hantek 1008C Native - Qt Quick Scene Graph Frontend\n"
              << "========================================================\n"
              << " Qt Version: " << qVersion() << "\n"
              << " Configured QSG_RHI_BACKEND: " << (rhi_env ? rhi_env : "(Default RHI Auto-Detect)") << "\n";

    // Carrega fontes de sistema
    if (std::filesystem::exists("C:/Windows/Fonts/segoeui.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
        app.setFont(QFont("Segoe UI", 9));
    } else if (std::filesystem::exists("C:/Windows/Fonts/arial.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/arial.ttf");
        app.setFont(QFont("Arial", 9));
    }

    // Registra os componentes C++ Scene Graph para uso no QML
    qmlRegisterType<qml::WaveformSceneGraphItem>("HantekQml", 1, 0, "WaveformSceneGraphItem");
    qmlRegisterType<qml::GeneratorSceneGraphItem>("HantekQml", 1, 0, "GeneratorSceneGraphItem");
    qmlRegisterType<presentation::OscilloscopeController>("HantekQml", 1, 0, "OscilloscopeController");
    qmlRegisterType<presentation::GeneratorController>("HantekQml", 1, 0, "GeneratorController");

    presentation::OscilloscopeController scope_ctrl;
    presentation::GeneratorController gen_ctrl;

    QQmlApplicationEngine engine;

    // Registra caminhos de importação do QML
    engine.addImportPath("qml");

    // Injeta os controladores no contexto raiz do QML
    engine.rootContext()->setContextProperty("scopeController", &scope_ctrl);
    engine.rootContext()->setContextProperty("generatorController", &gen_ctrl);

    const QUrl url("qrc:/qml/MainWindow.qml");
    // Suporte a carregamento direto de arquivo caso qrc não seja utilizado
    std::string qml_file = "qml/MainWindow.qml";
    if (!std::filesystem::exists(qml_file) && std::filesystem::exists("../qml/MainWindow.qml")) {
        qml_file = "../qml/MainWindow.qml";
    }

    engine.load(QUrl::fromLocalFile(QString::fromStdString(qml_file)));
    if (engine.rootObjects().isEmpty()) {
        std::cerr << "ERRO: Falha ao carregar interface QML!\n";
        return -1;
    }

    // Registra backend RHI efetivamente ativo
    auto* rootWin = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (rootWin) {
        std::cout << " Active Graphics API: " << rootWin->graphicsApi() << "\n"
                  << " Render Window Size: " << rootWin->width() << "x" << rootWin->height() << "\n"
                  << " Device Pixel Ratio: " << rootWin->devicePixelRatio() << "\n"
                  << "========================================================\n" << std::flush;
    }

    return app.exec();
}
