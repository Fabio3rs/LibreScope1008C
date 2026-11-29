#include <gtest/gtest.h>

#include "support/temp_directory.hpp"
#include "ui/main_window.hpp"

#include <QApplication>
#include <QFontDatabase>
#include <QPixmap>

#include <chrono>
#include <filesystem>
#include <thread>

TEST(WidgetsSmokeTest, MainWindowLoadsFixtureAppliesPresetAndRenders) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef _WIN32
    qputenv("QT_QPA_FONTDIR", "C:\\Windows\\Fonts");
#endif

    int argc = 1;
    char arg0[] = "librescope_widgets_tests";
    char* argv[] = {arg0, nullptr};
    QApplication app(argc, argv);

    if (std::filesystem::exists("C:/Windows/Fonts/segoeui.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
        app.setFont(QFont("Segoe UI", 9));
    } else if (std::filesystem::exists("C:/Windows/Fonts/arial.ttf")) {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/arial.ttf");
        app.setFont(QFont("Arial", 9));
    }

    hantek::ui::MainWindow window;
    window.resize(1200, 750);
    window.show();

    EXPECT_EQ(window.width(), 1200);
    EXPECT_EQ(window.height(), 750);

    const QString amr_path = QString::fromUtf8(LIBRESCOPE_REPLAY_TEST_DIR "/Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr");
    ASSERT_TRUE(window.load_amr_file(amr_path, false));
    ASSERT_TRUE(window.apply_automotive_preset("IGN_SECONDARY_PL"));

    for (int i = 0; i < 5; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        app.processEvents();
        window.on_timer_tick();
    }

    const QPixmap pixmap = window.grab();
    EXPECT_FALSE(pixmap.isNull());
    EXPECT_GE(pixmap.width(), 800);
    EXPECT_GE(pixmap.height(), 500);

    test::TempDirectory tmp("widgets_smoke");
    const auto screenshot_path = tmp.path() / "SmokeTest-MainWindow.png";
    EXPECT_TRUE(pixmap.save(QString::fromStdString(screenshot_path.string())));
}
