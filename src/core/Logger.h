#pragma once
// Routes all Qt log output (qDebug/qInfo/qWarning/...) to a rotating log file.

#include <QString>

namespace mf::log {

void install(const QString& logDir, qint64 maxBytes = 5 * 1024 * 1024, int keepFiles = 5);
void uninstall();
QString currentLogFile();

} // namespace mf::log
