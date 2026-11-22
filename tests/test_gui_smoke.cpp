#include <QApplication>
#include <QPixmap>
#include <QDateTime>
#include <iostream>
#include <cassert>
#include <filesystem>
#include "ui/main_window.hpp"

using namespace hantek::ui;

int main(int argc, char* argv[]) {
    std::cout << "=== Hantek 1008C - Qt 6 GUI Visual Smoke Test ===\n";

    // Executa em modo offscreen para automação sem servidor X11/janela visível
    qputenv("QT_QPA_PLATFORM", "offscreen");

    QApplication app(argc, argv);

    MainWindow window;
    window.resize(1200, 750);
    window.show();

    // Passo 1: Verifica renderização da janela
    std::cout << "[RUN ] Window Initialization and Layout ... " << std::flush;
    if (window.width() != 1200 || window.height() != 750) {
        std::cerr << "FAIL: Dimensões incorretas (" << window.width() << "x" << window.height() << ")\n";
        return 1;
    }
    std::cout << "OK\n" << std::flush;

    // Passo 2: Carrega captura AMR automotiva real
    std::cout << "[RUN ] Real AMR Capture Loading (AM_ACTUATORS_CCSV.amr) ... " << std::flush;
    const QString amr_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    bool loaded = window.load_amr_file(amr_path, false);
    if (!loaded) {
        std::cerr << "FAIL: Não foi possível carregar arquivo AMR de teste\n";
        return 1;
    }
    std::cout << "OK\n" << std::flush;

    // Passo 3: Aplica preset de ignição automotiva
    std::cout << "[RUN ] Automotive Preset Selection (IGN_SECONDARY_PL) ... " << std::flush;
    bool preset_applied = window.apply_automotive_preset("IGN_SECONDARY_PL");
    if (!preset_applied) {
        std::cerr << "FAIL: Falha ao aplicar preset IGN_SECONDARY_PL\n";
        return 1;
    }
    std::cout << "OK\n" << std::flush;

    // Passo 4: Processa eventos pendentes para renderização completa da interface
    app.processEvents();

    // Passo 5: Captura screenshot offscreen da janela
    std::cout << "[RUN ] Offscreen Screenshot Capture ... " << std::flush;
    QPixmap pixmap = window.grab();
    if (pixmap.isNull() || pixmap.width() < 800 || pixmap.height() < 500) {
        std::cerr << "FAIL: Screenshot offscreen inválida\n";
        return 1;
    }

    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMddTHHmmss");
    QString screenshot_filename = QString("SmokeTest-MainWindow-%1.png").arg(timestamp);
    bool saved = pixmap.save(screenshot_filename);
    if (!saved) {
        std::cerr << "FAIL: Falha ao salvar arquivo de screenshot\n";
        return 1;
    }
    std::cout << "OK (Salvo: " << screenshot_filename.toStdString() << ")\n" << std::flush;

    std::cout << "\nVisual Smoke Test Passed Successfully!\n" << std::flush;
    return 0;
}
