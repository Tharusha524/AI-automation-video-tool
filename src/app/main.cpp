#include "AppPaths.h"
#include "AppSettings.h"
#include "Logger.h"
#include "MainWindow.h"
#include "Theme.h"

#include <QApplication>
#include <QDir>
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

    mf::AppPaths::initialize();
    mf::AppSettings settings(mf::AppPaths::settingsFile());
    mf::AppSettings::setGlobal(&settings);

    // Keep every temporary file on the data drive (C: may be full).
    const QByteArray temp = QDir::toNativeSeparators(settings.folder(mf::Folder::Temp)).toLocal8Bit();
    qputenv("TEMP", temp);
    qputenv("TMP", temp);

    mf::log::install(settings.folder(mf::Folder::Logs));
    qInfo() << "MotionForge" << MF_VERSION << "starting. Data folder:" << mf::AppPaths::dataRoot();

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
