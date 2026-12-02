#include "AppPaths.h"
#include "AppSettings.h"
#include "CrashHandler.h"
#include "Logger.h"
#include "MainWindow.h"
#include "SelfTest.h"
#include "Theme.h"

#include <QApplication>
#include <QIcon>
#include <QDateTime>
#include <QDir>
#include <QTextDocument>
#include <QFile>
#include <QTimer>

namespace {
// Gives every top-level window (dialogs, message boxes) the dark title bar.
class DarkFrameFilter : public QObject {
protected:
    bool eventFilter(QObject* obj, QEvent* e) override
    {
        if (e->type() == QEvent::Show) {
            auto* w = qobject_cast<QWidget*>(obj);
            if (w && w->isWindow())
                mf::enableDarkTitleBar(w);
        }
        return QObject::eventFilter(obj, e);
    }
};
} // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("MotionForge Studio"));
    QApplication::setOrganizationName(QStringLiteral("MotionForge"));
    QApplication::setApplicationVersion(QStringLiteral(MF_VERSION));
    Q_INIT_RESOURCE(about);
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/about/icon.png")));

    // --export-guide <file.html>: writes the built-in user guide as a web page
    // (used when building the installer).
    if (QApplication::arguments().size() > 2 && QApplication::arguments().at(1) == QLatin1String("--export-guide")) {
        Q_INIT_RESOURCE(about);
        QFile md(QStringLiteral(":/about/user-guide.md"));
        QFile out(QApplication::arguments().at(2));
        if (!md.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return 1;
        QTextDocument doc;
        doc.setMarkdown(QString::fromUtf8(md.readAll()));
        QString html = doc.toHtml();
        html.replace(QStringLiteral("<head>"), QStringLiteral("<head><title>MotionForge Studio User Guide</title>"
                                                             "<style>body{max-width:900px;margin:24px auto;font-family:'Segoe UI',sans-serif;"
                                                             "line-height:1.5} table{border-collapse:collapse} td,th{border:1px solid #ccc;"
                                                             "padding:4px 8px}</style>"));
        out.write(html.toUtf8());
        return 0;
    }
    // --self-test [report.txt]: checks an installed copy without touching the
    // user's data (its own data folder), then exits (0 = passed).
    const QStringList cmd = QApplication::arguments();
    const bool selfTest = cmd.size() > 1 && cmd.at(1) == QLatin1String("--self-test");
    if (selfTest)
        mf::AppPaths::initialize(QDir(mf::AppPaths::resolveDataRoot(QCoreApplication::applicationDirPath()))
                                     .filePath(QStringLiteral("SelfTest")));
    else
        mf::AppPaths::initialize();
    mf::AppSettings settings(mf::AppPaths::settingsFile());
    mf::AppSettings::setGlobal(&settings);

    // Keep every temporary file on the data drive (C: may be full).
    const QByteArray temp = QDir::toNativeSeparators(settings.folder(mf::Folder::Temp)).toLocal8Bit();
    qputenv("TEMP", temp);
    qputenv("TMP", temp);

    mf::log::install(settings.folder(mf::Folder::Logs));
    qInfo() << "MotionForge" << MF_VERSION << "starting. Data folder:" << mf::AppPaths::dataRoot();
    // Crash reports (minidump + readable stack trace) go to Logs/crashes.
    const QString crashDir = QDir(settings.folder(mf::Folder::Logs)).filePath(QStringLiteral("crashes"));
    const QString lastCrash = mf::crash::lastCrashReport(crashDir, settings.lastStartMsecs());
    mf::crash::install(crashDir);
    settings.setLastStartMsecs(QDateTime::currentMSecsSinceEpoch());
    mf::crash::startHangWatchdog(crashDir, 30000); // writes a report if the UI freezes for 30 s
    if (!lastCrash.isEmpty())
        qWarning().noquote() << "The previous session crashed; report:" << QDir::toNativeSeparators(lastCrash);

    if (selfTest) {
        const QString report = cmd.size() > 2 ? cmd.at(2) : QDir(mf::AppPaths::dataRoot()).filePath(QStringLiteral("selftest-report.txt"));
        const int result = mf::runSelfTest(settings, report);
        qInfo() << "Self-test finished:" << (result == 0 ? "passed" : "FAILED") << report;
        settings.sync();
        mf::log::uninstall();
        return result;
    }

    mf::applyDarkTheme(app);
    DarkFrameFilter darkFrames;
    app.installEventFilter(&darkFrames);

    int rc = 0;
    {
        mf::MainWindow window(settings);
        window.show();
        QTimer::singleShot(0, &window, [&window] {
            window.checkCrashRecovery();
            const QStringList args = QApplication::arguments();
            if (args.size() > 1 && args.at(1).endsWith(QStringLiteral(".mfproj"), Qt::CaseInsensitive) &&
                !window.project())
                window.openProject(args.at(1));
        });
        rc = app.exec();
    }
    qInfo() << "MotionForge exited normally.";
    settings.sync();
    mf::log::uninstall();
    return rc;
}
