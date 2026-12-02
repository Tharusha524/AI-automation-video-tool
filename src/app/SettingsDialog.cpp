#include "SettingsDialog.h"

#include "AppSettings.h"
#include "Encoders.h"
#include "ThumbnailCache.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QStorageInfo>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

namespace mf {

namespace {
QString fmtBytes(qint64 b)
{
    return QLocale().formattedDataSize(b, 1);
}
QLabel* valueLabel()
{
    auto* l = new QLabel(QStringLiteral("…"));
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
QLabel* noteLabel(const QString& text)
{
    auto* l = new QLabel(text);
    l->setWordWrap(true);
    l->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    return l;
}
} // namespace

SettingsDialog::SettingsDialog(AppSettings& settings, ThumbnailCache* thumbs, QWidget* parent)
    : QDialog(parent), m_settings(settings), m_thumbs(thumbs), m_timer(new QTimer(this))
{
    setWindowTitle(tr("Settings"));
    resize(680, 560);

    auto* tabs = new QTabWidget(this);
    tabs->addTab(createGeneralTab(), tr("General"));
    tabs->addTab(createStorageTab(), tr("Storage"));
    tabs->addTab(createPerformanceTab(), tr("Performance"));

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    box->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    connect(box, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(box);

    connect(m_timer, &QTimer::timeout, this, &SettingsDialog::refreshMonitor);
    m_timer->start(1000);
    refreshMonitor();
    refreshCacheUsage();
}

QWidget* SettingsDialog::createGeneralTab()
{
    auto* w = new QWidget;
    auto* form = new QFormLayout(w);

    m_autosaveMinutes = new QSpinBox(w);
    m_autosaveMinutes->setRange(0, 60);
    m_autosaveMinutes->setSuffix(tr(" min"));
    m_autosaveMinutes->setSpecialValueText(tr("Off"));
    m_autosaveMinutes->setValue((m_settings.autosaveIntervalSec() + 59) / 60);

    m_autosaveKeep = new QSpinBox(w);
    m_autosaveKeep->setRange(1, 50);
    m_autosaveKeep->setValue(m_settings.autosaveKeep());

    m_backupKeep = new QSpinBox(w);
    m_backupKeep->setRange(0, 50);
    m_backupKeep->setSpecialValueText(tr("No backups"));
    m_backupKeep->setValue(m_settings.backupKeep());

    form->addRow(tr("Autosave every"), m_autosaveMinutes);
    form->addRow(tr("Autosaves kept per project"), m_autosaveKeep);
    form->addRow(tr("Backups kept per project"), m_backupKeep);
    form->addRow(noteLabel(tr("Autosave writes a separate recovery copy and never overwrites your project file. "
                              "A backup of the previous version is made every time you save.")));
    return w;
}

QWidget* SettingsDialog::createStorageTab()
{
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);

    auto* root = new QLabel(tr("Data folder: <b>%1</b>").arg(QDir::toNativeSeparators(AppPaths::dataRoot())), w);
    root->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(root);

    auto* group = new QGroupBox(tr("Folders"), w);
    auto* form = new QFormLayout(group);
    const QList<std::pair<Folder, QString>> folders = {
        {Folder::Projects, tr("Projects")}, {Folder::Renders, tr("Rendered videos")},
        {Folder::Cache, tr("Cache")},        {Folder::Proxies, tr("Proxies")},
        {Folder::Autosave, tr("Autosave")},  {Folder::Backups, tr("Backups")},
        {Folder::Models, tr("AI models")},
    };
    for (const auto& [f, label] : folders) {
        auto* edit = new QLineEdit(QDir::toNativeSeparators(m_settings.folder(f)), group);
        auto* browse = new QPushButton(tr("…"), group);
        browse->setFixedWidth(32);
        auto* reset = new QPushButton(tr("Default"), group);
        auto* row = new QHBoxLayout;
        row->addWidget(edit, 1);
        row->addWidget(browse);
        row->addWidget(reset);
        form->addRow(label, row);
        m_folders.insert(f, edit);
        connect(browse, &QPushButton::clicked, this, [this, edit] {
            const QString d = QFileDialog::getExistingDirectory(this, tr("Choose Folder"), edit->text());
            if (!d.isEmpty())
                edit->setText(QDir::toNativeSeparators(d));
        });
        connect(reset, &QPushButton::clicked, this,
                [edit, f] { edit->setText(QDir::toNativeSeparators(AppPaths::defaultFolder(f))); });
    }
    v->addWidget(group);
    v->addWidget(noteLabel(tr("Changing the Cache folder takes effect after restarting MotionForge.")));

    auto* cacheGroup = new QGroupBox(tr("Cache"), w);
    auto* cf = new QFormLayout(cacheGroup);
    m_cacheUsage = valueLabel();
    auto* clear = new QPushButton(tr("Clear Thumbnail Cache"), cacheGroup);
    cf->addRow(tr("Thumbnail cache"), m_cacheUsage);
    cf->addRow(QString(), clear);
    v->addWidget(cacheGroup);
    v->addStretch(1);

    connect(clear, &QPushButton::clicked, this, [this] {
        if (m_thumbs)
            m_thumbs->clearDisk();
        refreshCacheUsage();
    });
    return w;
}

QWidget* SettingsDialog::createPerformanceTab()
{
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);

    auto* profileGroup = new QGroupBox(tr("Performance profile"), w);
    auto* pf = new QVBoxLayout(profileGroup);
    m_profile = new QComboBox(profileGroup);
    for (auto p : {PerformanceProfile::Performance, PerformanceProfile::Balanced, PerformanceProfile::Quality})
        m_profile->addItem(performanceProfileName(p), int(p));
    m_profile->setCurrentIndex(int(m_settings.profile()));
    m_profileInfo = noteLabel(performanceProfileDescription(m_settings.profile()));
    pf->addWidget(m_profile);
    pf->addWidget(m_profileInfo);
    pf->addWidget(noteLabel(tr("The profile sets the default preview resolution, the frame-cache size, "
                               "background import threads and which videos get proxies automatically "
                               "(Performance: all above 720p; Balanced: 4K, HEVC and 10-bit; Quality: none). "
                               "Export is always full quality.")));
    v->addWidget(profileGroup);
    connect(m_profile, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_profileInfo->setText(performanceProfileDescription(PerformanceProfile(i)));
    });

    auto* mon = new QGroupBox(tr("System monitor (live)"), w);
    auto* mf = new QFormLayout(mon);
    m_cpu = valueLabel();
    m_ram = valueLabel();
    m_app = valueLabel();
    m_gpu = valueLabel();
    m_disk = valueLabel();
    mf->addRow(tr("CPU usage"), m_cpu);
    mf->addRow(tr("System memory"), m_ram);
    mf->addRow(tr("MotionForge memory"), m_app);
    mf->addRow(tr("Graphics"), m_gpu);
    mf->addRow(tr("Data drive"), m_disk);
    mf->addRow(tr("Processor"), new QLabel(tr("%1 logical cores").arg(QThread::idealThreadCount())));
    v->addWidget(mon);

    // Export encoders: measured speeds; re-test after a driver update.
    auto* enc = new QGroupBox(tr("Video export encoders (measured on this PC)"), w);
    auto* ev = new QVBoxLayout(enc);
    auto* encInfo = new QLabel(enc);
    encInfo->setWordWrap(true);
    auto refreshEnc = [this, encInfo] {
        const QHash<QString, double> bench = m_settings.encoderBenchmark();
        if (bench.isEmpty()) {
            encInfo->setText(tr("Not measured yet: the encoders are tested automatically on the next export."));
            return;
        }
        QStringList lines;
        for (const EncoderInfo& e : knownEncoders())
            if (bench.contains(e.name))
                lines << (bench.value(e.name) > 0
                              ? tr("%1 %2: %3 fps").arg(codecDisplayName(e.codec), e.label).arg(bench.value(e.name), 0, 'f', 0)
                              : tr("%1 %2: not working").arg(codecDisplayName(e.codec), e.label));
        encInfo->setText(lines.join(QLatin1Char('\n')));
    };
    refreshEnc();
    auto* retest = new QPushButton(tr("Test Again on Next Export"), enc);
    retest->setToolTip(tr("For example after updating the graphics driver (Quick Sync speed depends on it)."));
    connect(retest, &QPushButton::clicked, this, [this, refreshEnc] {
        m_settings.setEncoderBenchmark({});
        refreshEnc();
    });
    ev->addWidget(encInfo);
    ev->addWidget(retest, 0, Qt::AlignLeft);
    v->addWidget(enc);
    v->addStretch(1);

    m_gpu->setText(QStringLiteral("%1\nOpenGL %2").arg(SystemMonitor::gpuRenderer(), SystemMonitor::openGlVersion()));
    return w;
}

void SettingsDialog::refreshMonitor()
{
    const SystemSnapshot s = m_monitor.sample();
    m_cpu->setText(QStringLiteral("%1 %").arg(s.cpuPercent, 0, 'f', 0));
    m_ram->setText(tr("%1 used of %2 (%3 free)")
                       .arg(fmtBytes(s.ramUsed), fmtBytes(s.ramTotal), fmtBytes(s.ramTotal - s.ramUsed)));
    m_app->setText(tr("%1 in RAM · %2 committed · %3 threads")
                       .arg(fmtBytes(s.appWorkingSet), fmtBytes(s.appPrivate))
                       .arg(s.appThreads));
    const QStorageInfo st(AppPaths::dataRoot());
    m_disk->setText(tr("%1 — %2 free of %3")
                        .arg(QDir::toNativeSeparators(st.rootPath()), fmtBytes(st.bytesAvailable()),
                             fmtBytes(st.bytesTotal())));
}

void SettingsDialog::refreshCacheUsage()
{
    m_cacheUsage->setText(m_thumbs ? fmtBytes(m_thumbs->diskUsageBytes()) : tr("n/a"));
}

void SettingsDialog::accept()
{
    m_settings.setAutosaveIntervalSec(m_autosaveMinutes->value() * 60);
    m_settings.setAutosaveKeep(m_autosaveKeep->value());
    m_settings.setBackupKeep(m_backupKeep->value());
    for (auto it = m_folders.cbegin(); it != m_folders.cend(); ++it) {
        const QString path = QDir::fromNativeSeparators(it.value()->text().trimmed());
        if (!path.isEmpty())
            QDir().mkpath(path);
        m_settings.setCustomFolder(it.key(), path);
    }
    m_settings.setProfile(PerformanceProfile(m_profile->currentData().toInt()));
    m_settings.sync();
    QDialog::accept();
}

} // namespace mf
