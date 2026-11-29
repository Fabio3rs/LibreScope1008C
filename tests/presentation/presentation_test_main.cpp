#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QStringList>

#include <string_view>

namespace hantek::test {
void verify_restored_session(const QString& session_url, const QString& report_path);
}

int main(int argc, char* argv[]) {
    if (argc == 4 && std::string_view(argv[1]) == "--verify-restored-session") {
        QCoreApplication app(argc, argv);
        const auto args = app.arguments();
        hantek::test::verify_restored_session(args.at(2), args.at(3));
        return 0;
    }

#ifndef _WIN32
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") &&
        qEnvironmentVariableIsEmpty("DISPLAY") &&
        qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
#endif

    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
