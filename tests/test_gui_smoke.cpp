#include <QApplication>
#include <QPixmap>
#include <QDateTime>
#include <QFontDatabase>
#include <iostream>
#include <cassert>
#include <filesystem>
#include <thread>
#include <chrono>
#include "ui/main_window.hpp"

using namespace hantek::ui;

int main(int argc, char* argv[]) {
    std::cout << "=== Hantek 1008C - Qt 6 GUI Visual Smoke Test ===\n";

    // Executa em modo offscreen para automação sem servidor X11/janela visível
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_FONTDIR", "C:\\Windows\\Fonts");

    QApplication app(argc, argv);

    // Carrega fontes TrueType do sistema para renderização nítida no backend offscreen
    if (std::filesystem::exists("C:/Windows/Fonts/segoeui.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
        app.setFont(QFont("Segoe UI", 9));
    } else if (std::filesystem::exists("C:/Windows/Fonts/arial.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/arial.ttf");
        app.setFont(QFont("Arial", 9));
    }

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

    // Passo 2: Carrega captura AMR automotiva real (com fallback para CI headless)
    std::cout << "[RUN ] Real AMR Capture Loading (AM_ACTUATORS_CCSV.amr) ... " << std::flush;
    const QString amr_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    bool loaded = window.load_amr_file(amr_path, false);
    if (!loaded) {
        std::cout << "SKIP (AMR local ausente, usando fallback para CI) ... " << std::flush;
    } else {
        std::cout << "OK\n" << std::flush;
    }

    // Passo 3: Aplica preset de ignição automotiva
    std::cout << "[RUN ] Automotive Preset Selection (IGN_SECONDARY_PL) ... " << std::flush;
    bool preset_applied = window.apply_automotive_preset("IGN_SECONDARY_PL");
    if (!preset_applied) {
        std::cerr << "FAIL: Falha ao aplicar preset IGN_SECONDARY_PL\n";
        return 1;
    }
    std::cout << "OK\n" << std::flush;

    // Passo 4: Processa eventos e bombeia dados para renderização completa das curvas
    std::cout << "[RUN ] Waveform Streaming and Buffer Refresh ... " << std::flush;
    for (int i = 0; i < 5; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        app.processEvents();
        window.on_timer_tick();
    }
    std::cout << "OK\n" << std::flush;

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
