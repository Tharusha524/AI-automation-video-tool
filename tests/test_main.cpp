// Test entry point: headless Qt application, all temporary data on D:.

#include "AppPaths.h"
#include "AppSettings.h"

#include <QApplication>
#include <QDir>
#include <QTemporaryDir>

#include <gtest/gtest.h>

int main(int argc, char** argv)
{
    // Never touch C: (it may be full): temp files and the data root go to D:\tmp.
    const QByteArray tmp = qEnvironmentVariableIsSet("MF_TEST_TMP") ? qgetenv("MF_TEST_TMP") : QByteArray("D:\\tmp");
    QDir().mkpath(QString::fromLocal8Bit(tmp));
    qputenv("TEMP", tmp);
    qputenv("TMP", tmp);
    qputenv("QT_QPA_PLATFORM", "offscreen");

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("MotionForgeTests"));

    QTemporaryDir root(QDir(QString::fromLocal8Bit(tmp)).filePath(QStringLiteral("mf_test_XXXXXX")));
    mf::AppPaths::initialize(root.path());
    mf::AppSettings settings(mf::AppPaths::settingsFile());
    mf::AppSettings::setGlobal(&settings);

    ::testing::InitGoogleTest(&argc, argv);
    const int rc = RUN_ALL_TESTS();
    mf::AppSettings::setGlobal(nullptr);
    return rc;
}
