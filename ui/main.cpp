#include <QApplication>
#include "ui/main_window.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("Hantek 1008C Linux Oscilloscope");
    app.setOrganizationName("OpenHantekReconstructed");

    hantek::ui::MainWindow window;
    window.show();

    return app.exec();
}
