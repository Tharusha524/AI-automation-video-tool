#include "InspectorPanel.h"

#include "Project.h"

#include <QDir>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLocale>
#include <QScrollArea>
#include <QVBoxLayout>

namespace mf {

namespace {
QString fpsText(Rational r)
{
    if (!r.isValid())
        return QStringLiteral("—");
    const double v = r.toDouble();
    return r.den == 1 ? QString::number(r.num) + QStringLiteral(" fps") : QString::number(v, 'f', 3) + QStringLiteral(" fps");
}
} // namespace

InspectorPanel::InspectorPanel(QWidget* parent) : QWidget(parent)
{
    auto* content = new QWidget;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(8, 8, 8, 8);

    auto* projectBox = new QGroupBox(tr("Project"), content);
    m_projectForm = new QFormLayout(projectBox);
    m_projectForm->setLabelAlignment(Qt::AlignRight);
    v->addWidget(projectBox);

    m_mediaBox = new QGroupBox(tr("Selected Media"), content);
    m_mediaForm = new QFormLayout(m_mediaBox);
    m_mediaForm->setLabelAlignment(Qt::AlignRight);
    v->addWidget(m_mediaBox);

    m_hint = new QLabel(tr("Select an item in the Media Library to see its details."), content);
    m_hint->setWordWrap(true);
    m_hint->setStyleSheet(QStringLiteral("color:#7c7f86; padding:6px;"));
    v->addWidget(m_hint);
    v->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(content);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);

    refreshProject();
    refreshMedia();
}

void InspectorPanel::setProject(Project* project)
{
    if (m_project)
        disconnect(m_project, nullptr, this, nullptr);
    m_project = project;
    m_mediaId.clear();
    if (project) {
        connect(project, &Project::settingsChanged, this, &InspectorPanel::refreshProject);
        connect(project, &Project::filePathChanged, this, &InspectorPanel::refreshProject);
        connect(project, &Project::mediaInserted, this, &InspectorPanel::refreshProject);
        connect(project, &Project::mediaRemoved, this, [this] { refreshProject(); refreshMedia(); });
        connect(project, &Project::mediaChanged, this, [this] { refreshProject(); refreshMedia(); });
    }
    refreshProject();
    refreshMedia();
}

void InspectorPanel::showMedia(const QString& mediaId)
{
    m_mediaId = mediaId;
    refreshMedia();
}

void InspectorPanel::clearForm(QFormLayout* form)
{
    while (form->rowCount() > 0)
        form->removeRow(0);
}

void InspectorPanel::addRow(QFormLayout* form, const QString& label, const QString& value, const QString& color)
{
    auto* l = new QLabel(value.isEmpty() ? QStringLiteral("—") : value);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setWordWrap(true);
    if (!color.isEmpty())
        l->setStyleSheet(QStringLiteral("color:%1;").arg(color));
    auto* k = new QLabel(label);
    k->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    form->addRow(k, l);
}

void InspectorPanel::refreshProject()
{
    clearForm(m_projectForm);
    if (!m_project) {
        addRow(m_projectForm, tr("Status"), tr("No project open"));
        return;
    }
    const ProjectSettings& s = m_project->settings();
    addRow(m_projectForm, tr("Name"), s.name);
    addRow(m_projectForm, tr("Resolution"), QStringLiteral("%1 × %2").arg(s.width).arg(s.height));
    addRow(m_projectForm, tr("Frame rate"), fpsText(s.frameRate));
    addRow(m_projectForm, tr("Audio"), QStringLiteral("%1 Hz").arg(s.sampleRate));
    const int missing = m_project->missingMediaCount();
    addRow(m_projectForm, tr("Media"),
           missing > 0 ? tr("%1 items (%2 missing)").arg(m_project->mediaCount()).arg(missing)
                       : tr("%1 items").arg(m_project->mediaCount()),
           missing > 0 ? QStringLiteral("#e5534b") : QString());
    addRow(m_projectForm, tr("File"),
           m_project->filePath().isEmpty() ? tr("Not saved yet") : QDir::toNativeSeparators(m_project->filePath()));
}

void InspectorPanel::refreshMedia()
{
    clearForm(m_mediaForm);
    const MediaItem* m = m_project && !m_mediaId.isEmpty() ? m_project->findMedia(m_mediaId) : nullptr;
    m_mediaBox->setVisible(m != nullptr);
    m_hint->setVisible(m == nullptr);
    if (!m)
        return;

    const QLocale loc;
    const MediaInfo& i = m->info;
    addRow(m_mediaForm, tr("Name"), m->displayName());
    addRow(m_mediaForm, tr("Type"), mediaTypeName(m->type));
    if (m->missing)
        addRow(m_mediaForm, tr("Status"), tr("File missing — right-click → Relink"), QStringLiteral("#e5534b"));
    if (i.width > 0)
        addRow(m_mediaForm, tr("Resolution"), QStringLiteral("%1 × %2").arg(i.width).arg(i.height));
    if (m->type == MediaType::Video) {
        addRow(m_mediaForm, tr("Frame rate"), fpsText(i.frameRate));
        addRow(m_mediaForm, tr("Duration"), QStringLiteral("%1  (%2)")
                                                .arg(time::toDisplayDuration(i.duration),
                                                     time::toTimecode(i.duration, i.frameRate)));
    } else if (m->type == MediaType::Audio) {
        addRow(m_mediaForm, tr("Duration"), time::toDisplayDuration(i.duration));
    }
    if (i.hasVideo)
        addRow(m_mediaForm, tr("Video codec"),
               i.pixelFormat.isEmpty() ? i.videoCodec : QStringLiteral("%1 (%2)").arg(i.videoCodec, i.pixelFormat));
    if (i.hasAudio)
        addRow(m_mediaForm, tr("Audio"),
               QStringLiteral("%1, %2 Hz, %3 ch").arg(i.audioCodec).arg(i.sampleRate).arg(i.channels));
    if (!i.container.isEmpty())
        addRow(m_mediaForm, tr("Container"), i.container);
    if (i.bitRate > 0)
        addRow(m_mediaForm, tr("Bit rate"), QStringLiteral("%1 kbit/s").arg(loc.toString(i.bitRate / 1000)));
    addRow(m_mediaForm, tr("File size"), loc.formattedDataSize(m->fileSize));
    addRow(m_mediaForm, tr("Location"), QDir::toNativeSeparators(m->path));
}

} // namespace mf
