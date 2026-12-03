#include "FaceMarkDialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace mf {

namespace {

// The picture, fitted into the widget; the box drawn over it.
class MarkView : public QWidget {
public:
    MarkView(const QImage& picture, const QRectF& box, QWidget* parent)
        : QWidget(parent), m_picture(picture), m_box(box)
    {
        const QSize fit = picture.size().scaled(QSize(820, 560), Qt::KeepAspectRatio);
        setFixedSize(picture.width() > fit.width() || picture.height() > fit.height() ? fit : picture.size());
        setCursor(Qt::CrossCursor);
    }
    QRectF box() const { return m_box; }
    std::function<void()> changed;

protected:
    double scale() const { return double(width()) / std::max(1, m_picture.width()); }
    QPointF toPicture(QPointF p) const { return p / scale(); }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(rect(), m_picture);
        if (m_box.isEmpty())
            return;
        const QRectF b(m_box.topLeft() * scale(), m_box.size() * scale());
        QPainterPath outside;
        outside.addRect(rect());
        outside.addEllipse(b);
        p.fillPath(outside, QColor(0, 0, 0, 90));
        p.setPen(QPen(QColor(80, 200, 255), 2));
        p.drawRect(b);
        p.drawEllipse(b);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        m_start = toPicture(e->position());
        m_dragging = true;
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (!m_dragging)
            return;
        m_box = FaceMarkDialog::boxFromDrag(m_start, toPicture(e->position()), m_picture.size());
        update();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        mouseMoveEvent(e);
        m_dragging = false;
        if (changed)
            changed();
    }

private:
    QImage m_picture;
    QRectF m_box;
    QPointF m_start;
    bool m_dragging = false;
};

} // namespace

QRectF FaceMarkDialog::boxFromDrag(QPointF a, QPointF b, QSize picture)
{
    const QRectF bounds(QPointF(0, 0), QSizeF(picture));
    QRectF r = QRectF(a, b).normalized().intersected(bounds);
    if (r.width() < 16 || r.height() < 16)
        return {};
    return r;
}

FaceMarkDialog::FaceMarkDialog(const QImage& picture, const QRectF& box, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Mark the Face"));
    auto* help = new QLabel(tr("Drag a box around the face, from the forehead to the chin. Drawn and cartoon characters "
                               "work best when the face looks like a person's (two eyes, a nose, a mouth)."),
                            this);
    help->setWordWrap(true);
    auto* view = new MarkView(picture, box, this);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Use This Face"));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(!box.isEmpty());
    view->changed = [view, buttons] { buttons->button(QDialogButtonBox::Ok)->setEnabled(!view->box().isEmpty()); };
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(help);
    layout->addWidget(view, 0, Qt::AlignCenter);
    layout->addWidget(buttons);
    m_view = view;
}

QRectF FaceMarkDialog::face() const { return static_cast<const MarkView*>(m_view)->box(); }

} // namespace mf
