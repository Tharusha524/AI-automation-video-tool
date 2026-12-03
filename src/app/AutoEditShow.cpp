#include "AutoEditShow.h"

#include "Effects.h"
#include "LayerContent.h"
#include "MediaItem.h"
#include "Project.h"
#include "Subtitles.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace mf {

namespace {
QString mmss(Flicks t)
{
    const int s = int(std::lround(time::toSeconds(std::max<Flicks>(0, t))));
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString transitionName(const QString& id)
{
    const TransitionDef* d = findTransition(id);
    return d ? d->name : id;
}

QString effectNames(const LayerLook& look)
{
    QStringList n;
    for (const EffectRef& e : look.effects)
        if (const EffectDef* d = findEffect(e.type); d && !n.contains(d->name))
            n << d->name;
    return n.join(QStringLiteral(", "));
}

QString animationText(const TextAnimation& a)
{
    if (a.type == TextAnimation::Type::None)
        return {};
    const char* unit = a.unit == TextAnimation::Unit::Character ? "letter by letter"
                       : a.unit == TextAnimation::Unit::Word    ? "word by word"
                                                                : "line by line";
    return QStringLiteral("%1, %2").arg(TextAnimation::typeName(a.type), QString::fromLatin1(unit));
}

bool animatesScale(const Clip& c)
{
    const auto it = c.props.constFind(prop::ScaleX);
    return it != c.props.constEnd() && it->keys.size() >= 2;
}
} // namespace

// ================================================================ replay (pure)
QVector<EditAction> replayEdit(const QVector<Track>& finished, const Project& project, double bpm, int maxEach)
{
    QVector<EditAction> out;
    QVector<Track> state = finished;
    for (Track& t : state)
        t.clips.clear();
    auto trackIndex = [&](const QString& id) {
        for (int i = 0; i < state.size(); ++i)
            if (state[i].id == id)
                return i;
        return -1;
    };
    auto put = [&](const QString& trackId, const Clip& c) {
        const int ti = trackIndex(trackId);
        if (ti < 0)
            return;
        QVector<Clip>& clips = state[ti].clips;
        for (Clip& e : clips)
            if (e.id == c.id) {
                e = c;
                return;
            }
        clips.insert(std::upper_bound(clips.begin(), clips.end(), c,
                                      [](const Clip& a, const Clip& b) { return a.start < b.start; }),
                     c);
    };
    struct Ref {
        QString trackId;
        TrackType type;
        Clip clip;
    };
    QVector<Ref> all;
    for (const Track& t : finished)
        for (const Clip& c : t.clips)
            all.push_back({t.id, t.type, c});
    std::stable_sort(all.begin(), all.end(), [](const Ref& a, const Ref& b) { return a.clip.start < b.clip.start; });
    auto mediaType = [&](const Clip& c) {
        const MediaItem* m = project.findMedia(c.mediaId);
        return m ? m->type : MediaType::Unknown;
    };
    auto mediaName = [&](const Clip& c) {
        const MediaItem* m = project.findMedia(c.mediaId);
        return m ? m->displayName() : QString();
    };
    auto step = [&](EditAction::Kind k, const Ref& r, const QString& caption) {
        EditAction a;
        a.kind = k;
        a.clipId = r.clip.id;
        a.trackId = r.trackId;
        a.start = r.clip.start;
        a.end = r.clip.end();
        a.caption = caption;
        a.after = state;
        out.push_back(a);
    };
    // Groups: the first `maxEach` one by one, the rest in one step.
    auto group = [&](EditAction::Kind k, const QVector<Ref>& refs, const std::function<void(const Ref&)>& change,
                     const std::function<QString(const Ref&)>& caption, const QString& rest) {
        for (int i = 0; i < refs.size(); ++i) {
            change(refs[i]);
            if (i < maxEach - 1 || refs.size() <= maxEach)
                step(k, refs[i], caption(refs[i]));
            else if (i == refs.size() - 1)
                step(k, refs[maxEach - 1], rest.arg(refs.size() - maxEach + 1));
        }
    };

    // 1. Music, and its beat.
    QVector<Ref> music, pictures, linkedSound, graphics, titles, captions, looks;
    for (const Ref& r : all) {
        if (r.type == TrackType::Audio)
            (mediaType(r.clip) == MediaType::Audio || r.clip.linkId.isEmpty() ? music : linkedSound).push_back(r);
        else if (r.clip.kind == ClipKind::Media)
            pictures.push_back(r);
        else if (r.clip.kind == ClipKind::Text && r.clip.content.contains(QLatin1String(kSubtitleKey)))
            captions.push_back(r);
        else if (r.clip.kind == ClipKind::Text)
            titles.push_back(r);
        else if (r.clip.kind == ClipKind::Adjustment)
            looks.push_back(r);
        else
            graphics.push_back(r);
    }
    group(EditAction::Kind::Music, music, [&](const Ref& r) { put(r.trackId, r.clip); },
          [&](const Ref& r) { return QStringLiteral("Music: %1").arg(mediaName(r.clip)); },
          QStringLiteral("Music: %1 more pieces"));
    if (!music.isEmpty() && bpm > 0)
        step(EditAction::Kind::Beats, music.first(),
             QStringLiteral("Finding the beat: %1 BPM (cuts will land on it)").arg(bpm, 0, 'f', 0));

    // 2. The pictures, in order (plain: transitions and effects come next).
    auto plain = [](Clip c) {
        LayerLook l = LayerLook::fromJson(c.look);
        l.in = l.out = TransitionRef{};
        l.effects.clear();
        c.look = l.toJson();
        return c;
    };
    int n = 0;
    group(EditAction::Kind::Clip, pictures,
          [&](const Ref& r) {
              put(r.trackId, plain(r.clip));
              for (const Ref& s : linkedSound)
                  if (s.clip.linkId == r.clip.linkId)
                      put(s.trackId, s.clip);
          },
          [&](const Ref& r) {
              ++n;
              QString what = QStringLiteral("Clip %1: %2").arg(n).arg(mediaName(r.clip));
              if (mediaType(r.clip) == MediaType::Video)
                  what += QStringLiteral(" (best part %1-%2)")
                              .arg(mmss(r.clip.sourceIn), mmss(r.clip.sourceIn + Flicks(double(r.clip.duration) * r.clip.speed)));
              for (const Ref& s : linkedSound)
                  if (!r.clip.linkId.isEmpty() && s.clip.linkId == r.clip.linkId) {
                      what += QStringLiteral(" + voice");
                      break;
                  }
              else if (animatesScale(r.clip))
                  what += QStringLiteral(" (slow zoom)");
              return what;
          },
          QStringLiteral("Placing the other %1 clips"));

    // 3. Transitions.
    QVector<Ref> withTransition, withEffects;
    for (const Ref& r : pictures) {
        const LayerLook l = LayerLook::fromJson(r.clip.look);
        if (l.in.active() || l.out.active())
            withTransition.push_back(r);
        if (!l.effects.isEmpty())
            withEffects.push_back(r);
    }
    group(EditAction::Kind::Transition, withTransition,
          [&](const Ref& r) {
              Clip c = r.clip;
              LayerLook l = LayerLook::fromJson(c.look);
              l.effects.clear();
              c.look = l.toJson();
              put(r.trackId, c);
          },
          [&](const Ref& r) {
              const LayerLook l = LayerLook::fromJson(r.clip.look);
              return QStringLiteral("Transition: %1").arg(transitionName(l.in.active() ? l.in.type : l.out.type));
          },
          QStringLiteral("Transitions on %1 more clips"));

    // 4. Backgrounds, shapes, particles, camera.
    if (!graphics.isEmpty()) {
        for (const Ref& r : graphics)
            put(r.trackId, r.clip);
        bool camera = false, particles = false;
        for (const Ref& r : graphics) {
            camera = camera || r.clip.kind == ClipKind::Camera;
            particles = particles || r.clip.kind == ClipKind::Particles;
        }
        QStringList what{QStringLiteral("backgrounds and shapes")};
        if (particles)
            what << QStringLiteral("particles");
        if (camera)
            what << QStringLiteral("a camera move");
        step(EditAction::Kind::Graphics, graphics.first(), QStringLiteral("Adding %1").arg(what.join(QStringLiteral(", "))));
    }

    // 5. Titles with their animation.
    group(EditAction::Kind::Title, titles, [&](const Ref& r) { put(r.trackId, r.clip); },
          [&](const Ref& r) {
              const TextStyle s = TextStyle::fromJson(r.clip.content);
              QString text = s.text.simplified();
              if (text.size() > 32)
                  text = text.left(30) + QStringLiteral("…");
              const QString anim = animationText(s.in);
              return anim.isEmpty() ? QStringLiteral("Text “%1”").arg(text)
                                    : QStringLiteral("Text “%1”: %2").arg(text, anim);
          },
          QStringLiteral("%1 more texts"));

    // 5b. Captions (one step: made together from the speech).
    if (!captions.isEmpty()) {
        for (const Ref& r : captions)
            put(r.trackId, r.clip);
        step(EditAction::Kind::Captions, captions.first(),
             QStringLiteral("Captions from the speech: %1 lines").arg(captions.size()));
    }

    // 6. Effects on the pictures.
    group(EditAction::Kind::Effect, withEffects, [&](const Ref& r) { put(r.trackId, r.clip); },
          [&](const Ref& r) { return QStringLiteral("Effect: %1").arg(effectNames(LayerLook::fromJson(r.clip.look))); },
          QStringLiteral("Effects on %1 more clips"));

    // 7. The colour look.
    for (const Ref& r : looks) {
        put(r.trackId, r.clip);
        const QString names = effectNames(LayerLook::fromJson(r.clip.look));
        step(EditAction::Kind::Look, r, names.isEmpty() ? QStringLiteral("Colour look") : QStringLiteral("Colour look: %1").arg(names));
    }

    // Anything left (never expected): the last step shows the finished edit.
    if (!out.isEmpty())
        out.last().after = finished;
    return out;
}

QStringList clipNotes(const ClipAnalysis& a, bool isVideo, const Clip* used, const QString& leftOut, const QString& storyRole,
                      int spokenWords)
{
    QStringList lines;
    if (!a.valid || a.samples.isEmpty())
        return {QStringLiteral("• Not analysed")};
    // The part that is used (or the whole clip).
    Flicks from = 0, to = std::numeric_limits<Flicks>::max();
    if (used && isVideo) {
        from = used->sourceIn;
        to = used->sourceIn + Flicks(double(used->duration) * used->speed);
    }
    double sharp = 0, light = 0, steady = 0, worst = 1;
    int count = 0;
    for (const MomentSample& s : a.samples) {
        worst = std::min<double>(worst, s.score);
        if (s.time < from - kFlicksPerSecond / 8 || s.time > to)
            continue;
        sharp += s.sharpness;
        light += s.exposure;
        steady += s.steadiness;
        ++count;
    }
    if (count == 0)
        for (const MomentSample& s : a.samples) {
            sharp += s.sharpness;
            light += s.exposure;
            steady += s.steadiness;
            ++count;
        }
    sharp /= count;
    light /= count;
    steady /= count;
    lines << (sharp >= 0.35 ? QStringLiteral("✓ Sharp") : QStringLiteral("✗ Soft / blurry"));
    lines << (light >= 0.5 ? QStringLiteral("✓ Well lit") : QStringLiteral("✗ Too dark or too bright"));
    if (isVideo)
        lines << (steady >= 0.7 ? QStringLiteral("✓ Steady") : QStringLiteral("✗ Shaky"));
    int people = 0;
    double smile = 0;
    for (const FrameFaces& f : a.faces) {
        people = std::max(people, f.count);
        smile = std::max<double>(smile, f.smile);
    }
    if (people > 0)
        lines << QStringLiteral("☺ %1 %2%3")
                     .arg(people)
                     .arg(people == 1 ? QStringLiteral("person") : QStringLiteral("people"))
                     .arg(smile > 0.5 ? QStringLiteral(", smiling") : QString());
    if (isVideo && a.cuts.size() > 0)
        lines << QStringLiteral("• %1 shots in this clip").arg(a.cuts.size() + 1);
    if (spokenWords > 0)
        lines << QStringLiteral("✓ Speech: %1 words, kept (cuts only in pauses)").arg(spokenWords);
    if (!storyRole.isEmpty())
        lines << QStringLiteral("• Story: %1").arg(storyRole);
    if (used) {
        if (isVideo) {
            lines << QStringLiteral("✓ Best part: %1-%2").arg(mmss(from), mmss(to));
            if (worst < 0.3 && sharp >= 0.35 && light >= 0.5)
                lines << QStringLiteral("✂ Weak parts left out");
        } else {
            lines << QStringLiteral("✓ Used");
        }
    } else {
        lines << QStringLiteral("✗ Left out: %1").arg(leftOut.isEmpty() ? QStringLiteral("not needed") : leftOut);
    }
    return lines;
}

// ================================================================ show
namespace {
const QColor kPanel(22, 23, 27, 250);
const QColor kAccent(0x4c, 0x8d, 0xff);
const QColor kGood(0x5a, 0xd1, 0x7a);
const QColor kBad(0xff, 0x8a, 0x5c);
const QColor kText(0xee, 0xef, 0xf2);
const QColor kDim(0x9a, 0x9d, 0xa5);

double smoothstep(double x)
{
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3 - 2 * x);
}

void drawCursor(QPainter& p, QPointF at, bool pressed)
{
    static const QPointF shape[] = {{0, 0}, {0, 17}, {4.2, 13.2}, {7.2, 20}, {9.6, 19}, {6.6, 12.4}, {12, 12.4}};
    QPolygonF poly;
    for (const QPointF& q : shape)
        poly << at + q * 1.25;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 90));
    p.drawPolygon(poly.translated(2, 2));
    p.setPen(QPen(Qt::black, 1.2));
    p.setBrush(pressed ? QColor(220, 230, 255) : Qt::white);
    p.drawPolygon(poly);
    p.restore();
}
} // namespace

AutoEditShow::AutoEditShow(QWidget* host, QVector<ShowStep> steps, std::function<QRect()> cardArea, double speed)
    : QWidget(host), m_host(host), m_steps(std::move(steps)), m_cardArea(std::move(cardArea)), m_speed(speed)
{
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setCursor(Qt::BlankCursor);
    setGeometry(host->rect());
    host->installEventFilter(this);

    m_controls = new QWidget(this);
    m_controls->setCursor(Qt::ArrowCursor);
    m_controls->setObjectName(QStringLiteral("autoEditControls"));
    m_controls->setStyleSheet(QStringLiteral(
        "#autoEditControls{background:rgba(22,23,27,235);border:1px solid #3a3c44;border-radius:10px;}"
        "QLabel{color:#eeeff2;} QPushButton{min-width:34px;padding:4px 10px;}"
        "QPushButton:checked{background:#4c8dff;color:white;}"));
    auto* row = new QHBoxLayout(m_controls);
    row->setContentsMargins(12, 6, 8, 6);
    row->addWidget(new QLabel(tr("Auto Edit is working — watch or skip"), m_controls));
    row->addSpacing(8);
    auto* group = new QButtonGroup(this);
    for (double s : {1.0, 2.0, 4.0}) {
        auto* b = new QPushButton(QStringLiteral("%1×").arg(s), m_controls);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setChecked(std::abs(s - std::clamp(speed, 1.0, 4.0)) < 0.01);
        group->addButton(b);
        row->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, s] { m_speed = s; });
        m_speedButtons << b;
    }
    auto* skip = new QPushButton(tr("Skip ▸▸"), m_controls);
    skip->setFocusPolicy(Qt::NoFocus);
    skip->setToolTip(tr("Show the finished video now (Esc)"));
    row->addWidget(skip);
    connect(skip, &QPushButton::clicked, this, [this] { stop(true); });
    placeControls();

    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, &AutoEditShow::tick);
}

void AutoEditShow::run(const std::function<void()>& finish)
{
    raise();
    show();
    setFocus();
    m_running = true;
    m_index = -1;
    m_cursor = QPointF(width() * 0.5, height() * 0.6);
    m_clock.start();
    m_timer.start();
    tick();
    if (m_running)
        m_loop.exec();
    if (finish)
        finish();
    hide();
}

void AutoEditShow::stop(bool skip)
{
    if (!m_running)
        return;
    m_skipped = skip;
    m_running = false;
    m_timer.stop();
    m_loop.quit();
}

void AutoEditShow::placeControls()
{
    m_controls->adjustSize();
    m_controls->move((width() - m_controls->width()) / 2, height() - m_controls->height() - 34);
}

bool AutoEditShow::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_host && e->type() == QEvent::Resize) {
        setGeometry(m_host->rect());
        placeControls();
    }
    return QWidget::eventFilter(o, e);
}

bool AutoEditShow::event(QEvent* e)
{
    if (e->type() == QEvent::ShortcutOverride) { // no menu shortcuts while the show runs
        e->accept();
        return true;
    }
    return QWidget::event(e);
}

void AutoEditShow::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape)
        stop(true);
    e->accept();
}

void AutoEditShow::mousePressEvent(QMouseEvent* e) { e->accept(); }
void AutoEditShow::mouseReleaseEvent(QMouseEvent* e) { e->accept(); }
void AutoEditShow::mouseDoubleClickEvent(QMouseEvent* e) { e->accept(); }
void AutoEditShow::wheelEvent(QWheelEvent* e) { e->accept(); }

void AutoEditShow::beginStep()
{
    m_t = 0;
    m_applied = false;
    m_stepFrom = m_cursor;
    const ShowStep& s = m_steps[m_index];
    m_hasDrag = bool(s.from);
    m_hasTarget = bool(s.to);
    if (m_hasDrag)
        m_dragFrom = s.from();
    if (m_hasTarget)
        m_dragTo = s.to();
}

QPointF AutoEditShow::cursorAt(double t) const
{
    if (!m_hasTarget)
        return m_stepFrom;
    if (m_hasDrag) {
        const double a = smoothstep(t / 0.3), b = smoothstep((t - 0.35) / 0.35);
        const QPointF p1 = m_stepFrom + (m_dragFrom - m_stepFrom) * a;
        return t < 0.35 ? p1 : m_dragFrom + (m_dragTo - m_dragFrom) * b;
    }
    return m_stepFrom + (m_dragTo - m_stepFrom) * smoothstep(t / 0.5);
}

void AutoEditShow::tick()
{
    const double dt = std::min(0.1, m_clock.restart() / 1000.0) * m_speed;
    if (m_index < 0) {
        m_index = 0;
        beginStep();
    } else {
        m_t += dt;
    }
    // Several steps can pass in one tick at high speed.
    while (m_running) {
        const ShowStep& s = m_steps[m_index];
        const double f = m_t / s.seconds;
        const double applyAt = s.kind == ShowStep::Kind::Edit ? (m_hasDrag ? 0.72 : 0.58) : 0.0;
        if (!m_applied && f >= applyAt) {
            m_applied = true;
            if (s.apply)
                s.apply();
        }
        if (s.kind == ShowStep::Kind::Edit)
            m_cursor = cursorAt(std::min(1.0, f));
        if (f < 1.0)
            break;
        m_t -= s.seconds;
        if (++m_index >= m_steps.size()) {
            stop(false);
            break;
        }
        const double carry = m_t;
        beginStep();
        m_t = carry;
    }
    update();
}

void AutoEditShow::paintEvent(QPaintEvent*)
{
    if (m_index < 0 || m_index >= m_steps.size())
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    const ShowStep& s = m_steps[m_index];
    const double t = std::clamp(m_t / s.seconds, 0.0, 1.0);
    if (s.kind == ShowStep::Kind::Edit)
        paintEdit(p, s, t);
    else
        paintCard(p, s, t);
    paintBanner(p);
}

void AutoEditShow::paintBanner(QPainter& p)
{
    static const char* names[] = {"1  Look at the clips", "2  Choose", "3  Edit", "4  Done"};
    const int phase = m_steps[m_index].phase;
    QFont f = font();
    f.setPointSizeF(10);
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm = p.fontMetrics();
    int w = 24;
    for (const char* n : names)
        w += fm.horizontalAdvance(QString::fromUtf8(n)) + 28;
    QRect r((width() - w) / 2, 10, w, 44);
    p.setPen(QPen(QColor(58, 60, 68), 1));
    p.setBrush(kPanel);
    p.drawRoundedRect(r, 10, 10);
    int x = r.left() + 12;
    for (int i = 0; i < 4; ++i) {
        const QString n = QString::fromUtf8(names[i]);
        const QRect chip(x, r.top() + 7, fm.horizontalAdvance(n) + 20, 24);
        p.setPen(Qt::NoPen);
        p.setBrush(i == phase ? kAccent : i < phase ? QColor(46, 70, 52) : QColor(40, 42, 48));
        p.drawRoundedRect(chip, 12, 12);
        p.setPen(i == phase ? Qt::white : i < phase ? kGood : kDim);
        p.drawText(chip, Qt::AlignCenter, n);
        x += chip.width() + 8;
    }
    // Progress.
    const double done = (m_index + std::clamp(m_t / m_steps[m_index].seconds, 0.0, 1.0)) / m_steps.size();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 30));
    p.drawRoundedRect(QRectF(r.left() + 12, r.bottom() - 4, r.width() - 24, 3), 1.5, 1.5);
    p.setBrush(kAccent);
    p.drawRoundedRect(QRectF(r.left() + 12, r.bottom() - 4, (r.width() - 24) * done, 3), 1.5, 1.5);
}

void AutoEditShow::paintCard(QPainter& p, const ShowStep& s, double t)
{
    const QRect area = m_cardArea ? m_cardArea() : rect();
    const int w = std::min(area.width() - 40, s.picture.isNull() ? 460 : 640);
    QFont titleFont = font();
    titleFont.setPointSizeF(13);
    titleFont.setBold(true);
    QFont lineFont = font();
    lineFont.setPointSizeF(11);
    p.setFont(lineFont);
    const QFontMetrics lfm = p.fontMetrics();
    const int picW = s.picture.isNull() ? 0 : std::min(300, w / 2);
    const int picH = s.picture.isNull() ? 0 : int(picW * 9.0 / 16.0);
    const int textW = w - 40 - (picW > 0 ? picW + 22 : 0);
    QVector<int> lineH;
    int linesH = 0;
    for (const QString& l : s.lines) {
        lineH << lfm.boundingRect(QRect(0, 0, textW, 10000), Qt::TextWordWrap, l).height() + 8;
        linesH += lineH.last();
    }
    const int h = std::max(picH, linesH) + 76;
    const QRect card(area.center().x() - w / 2, area.center().y() - h / 2, w, h);
    p.setPen(QPen(QColor(58, 60, 68), 1));
    p.setBrush(kPanel);
    p.drawRoundedRect(card, 12, 12);
    p.setFont(titleFont);
    p.setPen(kText);
    p.drawText(card.adjusted(20, 14, -20, 0), Qt::AlignTop | Qt::AlignLeft | Qt::TextSingleLine,
               p.fontMetrics().elidedText(s.title, Qt::ElideMiddle, card.width() - 40));
    int textX = card.left() + 20;
    const int top = card.top() + 52;
    if (!s.picture.isNull()) {
        const QRect pic(card.left() + 20, top, picW, picH);
        const QImage img = s.picture.scaled(pic.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const QRect at(pic.center().x() - img.width() / 2, pic.center().y() - img.height() / 2, img.width(), img.height());
        p.fillRect(pic, Qt::black);
        p.drawImage(at, img);
        if (s.kind == ShowStep::Kind::Card && t < 0.85) { // scanning line
            const double sx = at.left() + at.width() * std::fmod(t / 0.85 * 1.6, 1.0);
            QLinearGradient g(sx - 30, 0, sx, 0);
            g.setColorAt(0, QColor(76, 141, 255, 0));
            g.setColorAt(1, QColor(76, 141, 255, 120));
            p.fillRect(QRectF(sx - 30, at.top(), 30, at.height()), g);
            p.setPen(QPen(kAccent, 2));
            p.drawLine(QPointF(sx, at.top()), QPointF(sx, at.bottom()));
        }
        textX = pic.right() + 22;
    }
    p.setFont(lineFont);
    // Lines appear one after another.
    const double perLine = 0.85 / std::max<qsizetype>(1, s.lines.size() + 1);
    int y = top;
    for (int i = 0; i < s.lines.size(); ++i) {
        const double appear = (i + 1) * perLine;
        if (s.kind != ShowStep::Kind::Done && t < appear)
            break;
        const QString& l = s.lines[i];
        const QColor c = l.startsWith(QStringLiteral("✓")) || l.startsWith(QStringLiteral("☺")) ? kGood
                         : l.startsWith(QStringLiteral("✗"))                                  ? kBad
                         : l.startsWith(QStringLiteral("✂"))                                  ? kAccent
                                                                                              : kText;
        p.setPen(c);
        const QRect lr(textX, y, textW, lineH[i]);
        p.drawText(lr, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, l);
        y += lineH[i];
    }
}

void AutoEditShow::paintEdit(QPainter& p, const ShowStep& s, double t)
{
    const double applyAt = m_hasDrag ? 0.72 : 0.58;
    // Target highlight while the cursor comes in.
    if (m_hasTarget && t > applyAt - 0.2 && t < applyAt + 0.25) {
        const double a = 1.0 - std::abs(t - applyAt) / 0.25;
        p.setPen(QPen(QColor(76, 141, 255, int(200 * a)), 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(m_dragTo, 10 + 26 * (t - applyAt + 0.2), 10 + 26 * (t - applyAt + 0.2));
    }
    // What is being dragged.
    if (m_hasDrag && !s.picture.isNull() && t > 0.3 && t < applyAt) {
        const QImage img = s.picture.scaled(QSize(120, 68), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        p.setOpacity(0.85);
        p.drawImage(m_cursor + QPointF(14, 14), img);
        p.setPen(QPen(kAccent, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(m_cursor + QPointF(14, 14), QSizeF(img.size())));
        p.setOpacity(1.0);
    }
    // Caption bubble next to the cursor.
    QFont f = font();
    f.setPointSizeF(11);
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm = p.fontMetrics();
    const int tw = std::min(fm.horizontalAdvance(s.title) + 2, 560);
    QRectF bubble(m_cursor + QPointF(22, -40), QSizeF(tw + 24, fm.height() + 14));
    if (bubble.right() > width() - 10)
        bubble.moveRight(m_cursor.x() - 14);
    if (bubble.top() < 64)
        bubble.moveTop(m_cursor.y() + 26);
    p.setPen(QPen(kAccent, 1.5));
    p.setBrush(kPanel);
    p.drawRoundedRect(bubble, 8, 8);
    p.setPen(kText);
    p.drawText(bubble, Qt::AlignCenter, fm.elidedText(s.title, Qt::ElideRight, tw));
    drawCursor(p, m_cursor, m_hasTarget && t > applyAt - 0.06 && t < applyAt + 0.06);
}

} // namespace mf
