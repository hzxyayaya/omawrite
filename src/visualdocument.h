#pragma once

#include "visualassets.h"

#include <QFont>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVector>

class QTextDocument;

struct VisualStyle {
    QFont font;
    QColor ink, paper, panel, accent, muted, warm, green, pink, border;
    int width = 720;
    int em() const { return qMax(8, font.pixelSize()); }
    static VisualStyle fromTheme(const QFont &font, int width, const QColor &ink,
                                 const QColor &paper, const QColor &panel, const QColor &accent);
};

// Source/visual ranges are half-open, in Qt's UTF-16 offsets. Typing changes only
// the corresponding Markdown slice. There is deliberately no HTML -> MD pass.
class VisualDocument {
public:
    enum Kind { Paragraph, Heading, Item, Task, Quote, Code, Cell, Display, Picture, Rule, Note };
    enum Token { Strong, Emphasis, Strike, Mono, Link, Underline, Mark, Sub, Sup, Key,
                 Formula, Image, Reference, Escape, Break };

    struct Row {
        Kind kind = Paragraph;
        int from = 0, to = 0;       // visual cursor positions
        int begin = 0, end = 0;    // source including block markers
        int left = 0, right = 0;   // editable part in source
        int group = -1;
        int depth = 0;
        int check = -1;
        QString label;
    };
    struct Span {
        Token kind;
        int from, to;
        int begin, end;
        int left, right;
        QString value;
    };
    struct Group {
        Kind kind;
        int begin, end;
        int first, last;           // row indices, inclusive
        int columns = 0;
        QString language;
        QString fence;
    };
    struct Range {
        int start, end;
        int length() const { return end - start; }
    };
    struct Edit {
        int start, end;
        QString replacement;
        int caret;                 // new source position
    };

    explicit VisualDocument(VisualAssets &assets);
    void build(const QString &markdown, QTextDocument *output, const VisualStyle &style,
               const QUrl &url);
    int rowAt(int position) const;
    int toSource(int position) const;
    int toVisual(int offset) const;
    Range rangeFor(int first, int last, bool includeStyle = false) const;
    Edit edit(int first, int last, const QString &added) const;
    bool advance(int first, int last, const QString &added, const Edit &edit);
    static QString visibleText(const QTextDocument *doc);

    Range exposed{-1, -1}; // temporarily literal Markdown
    bool inlineSource = false;
    QString source, rendered;
    QVector<Row> rows;
    QVector<Span> spans;
    QVector<Group> groups;
    VisualStyle style;

private:
    void startRow(Row row, bool spaced, bool inCell = false);
    void finishRow();
    void textRun(int begin, int end, const QTextCharFormat &format);
    void prose(int begin, int end);
    void codeLine(int begin, int end, const QString &language);
    void object(int begin, int end, const Illustration &image, const QString &label, bool center);
    void table(const QVector<Range> &lines, int start, int end, bool spaced);

    VisualAssets &m_assets;
    QTextCursor m_cursor;
    QUrl m_url;
    QTextCharFormat m_base;
    QVector<Range> m_units;
    bool m_afterTable = false;
};
