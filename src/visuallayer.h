#pragma once

#include "visualdocument.h"

#include <QQuickPaintedItem>

class QTextDocument;

// Painted behind Qt Quick's TextEdit. The glyphs, cursor, IME and selection are
// always the editor's; this layer has no input focus and no second text layout.
class VisualLayer : public QQuickPaintedItem {
public:
    explicit VisualLayer(QQuickItem *parent);
    void arrange(const VisualDocument &page, QTextDocument *doc);
    void viewport(qreal offset, qreal height);
    void paint(QPainter *painter) override;
    int hitCheckbox(QPointF point) const;
    int hitObject(QPointF point) const;

private:
    enum Shape { Panel, Bar, Label, Tag, Checkbox, Chip, Highlight };
    struct Decoration {
        Shape shape;
        QRectF rect;
        QColor color;
        QString text;
        int index = -1;
    };
    struct HitBox {
        QRectF rect;
        int index;
    };
    QVector<Decoration> items;
    QVector<HitBox> objects;
    VisualStyle style;
    qreal scroll = 0, viewHeight = 0;
};

class FormulaView : public QQuickPaintedItem {
public:
    explicit FormulaView(QQuickItem *parent);
    void setImage(const Illustration &image);
    void paint(QPainter *painter) override;

private:
    Illustration image;
};
