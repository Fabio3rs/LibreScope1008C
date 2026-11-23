#pragma once

#include <QDir>
#include <QString>
#include <QStandardPaths>

namespace hantek::service {

inline QString socket_name(const QString& name) {
#ifdef Q_OS_WIN
    return "librescope-v1-" + name;
#else
    return QDir(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)).filePath("librescope-v1-" + name);
#endif
}

} // namespace hantek::service
