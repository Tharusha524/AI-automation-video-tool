#pragma once
// "Mark the face": the picture, and a box the user drags around a face
// (forehead to chin) when it is not found by itself, e.g. a drawn character.

#include <QDialog>
#include <QImage>
#include <QRectF>

namespace mf {

class FaceMarkDialog : public QDialog {
    Q_OBJECT
public:
    // box: a face already known (shown, can be replaced); picture pixels.
    explicit FaceMarkDialog(const QImage& picture, const QRectF& box = {}, QWidget* parent = nullptr);
    QRectF face() const; // picture pixels; empty when none was marked

    // The box as the user dragged it, from two corners in picture pixels
    // (inside the picture; empty when smaller than 16 px).
    static QRectF boxFromDrag(QPointF a, QPointF b, QSize picture);

private:
    QWidget* m_view = nullptr;
};

} // namespace mf
