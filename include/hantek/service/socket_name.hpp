#pragma once

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QString>
#include <QStandardPaths>
#ifndef Q_OS_WIN
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hantek::service {

#ifndef Q_OS_WIN
inline bool private_directory(const QString& path) {
    struct stat info{};
    return !path.isEmpty() && QDir::isAbsolutePath(path) &&
        ::lstat(QFile::encodeName(path).constData(), &info) == 0 &&
        S_ISDIR(info.st_mode) && info.st_uid == ::geteuid() && (info.st_mode & 0777) == 0700;
}

inline QString socket_directory() {
    const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!private_directory(runtime)) return {};
    const auto directory = QDir(runtime).filePath("librescope-v1");
    if (::mkdir(QFile::encodeName(directory).constData(), 0700) != 0 && errno != EEXIST) return {};
    return private_directory(directory) ? directory : QString{};
}
#endif

inline QString socket_name(const QString& name) {
    static const QRegularExpression valid_name(QStringLiteral("\\A[a-zA-Z0-9_-]{1,64}\\z"));
    if (!valid_name.match(name).hasMatch()) {
        return {};
    }
#ifdef Q_OS_WIN
    return "librescope-v1-" + name;
#else
    const auto directory = socket_directory();
    return directory.isEmpty() ? QString{} : QDir(directory).filePath(name);
#endif
}

} // namespace hantek::service
