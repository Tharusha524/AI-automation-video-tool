#include "LogoRevealStudio.h"

#include "LayerContent.h"
#include "MediaImporter.h"
#include "Project.h"

#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QThread>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace mf {

namespace {
constexpr int kFrames = 18;
const QSize kPreview(320, 180);

QString styleName(const TemplateDef& t)
{
    QString n = t.name;
    n.remove(QStringLiteral("Logo Reveal: "));
    return n;
}

void paintSwatch(QToolButton* b, quint32 argb, const QString& fallback)
{
    if (argb >> 24) {
        const QColor c = QColor::fromRgba(argb);
        b->setText(c.name().toUpper());
        b->setStyleSheet(QStringLiteral("QToolButton{background:%1; color:%2; border:1px solid #555; border-radius:3px; padding:2px 8px;}")
                             .arg(c.name(), c.lightnessF() > 0.55 ? QStringLiteral("#111") : QStringLiteral("#fff")));
    } else {
        b->setText(fallback);
        b->setStyleSheet({});
    }
}
} // namespace

LogoRevealStudio::LogoRevealStudio(const QVector<TemplateDef>& templates, const Project* currentProject,
                                   const QString& tempDir, QWidget* parent)
    : QDialog(parent), m_current(currentProject), m_tempDir(tempDir)
{
    setWindowTitle(tr("Logo Reveal Studio"));
    resize(1180, 760);
    for (const TemplateDef& t : templates)
        if (t.category == QLatin1String("Logo Reveal") && t.slot(QStringLiteral("logo")))
            m_styles.push_back({t, {}});

    // ---- inputs
    m_logoButton = new QToolButton(this);
    m_logoButton->setText(tr("Choose Logo…"));
    m_logoLabel = new QLabel(this);
    m_tagline = new QLineEdit(this);
    m_tagline->setPlaceholderText(tr("Tagline (optional; each style has an example)"));
    m_accentButton = new QToolButton(this);
    m_bgButton = new QToolButton(this);
    auto* resetColours = new QToolButton(this);
    resetColours->setText(tr("Style colours"));
    resetColours->setToolTip(tr("Use each style's own colours"));
    m_musicButton = new QToolButton(this);
    m_musicButton->setText(tr("Music…"));
    m_musicLabel = new QLabel(tr("<i>No music</i>"), this);
    auto* inputs = new QFormLayout;
    auto* logoRow = new QHBoxLayout;
    logoRow->addWidget(m_logoButton);
    logoRow->addWidget(m_logoLabel, 1);
    inputs->addRow(tr("Logo *"), logoRow);
    inputs->addRow(tr("Tagline"), m_tagline);
    auto* colourRow = new QHBoxLayout;
    colourRow->addWidget(new QLabel(tr("Accent"), this));
    colourRow->addWidget(m_accentButton);
    colourRow->addSpacing(12);
    colourRow->addWidget(new QLabel(tr("Background"), this));
    colourRow->addWidget(m_bgButton);
    colourRow->addWidget(resetColours);
    colourRow->addStretch(1);
    inputs->addRow(tr("Colours"), colourRow);
    auto* musicRow = new QHBoxLayout;
    musicRow->addWidget(m_musicButton);
    musicRow->addWidget(m_musicLabel, 1);
    inputs->addRow(tr("Music"), musicRow);

    // ---- style grid with animated previews
    m_grid = new QListWidget(this);
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setIconSize(kPreview);
    m_grid->setGridSize(kPreview + QSize(24, 44));
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setMovement(QListView::Static);
    m_grid->setSpacing(6);
    m_grid->setWordWrap(true);
    m_grid->setStyleSheet(QStringLiteral("QListWidget { background:#141518; border:1px solid #2a2c30; border-radius:6px; }"
                                         "QListWidget::item:selected { background:#2a3f63; border-radius:6px; }"));
    QPixmap blank(kPreview);
    blank.fill(QColor(0x1d, 0x1f, 0x24));
    for (const Style& s : m_styles) {
        auto* item = new QListWidgetItem(QIcon(blank), styleName(s.tpl), m_grid);
        item->setToolTip(s.tpl.description);
        item->setData(Qt::UserRole, s.tpl.id);
    }
    m_description = new QLabel(this);
    m_description->setWordWrap(true);
    m_description->setStyleSheet(QStringLiteral("color:#a3a6ad;"));

    // ---- output
    m_canvas = new QComboBox(this);
    m_canvas->addItem(tr("16:9 landscape (1920×1080)"), QSize(1920, 1080));
    m_canvas->addItem(tr("9:16 vertical (1080×1920)"), QSize(1080, 1920));
    m_canvas->addItem(tr("1:1 square (1080×1080)"), QSize(1080, 1080));
    m_canvas->addItem(tr("4:5 portrait (1080×1350)"), QSize(1080, 1350));
    m_destination = new QComboBox(this);
    m_destination->addItem(tr("New project"));
    if (m_current)
        m_destination->addItem(tr("Current project (replaces its timeline — undo with Ctrl+Z)"));
    m_status = new QLabel(this);
    m_status->setStyleSheet(QStringLiteral("color:#e0a040;"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_create = buttons->addButton(tr("Create Logo Reveal"), QDialogButtonBox::AcceptRole);
    m_create->setProperty("primary", true);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(new QLabel(tr("Format"), this));
    bottom->addWidget(m_canvas);
    bottom->addWidget(new QLabel(tr("Create in"), this));
    bottom->addWidget(m_destination, 1);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(inputs);
    layout->addWidget(m_grid, 1);
    layout->addWidget(m_description);
    layout->addLayout(bottom);
    layout->addWidget(m_status);
    layout->addWidget(buttons);

    // ---- behaviour
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(450);
    connect(&m_debounce, &QTimer::timeout, this, &LogoRevealStudio::startPreviews);
    m_anim.setInterval(110);
    connect(&m_anim, &QTimer::timeout, this, &LogoRevealStudio::advanceFrame);
    connect(&m_watcher, &QFutureWatcher<QVector<QVector<QImage>>>::finished, this, [this] {
        const QVector<QVector<QImage>> res = m_watcher.result();
        for (int i = 0; i < res.size() && i < m_styles.size(); ++i)
            m_styles[i].frames = res[i];
        m_frame = 0;
        advanceFrame();
        m_anim.start();
    });
    connect(m_logoButton, &QToolButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Choose Your Logo"), QString(),
                                                       tr("Images (*.png *.svg *.jpg *.jpeg *.webp *.bmp)"));
        if (!f.isEmpty())
            setLogo(f);
    });
    connect(m_musicButton, &QToolButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Choose Music"), QString(),
                                                       tr("Audio (*.mp3 *.wav *.m4a *.aac *.flac *.ogg *.opus)"));
        if (!f.isEmpty()) {
            m_musicPath = f;
            m_musicLabel->setText(QFileInfo(f).fileName());
        }
    });
    auto pick = [this](quint32* target, QToolButton* button, const QString& title) {
        const QColor start = *target >> 24 ? QColor::fromRgba(*target) : QColor(Qt::white);
        const QColor c = QColorDialog::getColor(start, this, title);
        if (c.isValid()) {
            *target = c.rgba();
            paintSwatch(button, *target, {});
            schedulePreviews();
        }
    };
    connect(m_accentButton, &QToolButton::clicked, this, [this, pick] { pick(&m_accent, m_accentButton, tr("Accent Colour")); });
    connect(m_bgButton, &QToolButton::clicked, this, [this, pick] { pick(&m_background, m_bgButton, tr("Background Colour")); });
    connect(resetColours, &QToolButton::clicked, this, [this] {
        m_accent = m_background = 0;
        paintSwatch(m_accentButton, 0, tr("Style default"));
        paintSwatch(m_bgButton, 0, tr("Style default"));
        schedulePreviews();
    });
    connect(m_tagline, &QLineEdit::textEdited, this, [this] { schedulePreviews(); });
    connect(m_canvas, &QComboBox::currentIndexChanged, this, [this] { schedulePreviews(); });
    connect(m_grid, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_styles.size())
            m_description->setText(m_styles[row].tpl.description);
        validate();
    });
    connect(m_grid, &QListWidget::itemDoubleClicked, this, [this] {
        if (m_create->isEnabled())
            accept();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    paintSwatch(m_accentButton, 0, tr("Style default"));
    paintSwatch(m_bgButton, 0, tr("Style default"));
    if (m_current && m_current->timeline()->duration() == 0)
        m_destination->setCurrentIndex(1);
    if (!m_styles.isEmpty())
        m_grid->setCurrentRow(0);
    updateLogoLabel();
    validate();
    startPreviews(); // with a placeholder logo until one is chosen
}

LogoRevealStudio::~LogoRevealStudio()
{
    if (m_cancel)
        *m_cancel = true;
    m_watcher.waitForFinished();
}

int LogoRevealStudio::styleCount() const { return int(m_styles.size()); }

void LogoRevealStudio::setLogo(const QString& path)
{
    m_logoPath = path;
    updateLogoLabel();
    validate();
    schedulePreviews();
}

void LogoRevealStudio::setTagline(const QString& text)
{
    m_tagline->setText(text);
    schedulePreviews();
}

bool LogoRevealStudio::selectStyle(const QString& templateId)
{
    for (int i = 0; i < m_styles.size(); ++i)
        if (m_styles[i].tpl.id == templateId) {
            m_grid->setCurrentRow(i);
            return true;
        }
    return false;
}

void LogoRevealStudio::updateLogoLabel()
{
    m_logoLabel->setText(m_logoPath.isEmpty() ? tr("<i>None yet: previews show a sample logo</i>")
                                              : QFileInfo(m_logoPath).fileName());
    m_logoLabel->setToolTip(QDir::toNativeSeparators(m_logoPath));
}

void LogoRevealStudio::validate()
{
    QString problem;
    if (m_logoPath.isEmpty())
        problem = tr("Choose your logo (PNG or SVG with a transparent background works best).");
    else if (m_grid->currentRow() < 0)
        problem = tr("Pick a style.");
    m_status->setText(problem);
    m_create->setEnabled(problem.isEmpty());
}

QString LogoRevealStudio::previewLogoPath() const
{
    if (!m_logoPath.isEmpty())
        return m_logoPath;
    // A neutral sample logo so the styles can be compared before choosing one.
    const QString path = QDir(m_tempDir).filePath(QStringLiteral("sample_logo.png"));
    if (!QFileInfo::exists(path)) {
        QDir().mkpath(m_tempDir);
        QImage img(800, 400, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QRectF(20, 100, 200, 200));
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(130);
        f.setWeight(QFont::Black);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRectF(250, 0, 550, 400), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("LOGO"));
        p.end();
        img.save(path);
    }
    return path;
}

void LogoRevealStudio::schedulePreviews() { m_debounce.start(); }

void LogoRevealStudio::startPreviews()
{
    if (m_cancel)
        *m_cancel = true; // the previous batch stops early; its result is replaced
    m_watcher.waitForFinished();
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    const QSize canvas = m_canvas->currentData().toSize();
    const QString logo = previewLogoPath();
    const QString tagline = m_tagline->text().trimmed();
    const quint32 accent = m_accent, background = m_background;
    QVector<TemplateDef> tpls;
    for (const Style& s : m_styles)
        tpls.push_back(s.tpl);
    const QSize size = canvas.width() >= canvas.height() ? kPreview : kPreview.scaled(kPreview, Qt::KeepAspectRatio);
    auto cancel = m_cancel;
    m_watcher.setFuture(QtConcurrent::run([=]() -> QVector<QVector<QImage>> {
        // A small in-memory project with just the logo (any thread: no QObject parent).
        Project p;
        ProjectSettings ps;
        ps.width = canvas.width();
        ps.height = canvas.height();
        p.setSettings(ps);
        const ImportOutcome o = MediaImporter::importOne(logo, nullptr);
        QVector<QVector<QImage>> out(tpls.size());
        if (!o.error.isEmpty())
            return out;
        p.insertMedia(0, o.item);
        const QSize box = QSize(canvas).scaled(size, Qt::KeepAspectRatio);
        for (int i = 0; i < tpls.size(); ++i) {
            if (*cancel)
                break;
            GeneratorInput in;
            in.media[QStringLiteral("logo")] = o.item.id;
            if (!tagline.isEmpty())
                in.texts[QStringLiteral("tagline")] = tagline;
            if (accent >> 24)
                in.colours[QStringLiteral("accent")] = accent;
            if (background >> 24)
                in.colours[QStringLiteral("background")] = background;
            in.beatSync = false;
            out[i] = renderTemplatePreview(tpls[i], in, p, box, kFrames, cancel.get());
        }
        return out;
    }));
}

void LogoRevealStudio::advanceFrame()
{
    ++m_frame;
    for (int i = 0; i < m_styles.size() && i < m_grid->count(); ++i) {
        const QVector<QImage>& f = m_styles[i].frames;
        if (f.isEmpty())
            continue;
        // Every style animates; the selected one is the one to watch.
        m_grid->item(i)->setIcon(QIcon(QPixmap::fromImage(f[m_frame % f.size()])));
    }
}

int LogoRevealStudio::waitForPreviews(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while ((m_debounce.isActive() || !m_watcher.isFinished()) && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    QCoreApplication::processEvents();
    int n = 0;
    for (const Style& s : m_styles)
        n += !s.frames.isEmpty();
    return n;
}

TemplateRequest LogoRevealStudio::request() const
{
    TemplateRequest r;
    const int row = m_grid->currentRow();
    if (row < 0 || row >= m_styles.size())
        return r;
    r.tpl = m_styles[row].tpl;
    for (const TemplateSlot& s : r.tpl.inputs)
        if (s.type == TemplateSlot::Type::Text)
            r.texts[s.id] = s.defaultValue;
    if (!m_tagline->text().trimmed().isEmpty())
        r.texts[QStringLiteral("tagline")] = m_tagline->text().trimmed();
    if (m_accent >> 24)
        r.colours[QStringLiteral("accent")] = m_accent;
    if (m_background >> 24)
        r.colours[QStringLiteral("background")] = m_background;
    if (!m_logoPath.isEmpty())
        r.files[QStringLiteral("logo")] = m_logoPath;
    if (!m_musicPath.isEmpty())
        r.files[QStringLiteral("music")] = m_musicPath;
    r.beatSync = true;
    r.newProject = m_destination->currentIndex() == 0;
    r.projectName = QFileInfo(m_logoPath).completeBaseName() + tr(" Logo Reveal");
    r.canvas = m_canvas->currentData().toSize();
    r.fps = r.tpl.fps;
    return r;
}

} // namespace mf
