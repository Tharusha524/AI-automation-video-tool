#include "Logger.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QTextStream>

#include <algorithm>
#include <cstdio>

namespace mf::log {

namespace {
QMutex g_mutex;
QFile* g_file = nullptr;
QString g_path;
qint64 g_maxBytes = 0;
int g_keep = 5;
QtMessageHandler g_previous = nullptr;

void rotateLocked()
{
    g_file->close();
    for (int i = g_keep - 1; i >= 1; --i) {
        const QString from = g_path + QStringLiteral(".%1").arg(i);
        const QString to = g_path + QStringLiteral(".%1").arg(i + 1);
        QFile::remove(to);
        QFile::rename(from, to);
    }
    QFile::remove(g_path + QStringLiteral(".1"));
    QFile::rename(g_path, g_path + QStringLiteral(".1"));
    g_file->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
}

void handler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
    const char* level = "DEBUG";
    switch (type) {
    case QtDebugMsg: level = "DEBUG"; break;
    case QtInfoMsg: level = "INFO "; break;
    case QtWarningMsg: level = "WARN "; break;
    case QtCriticalMsg: level = "ERROR"; break;
    case QtFatalMsg: level = "FATAL"; break;
    }
    const QString line = QStringLiteral("%1 [%2] %3%4\n")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                  QLatin1String(level),
                                  ctx.category && qstrcmp(ctx.category, "default") != 0
                                      ? QStringLiteral("%1: ").arg(QLatin1String(ctx.category))
                                      : QString(),
                                  msg);
    {
        QMutexLocker lock(&g_mutex);
        if (g_file && g_file->isOpen()) {
            g_file->write(line.toUtf8());
            g_file->flush();
            if (g_maxBytes > 0 && g_file->size() > g_maxBytes)
                rotateLocked();
        }
    }
    std::fputs(line.toLocal8Bit().constData(), stderr);
}
} // namespace

void install(const QString& logDir, qint64 maxBytes, int keepFiles)
{
    QMutexLocker lock(&g_mutex);
    QDir().mkpath(logDir);
    g_path = QDir(logDir).filePath(QStringLiteral("motionforge.log"));
    g_maxBytes = maxBytes;
    g_keep = std::max(1, keepFiles);
    delete g_file;
    g_file = new QFile(g_path);
    g_file->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
    g_previous = qInstallMessageHandler(handler);
}

void uninstall()
{
    QMutexLocker lock(&g_mutex);
    qInstallMessageHandler(g_previous);
    delete g_file;
    g_file = nullptr;
}

QString currentLogFile()
{
    QMutexLocker lock(&g_mutex);
    return g_path;
}

} // namespace mf::log
