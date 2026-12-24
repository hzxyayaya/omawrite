#include "visuallayer.h"

#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextTable>

using Page = VisualDocument;

VisualLayer::VisualLayer(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setZ(-1);
    setAcceptedMouseButtons(Qt::NoButton);
    setAntialiasing(true);
}

void VisualLayer::viewport(qreal offset, qreal height) {
    // Draw a viewport with overscan rather than a texture the length of a book.
    scroll = offset;
    viewHeight = height;
    if (offset >= y() && offset + height <= y() + this->height() && this->height() < height * 3)
        return;
    setY(qMax<qreal>(0, qFloor(offset - height * .4)));
    setHeight(qMax<qreal>(8, qCeil(height * 1.8)));
    update();
}

void VisualLayer::arrange(const VisualDocument &page, QTextDocument *doc) {
    style = page.style;
    const qreal em = style.em(), width = style.width;
    items.clear();
    objects.clear();
    setWidth(width);
    auto *layout = doc->documentLayout();
    layout->documentSize();

    auto box = [&](const Page::Row &row) {
        return layout->blockBoundingRect(doc->findBlock(row.from));
    };
    auto firstLine = [&](const Page::Row &row) {
        const auto block = doc->findBlock(row.from);
        auto rect = layout->blockBoundingRect(block);
        if (block.layout()->lineCount()) {
            auto line = block.layout()->lineAt(0);
            rect.setY(rect.top() + line.y());
            rect.setHeight(line.height());
        }
        return rect;
    };
    auto tint = [](QColor c, qreal alpha) {
        c.setAlphaF(alpha);
        return c;
    };
    for (const auto &g : page.groups) {
        if (g.kind == Page::Cell) {
            // Qt Quick lays out native table cells but does not paint the
            // frame's background and rules on every scene graph backend.
            auto *table = QTextCursor(doc->findBlock(page.rows[g.first].from)).currentTable();
            if (!table) continue;
            const qreal padding = table->format().cellPadding();
            qreal top = box(page.rows[g.first]).top() - padding;
            for (int i = g.first; i <= g.last; i += g.columns) {
                qreal bottom = 0;
                if (i + g.columns > g.last) {
                    for (int col = 0; col < g.columns; ++col)
                        bottom = qMax(bottom, box(page.rows[i + col]).bottom() + padding);
                } else {
                    bottom = box(page.rows[i + g.columns]).top() - padding;
                }
                if (i == g.first) {
                    items.append({Highlight, {0, top, width, bottom - top},
                                  style.panel, {}});
                }
                items.append({Bar, {0, qRound(bottom) - 1., width, 1.},
                              i == g.first ? tint(style.accent, .64) : style.border, {}});
                top = bottom;
            }
        } else if (g.kind == Page::Code) {
            auto top = box(page.rows[g.first]).top() - em * (g.language.isEmpty() ? .52 : 1.64);
            auto bottom = box(page.rows[g.last]).bottom() + em * .46;
            items.append({Panel, {0, top, width, bottom - top}, style.panel, {}});
            if (!g.language.isEmpty())
                items.append({Tag, {em * .88, top + em * .21, width - em * 1.76, em * 1.12},
                              style.muted, g.language});
        }
    }

    for (int i = 0; i < page.rows.size(); ++i) {
        const auto &row = page.rows[i];
        if (row.kind == Page::Quote) {
            int last = i;
            while (last + 1 < page.rows.size() && page.rows[last + 1].kind == Page::Quote &&
                   page.rows[last + 1].begin == page.rows[last].end + 1)
                ++last;
            const auto top = box(row).top() - em * .36;
            const auto bottom = box(page.rows[last]).bottom() + em * .36;
            items.append({Panel, {0, top, width, bottom - top}, tint(style.panel, .68), {}});
            items.append({Bar, {0, top, qMax(2., em * .15), bottom - top}, style.accent, {}});
            for (; i <= last; ++i) {
                const auto &nested = page.rows[i];
                for (int d = 1; d < nested.depth; ++d) {
                    const auto rect = box(nested);
                    items.append({Bar, {em * d, rect.top(), 2., rect.height()},
                                  tint(style.accent, .72), {}});
                }
            }
            --i;
        } else if (row.kind == Page::Rule) {
            items.append({Bar, {0, box(row).center().y(), width, 1.}, style.border, {}});
        } else if (row.kind == Page::Item || row.kind == Page::Task || row.kind == Page::Note) {
            const auto rect = firstLine(row);
            const qreal x = doc->findBlock(row.from).blockFormat().leftMargin();
            if (row.kind == Page::Task) {
                const auto side = qRound(em * .85);
                const QRectF check(qRound(x - em * 1.38), qRound(rect.center().y() - side / 2.),
                                   side, side);
                const bool done = page.source.at(row.check) != ' ';
                items.append({Checkbox, check, done ? style.accent : style.muted, done ? "x" : "", i});
            } else {
                const QString text = row.kind == Page::Note ? "[" + row.label + "]" : row.label;
                items.append({Label, {0, rect.top(), qMax(1., x - em * .45), rect.height()},
                              style.accent, text});
            }
        }
    }

    for (int i = 0; i < page.spans.size(); ++i) {
        auto &span = page.spans[i];
        bool code = span.kind == Page::Mono || span.kind == Page::Key;
        if (!code && span.kind != Page::Image && span.kind != Page::Formula &&
                span.kind != Page::Link && span.kind != Page::Reference)
            continue;
        auto block = doc->findBlock(span.from);
        auto frame = layout->blockBoundingRect(block);
        auto *lines = block.layout();
        if (!lines->lineCount()) continue;
        int left = span.from - block.position(), right = span.to - block.position();
        auto first = lines->lineForTextPosition(left);
        if (!first.isValid()) continue;
        for (int j = first.lineNumber(); j < lines->lineCount(); ++j) {
            const auto line = lines->lineAt(j);
            if (right <= line.textStart()) break;
            qreal l = line.cursorToX(qMax(left, line.textStart()));
            qreal r = line.cursorToX(qMin(right, line.textStart() + line.textLength()));
            if (l > r) std::swap(l, r);
            QRectF rect(frame.x() + l, frame.y() + line.y(), r - l, line.height());
            if (code) {
                const auto h = qMin(line.height(), em * 1.29);
                rect.setRect(rect.x() - em * .14, rect.center().y() - h / 2., rect.width() + em * .28, h);
                items.append({Chip, rect, style.panel, {}});
            } else {
                objects.append({rect, i});
            }
        }
    }
    viewport(scroll, viewHeight);
    update();
}

int VisualLayer::hitCheckbox(QPointF point) const {
    for (const auto &d : items)
        if (d.shape == Checkbox && d.rect.adjusted(-4, -4, 4, 4).contains(point))
            return d.index;
    return -1;
}

int VisualLayer::hitObject(QPointF point) const {
    for (const auto &hit : objects)
        if (hit.rect.contains(point)) return hit.index;
    return -1;
}

void VisualLayer::paint(QPainter *p) {
    p->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p->translate(0, -y());
    const qreal em = style.em();
    for (const auto &d : std::as_const(items)) {
        const auto &r = d.rect;
        if (r.bottom() < y() || r.top() > y() + height()) continue;
        p->setPen(Qt::NoPen);
        p->setBrush(d.color);
        switch (d.shape) {
        case Label:
        case Tag: {
            auto font = style.font;
            font.setPixelSize(qRound(em * (d.shape == Tag ? .74 : .91)));
            p->setFont(font);
            p->setPen(d.color);
            p->drawText(r, Qt::AlignVCenter | (d.shape == Tag ? Qt::AlignLeft : Qt::AlignRight),
                        p->fontMetrics().elidedText(d.text, Qt::ElideRight, r.width()));
            break;
        }
        case Panel: p->drawRoundedRect(r, em * .35, em * .35); break;
        case Bar: p->fillRect(r, d.color); break;
        case Chip: {
            p->drawRoundedRect(r, em * .2, em * .2);
            QColor shade = style.accent;
            shade.setAlphaF(.07);
            p->setBrush(shade);
            p->drawRoundedRect(r, em * .2, em * .2);
            break;
        }
        case Checkbox: {
            qreal corner = em * .16;
            if (d.text.isEmpty()) {
                p->setPen(QPen(d.color, qMax(1.3, em * .075)));
                p->setBrush(Qt::NoBrush);
            }
            p->drawRoundedRect(r, corner, corner);
            if (!d.text.isEmpty()) {
                p->setPen(QPen(style.paper, em * .11, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p->drawPolyline(QPolygonF{r.topLeft() + QPointF(.22, .51) * r.width(),
                                          r.topLeft() + QPointF(.43, .7) * r.width(),
                                          r.topLeft() + QPointF(.8, .3) * r.width()});
            }
            break;
        }
        case Highlight: p->fillRect(r, d.color); break;
        }
    }
}

FormulaView::FormulaView(QQuickItem *parent) : QQuickPaintedItem(parent) {
    connect(parent, &QQuickItem::widthChanged, this, [this, parent] { setWidth(parent->width()); });
    connect(parent, &QQuickItem::heightChanged, this, [this, parent] { setHeight(parent->height()); });
    setSize(parent->size());
}

void FormulaView::setImage(const Illustration &value) {
    image = value;
    update();
}

void FormulaView::paint(QPainter *p) {
    if (!image || width() < 1 || height() < 1) return;
    QSizeF size = image.size;
    if (size.width() > width() || size.height() > height())
        size.scale(width(), height(), Qt::KeepAspectRatio);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    p->drawImage(QRectF((width() - size.width()) / 2, (height() - size.height()) / 2,
                        size.width(), size.height()), image.pixels);
}
