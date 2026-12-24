#include "visualdocument.h"
#include "markdownhighlighter.h"

#include <QFontMetricsF>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextImageFormat>
#include <QTextTable>
#include <algorithm>

namespace {
using Range = VisualDocument::Range;

QColor mix(QColor a, QColor b, qreal amount) {
    auto channel = [amount](int x, int y) { return qRound(x + amount * (y - x)); };
    return QColor(channel(a.red(), b.red()), channel(a.green(), b.green()), channel(a.blue(), b.blue()));
}

bool escapedAt(const QString &s, int at) {
    int backslashes = 0;
    while (at > 0 && s.at(--at) == '\\')
        ++backslashes;
    return backslashes & 1;
}

QVector<Range> cells(const QString &s, Range line) {
    while (line.start < line.end && s.at(line.start).isSpace())
        ++line.start;
    while (line.end > line.start && s.at(line.end - 1).isSpace())
        --line.end;
    if (line.start == line.end)
        return {};
    if (s.at(line.start) == '|')
        ++line.start;
    if (line.end > line.start && s.at(line.end - 1) == '|' && !escapedAt(s, line.end - 1))
        --line.end;
    QVector<Range> out;
    int start = line.start;
    for (int i = start; i <= line.end; ++i) {
        if (i == line.end || (s.at(i) == '|' && !escapedAt(s, i))) {
            int l = start, r = i;
            while (l < r && s.at(l).isSpace()) ++l;
            while (r > l && s.at(r - 1).isSpace()) --r;
            if (l == i && i > start) l = r = start + 1;
            out.append({l, r});
            start = i + 1;
        }
    }
    return out;
}

int columnCount(const QString &s, Range header, Range bar) {
    static const QRegularExpression delimiter("^:?-{1,}:?$");
    const auto columns = cells(s, bar);
    if (columns.isEmpty() || columns.size() > 64 || cells(s, header).size() != columns.size())
        return 0;
    for (auto cell : columns)
        if (!delimiter.match(s.mid(cell.start, cell.length())).hasMatch()) return 0;
    return columns.size();
}

QString normalizeLink(QString href) {
    if (href.startsWith('<') && href.endsWith('>'))
        href = href.mid(1, href.size() - 2);
    static const QRegularExpression title(R"(\s+["'][^"']*["']$)");
    href.remove(title);
    return href.replace("\\(", "(").replace("\\)", ")");
}

} // namespace

VisualStyle VisualStyle::fromTheme(const QFont &font, int width, const QColor &ink,
                                   const QColor &paper, const QColor &panel, const QColor &accent) {
    const bool dark = paper.lightnessF() < .5;
    return {font, ink, paper, panel, accent, mix(ink, paper, .27),
            mix(ink, dark ? QColor("#ffb96f") : QColor("#985108"), .67),
            mix(ink, dark ? QColor("#a7c080") : QColor("#427029"), .8),
            mix(ink, dark ? QColor("#d699b6") : QColor("#92365e"), .85),
            mix(ink, paper, .78), width};
}

VisualDocument::VisualDocument(VisualAssets &assets) : m_assets(assets) {}

QString VisualDocument::visibleText(const QTextDocument *doc) {
    return doc->toRawText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
}

void VisualDocument::startRow(Row row, bool spaced, bool inCell) {
    const auto em = style.em();
    QTextBlockFormat block;
    m_base = QTextCharFormat();
    m_base.setForeground(style.ink);
    block.setLineHeight(139, QTextBlockFormat::ProportionalHeight);
    if (spaced) block.setTopMargin(em * .8);
    switch (row.kind) {
    case Heading:
        m_base.setFontWeight(QFont::Bold);
        block.setHeadingLevel(row.depth);
        // Keep the original terminal face. Only modest steps between levels.
        static constexpr qreal levelSize[] = {1., 1.24, 1.12, 1.04, 1., .96, .92};
        m_base.setProperty(QTextFormat::FontPixelSize, qRound(em * levelSize[row.depth]));
        if (row.depth >= 5) m_base.setForeground(style.muted);
        if (!rows.isEmpty()) block.setTopMargin(spaced ? em * 1.26 : em * .45);
        block.setBottomMargin(em * .12);
        break;
    case Task:
    case Item:
        block.setLeftMargin((row.depth + 1) * em * 1.65 +
                            qMax<qreal>(0, QFontMetricsF(style.font).horizontalAdvance(row.label) - em));
        break;
    case Note:
        block.setLeftMargin(em * 2.15);
        m_base.setForeground(style.muted);
        m_base.setProperty(QTextFormat::FontPixelSize, qRound(.9 * em));
        break;
    case Quote:
        if (row.left == row.right)
            block.setLineHeight(qRound(em * .6), QTextBlockFormat::FixedHeight);
        block.setLeftMargin((row.depth + .5) * em);
        block.setRightMargin(.55 * em);
        break;
    case Code:
        m_base.setProperty(QTextFormat::FontPixelSize, qRound(.92 * em));
        block.setLeftMargin(em * .88);
        block.setRightMargin(em * .88);
        block.setLineHeight(128, QTextBlockFormat::ProportionalHeight);
        if (row.begin == groups.at(row.group).begin)
            block.setTopMargin((spaced ? 1.7 : 1.1) * em +
                               (!groups.at(row.group).language.isEmpty() ? 1.12 * em : 0));
        if (row.end == groups.at(row.group).end)
            block.setBottomMargin(.95 * em);
        break;
    case Cell:
        block.setAlignment(Qt::Alignment(row.depth));
        block.setLineHeight(120, QTextBlockFormat::ProportionalHeight);
        if (rows.size() < groups.at(row.group).first + groups.at(row.group).columns)
            m_base.setFontWeight(QFont::Bold);
        break;
    case Display:
    case Picture:
        block.setAlignment(Qt::AlignHCenter);
        block.setLineHeight(100, QTextBlockFormat::ProportionalHeight);
        block.setBottomMargin(.3 * em);
        break;
    default: break;
    }

    if (!inCell && !rows.isEmpty())
        m_cursor.insertBlock(block, m_base);
    else {
        m_cursor.setBlockFormat(block);
        m_cursor.setBlockCharFormat(m_base);
    }
    m_afterTable = false;
    row.from = m_cursor.position();
    m_units.resize(row.from);
    rows.append(row);
}

void VisualDocument::finishRow() {
    rows.last().to = m_cursor.position();
    Q_ASSERT(rows.last().to == m_units.size());
}

void VisualDocument::textRun(int begin, int end, const QTextCharFormat &format) {
    if (end <= begin) return;
    m_cursor.insertText(source.mid(begin, end - begin), format);
    for (int i = begin; i < end; ++i)
        m_units.append({i, i + 1});
}

void VisualDocument::object(int begin, int end, const Illustration &image,
                            const QString &label, bool center) {
    // Quick places an inline image at the line origin, even in a centered
    // paragraph. Center with a real inset so clicks and selection agree.
    if (rows.last().kind == Display || (rows.last().kind == Picture && begin == rows.last().left)) {
        auto block = m_cursor.blockFormat();
        block.setAlignment(Qt::AlignLeft);
        block.setLeftMargin(qMax(0, qFloor((style.width - image.size.width()) / 2)));
        m_cursor.setBlockFormat(block);
    }
    m_cursor.document()->addResource(QTextDocument::ImageResource, QUrl(image.name), image.pixels);
    QTextImageFormat fmt;
    fmt.setName(image.name);
    fmt.setProperty(QTextFormat::ImageAltText, label);
    fmt.setWidth(image.size.width());
    fmt.setHeight(image.size.height());
    if (center) fmt.setVerticalAlignment(QTextCharFormat::AlignMiddle);
    m_cursor.insertImage(fmt);
    m_units.append({begin, end});
}

void VisualDocument::table(const QVector<Range> &lines, int start, int end, bool spaced) {
    const auto divider = cells(source, lines.at(start + 1));
    const int nr = end - start, nc = divider.size(), em = style.em();
    int group = groups.size();
    groups.append({Cell, lines.at(start).start, lines.at(end).end, int(rows.size()),
                   int(rows.size()) + nr * nc - 1, nc, {}, {}});
    if (!rows.isEmpty() && !m_afterTable)
        m_cursor.insertBlock();
    QTextBlockFormat boundary;
    boundary.setLineHeight(spaced ? em : 1, QTextBlockFormat::FixedHeight);
    m_cursor.setBlockFormat(boundary);
    QTextTableFormat fmt;
    fmt.setCellPadding(qBound(2, qMin(em / 2, style.width / (nc * 8)), 16));
    fmt.setCellSpacing(0);
    fmt.setTopMargin(spaced ? .9 * em : .3 * em);
    fmt.setBottomMargin(.32 * em);
    fmt.setBorderCollapse(true);
    fmt.setBorder(0);
    fmt.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    fmt.setHeaderRowCount(1);
    QVector<QTextLength> widths;
    for (int i = 0; i < nc; ++i)
        widths.append(QTextLength(QTextLength::PercentageLength, 100.0 / nc));
    fmt.setColumnWidthConstraints(widths);
    QTextTable *grid = m_cursor.insertTable(nr, nc, fmt);
    for (int r = 0; r < nr; ++r) {
        const auto line = lines.at(start + (r == 0 ? 0 : r + 1));
        const auto fields = cells(source, line);
        for (int col = 0; col < nc; ++col) {
            auto cell = grid->cellAt(r, col);
            auto format = cell.format().toTableCellFormat();
            if (r == 0) format.setBackground(style.panel);
            format.setBottomBorder(1);
            format.setBottomBorderBrush(style.border);
            format.setBottomBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            cell.setFormat(format);
            m_cursor = cell.firstCursorPosition();
            auto body = fields.at(col);
            auto rule = source.mid(divider[col].start, divider[col].length());
            auto alignment = !rule.endsWith(':') ? Qt::AlignLeft :
                             rule.startsWith(':') ? Qt::AlignHCenter : Qt::AlignRight;
            Row row;
            row.kind = Cell;
            row.group = group;
            row.begin = row.left = body.start;
            row.right = row.end = body.end;
            row.depth = int(alignment);
            startRow(row, false, true);
            prose(row.left, row.right);
            finishRow();
        }
    }
    m_cursor = grid->lastCursorPosition();
    m_cursor.setPosition(grid->lastPosition() + 1);
    // Qt ignores top margins on the first block after a frame. A thin
    // boundary lets the following code or quote keep its normal padding.
    boundary.setLineHeight(1, QTextBlockFormat::FixedHeight);
    m_cursor.setBlockFormat(boundary);
    m_afterTable = true;
}

void VisualDocument::build(const QString &markdown, QTextDocument *doc,
                           const VisualStyle &theme, const QUrl &url) {
    source = markdown;
    m_url = url;
    style = theme;
    m_units.clear();
    m_units.reserve(source.size());
    rows.clear();
    groups.clear();
    spans.clear();
    m_afterTable = false;

    doc->setUndoRedoEnabled(false);
    doc->clear();
    doc->setDocumentMargin(0);
    doc->setDefaultFont(style.font);
    doc->setTextWidth(style.width);
    m_cursor = QTextCursor(doc);
    m_cursor.beginEditBlock();

    QVector<Range> lines;
    int from = 0;
    for (int i = 0; i <= source.size(); ++i)
        if (i == source.size() || source[i] == '\n') {
            lines.append({from, i});
            from = i + 1;
        }
    const auto line = [&](int i) { return source.mid(lines[i].start, lines[i].length()); };
    bool spaced = false;
    static const QRegularExpression heading(R"(^ {0,3}(#{1,6})[ \t]+)");
    static const QRegularExpression quote(R"(^ {0,3}(?:>[ \t]?)+)");
    static const QRegularExpression list(R"(^([ \t]*)([-+*]|\d{1,9}[.)])[ \t]+(?:\[([ xX])\][ \t]+)?)");
    static const QRegularExpression note(R"(^\[\^([^\]\s]+)\]:[ \t]*)");
    static const QRegularExpression picture(R"(^\s*!\[[^\]]*\]\((?:\\.|(?:\([^()]*\))|[^()])+\)\s*$)");
    const auto opening = inlineSource || exposed.start < 0 ? QString() :
        source.mid(exposed.start, source.indexOf('\n', exposed.start) - exposed.start).trimmed();
    const int fence = MarkdownHighlighter::openingFenceLength(opening);
    for (int i = 0; i < lines.size(); ++i) {
        const auto s = line(i);
        const auto trim = s.trimmed();
        if (!inlineSource && lines[i].start >= exposed.start && lines[i].start <= exposed.end) {
            Row raw;
            raw.begin = raw.left = lines[i].start;
            raw.end = raw.right = lines[i].end;
            startRow(raw, spaced);
            auto format = m_base;
            format.setForeground(style.accent);
            if (fence && raw.left != exposed.start && raw.right != exposed.end) {
                codeLine(raw.left, raw.right, opening.mid(fence).trimmed());
            } else if (fence) {
                textRun(raw.left, raw.right, format);
            } else {
                static const QRegularExpression punctuation(R"([#`$*_~!<>\\{}()\[\]=]+)");
                auto matches = punctuation.globalMatch(s);
                int at = raw.left;
                while (matches.hasNext()) {
                    auto match = matches.next();
                    textRun(at, raw.left + match.capturedStart(), m_base);
                    at = raw.left + match.capturedEnd();
                    textRun(raw.left + match.capturedStart(), at, format);
                }
                textRun(at, raw.right, m_base);
            }
            finishRow();
            spaced = false;
            continue;
        }
        if (s.isEmpty() && i > 0 && i + 1 < lines.size() && !spaced) {
            spaced = true;
            continue;
        }
        const auto size = MarkdownHighlighter::openingFenceLength(s);
        if (size > 0) {
            const auto marker = trim.at(0);
            int close = i + 1;
            while (close < lines.size() && !MarkdownHighlighter::closesFence(line(close), size, marker))
                ++close;
            if (close < lines.size()) {
                const int group = groups.size();
                const auto lang = trim.mid(size).trimmed();
                groups.append({Code, lines[i].start, lines[close].end, int(rows.size()),
                               int(rows.size()) + qMax(1, close - i - 1) - 1, 0, lang, trim.left(size)});
                for (int j = i + 1; j < qMax(close, i + 2); ++j) {
                    Row row;
                    row.kind = Code;
                    row.group = group;
                    row.left = lines[j].start;
                    row.right = j == close ? row.left : lines[j].end;
                    row.begin = j == i + 1 ? lines[i].start : row.left;
                    row.end = j >= close - 1 ? lines[close].end : row.right;
                    startRow(row, spaced);
                    codeLine(row.left, row.right, lang);
                    finishRow();
                    spaced = false;
                }
                i = close;
                continue;
            }
        }
        if (s.contains('|') && i + 1 < lines.size() && line(i + 1).contains('|')) {
            const int nc = columnCount(source, lines[i], lines[i + 1]);
            if (nc) {
                int end = i + 1;
                while (end + 1 < lines.size() && line(end + 1).contains('|') &&
                       cells(source, lines[end + 1]).size() == nc)
                    ++end;
                table(lines, i, end, spaced);
                spaced = false;
                i = end;
                continue;
            }
        }
        Row row;
        row.begin = row.left = lines[i].start;
        row.end = row.right = lines[i].end;
        if (trim == "$$" || trim == "\\[") {
            const auto delimiter = trim == "$$" ? "$$" : "\\]";
            int close = i + 1;
            while (close < lines.size() && line(close).trimmed() != delimiter) ++close;
            if (close < lines.size() && close > i + 1) {
                row.kind = Display;
                row.left = lines[i + 1].start;
                row.right = lines[close - 1].end;
                row.end = lines[close].end;
                i = close;
            }
        } else if (trim.size() > 4 && ((trim.startsWith("$$") && trim.endsWith("$$")) ||
                                       (trim.startsWith("\\[") && trim.endsWith("\\]")))) {
            row.kind = Display;
            row.left += s.indexOf(trim.left(2)) + 2;
            row.right = row.begin + s.lastIndexOf(trim.right(2));
        } else if (const auto m = heading.match(s); m.hasMatch()) {
            row.kind = Heading;
            row.left += m.capturedLength();
            row.depth = m.capturedLength(1);
        } else if (const auto m = quote.match(s); m.hasMatch()) {
            row.kind = Quote;
            row.depth = m.captured().count('>');
            row.left += m.capturedLength();
        } else if (MarkdownHighlighter::isThematicBreak(s)) {
            row.kind = Rule;
            row.left = row.right = row.end;
        } else if (const auto m = list.match(s); m.hasMatch()) {
            row.kind = m.capturedStart(3) >= 0 ? Task : Item;
            row.left += m.capturedLength();
            row.depth = qMin(12, int(m.captured(1).replace("\t", "    ").size() / 2));
            row.label = m.captured(2).size() > 1 ? m.captured(2) : QStringLiteral("•");
            if (row.kind == Task) row.check = row.begin + m.capturedStart(3);
        } else if (const auto m = note.match(s); m.hasMatch()) {
            row.kind = Note;
            row.left += m.capturedLength();
            row.label = m.captured(1);
        } else if (picture.match(s).hasMatch()) {
            row.kind = Picture;
        }
        if (inlineSource && exposed.start == row.begin && exposed.end == row.left) {
            row.kind = Paragraph;
            row.left = row.begin;
            row.check = -1;
        }
        startRow(row, spaced);
        if (row.kind == Display) {
            const QString tex = source.mid(row.left, row.right - row.left);
            const auto image = m_assets.equation(tex, true, style.ink, style.em(), style.width - 8);
            if (image) {
                object(row.begin, row.end, image, tex, false);
                spans.append({Formula, rows.last().from, rows.last().from + 1, row.begin, row.end,
                              row.left, row.right, tex});
            } else {
                QTextCharFormat invalid = m_base;
                invalid.setForeground(style.warm);
                textRun(row.begin, row.end, invalid);
                rows.last().left = row.begin;
                rows.last().right = row.end;
            }
        } else if (row.kind != Rule) {
            prose(row.left, row.right);
        }
        finishRow();
        spaced = false;
    }
    m_cursor.endEditBlock();
    m_cursor = QTextCursor();
    rendered = visibleText(doc);
    m_units.resize(rendered.size());
}

void VisualDocument::prose(int begin, int end) {
    if (begin == end) return;
    const auto line = source.mid(begin, end - begin);
    static const QRegularExpression markers(R"([`$\\!*_\[~=<>])");
    if (!line.contains(markers)) {
        textRun(begin, end, m_base);
        return;
    }

    // Token offsets are relative to this line, until the final insertion pass.
    // Mask literals with one placeholder per UTF-16 unit, keeping offsets stable
    // even for nested spans (a link with emphasized text or an inline formula).
    QString masked = line;
    QVector<Span> tokens;
    QHash<int, Illustration> images;
    auto add = [&](Token kind, int a, int b, int l, int r, const QString &value = {}) {
        tokens.append({kind, 0, 0, a, b, l, r, value});
    };
    auto hide = [&](int a, int b) {
        for (int i = a; i < b; ++i)
            masked[i] = QChar::ObjectReplacementCharacter;
    };
    // Hide only the active token from every parser. Keep UTF-16 offsets
    // stable even while a delimiter is incomplete or a formula is invalid.
    const bool literal = inlineSource && exposed.start >= begin && exposed.end <= end;
    if (literal) hide(exposed.start - begin, exposed.end - begin);
    if (masked.contains('`')) {
        // Match a run of backticks with a run of the same length.
        static const QRegularExpression ticks("`+");
        auto iter = ticks.globalMatch(masked);
        QVector<Range> runs;
        while (iter.hasNext()) {
            auto m = iter.next();
            runs.append({int(m.capturedStart()), int(m.capturedEnd())});
        }
        QHash<int, int> next;
        QVector<int> close(runs.size(), -1);
        for (int i = runs.size() - 1; i >= 0; --i) {
            close[i] = next.value(runs[i].length(), -1);
            next[runs[i].length()] = i;
        }
        for (int i = 0; i < runs.size(); ++i) {
            if (close[i] < 0 || escapedAt(line, runs[i].start)) continue;
            const auto a = runs[i], b = runs[close[i]];
            int l = a.end, r = b.start;
            if (r - l > 2 && line[l] == ' ' && line[r - 1] == ' ' &&
                !line.mid(l, r - l).trimmed().isEmpty()) {
                ++l;
                --r;
            }
            add(Mono, a.start, b.end, l, r);
            hide(a.start, b.end);
            i = close[i];
        }
    }

    const int available = rows.last().kind == Cell
        ? qMax(12, style.width / groups[rows.last().group].columns - style.em() - 8)
        : qMax(12, style.width - qRound(m_cursor.blockFormat().leftMargin() +
                                        m_cursor.blockFormat().rightMargin()) - 8);
    if (line.contains("![")) {
        static const QRegularExpression picture(R"(!\[([^\]]*)\]\(((?:\\.|(?:\([^()]*\))|[^()])+)\))");
        auto iter = picture.globalMatch(masked);
        while (iter.hasNext()) {
            const auto m = iter.next();
            if (escapedAt(line, m.capturedStart())) continue;
            const auto href = normalizeLink(line.mid(m.capturedStart(2), m.capturedLength(2)));
            auto img = m_assets.picture(href, m_url, available);
            if (img) {
                images.insert(m.capturedStart(), img);
                add(Image, m.capturedStart(), m.capturedEnd(), m.capturedStart(2), m.capturedEnd(2), href);
            }
            hide(m.capturedStart(), m.capturedEnd());
        }
    }
    if (line.contains('$') || line.contains("\\(") || line.contains("\\[")) {
        static const QRegularExpression formula(
            R"((?<!\$)\$(?![\s$])((?:\\.|[^\\$])+?)(?<!\s)\$(?![\d$])|\\\((.+?)\\\)|\\\[(.+?)\\\])");
        auto iter = formula.globalMatch(masked);
        while (iter.hasNext()) {
            const auto m = iter.next();
            if (escapedAt(line, m.capturedStart())) continue;
            const int k = m.lastCapturedIndex();
            const QString value = line.mid(m.capturedStart(k), m.capturedLength(k));
            auto img = m_assets.equation(value, k == 3, style.ink, style.em(), available);
            if (img) {
                images.insert(m.capturedStart(), img);
                add(Formula, m.capturedStart(), m.capturedEnd(), m.capturedStart(k), m.capturedEnd(k), value);
            }
            hide(m.capturedStart(), m.capturedEnd());
        }
    }
    if (line.contains('\\')) {
        static const QRegularExpression escape(R"(\\([!-/:-@\[-`{-~]))");
        auto iter = escape.globalMatch(masked);
        while (iter.hasNext()) {
            auto m = iter.next();
            add(Escape, m.capturedStart(), m.capturedEnd(), m.capturedStart(1), m.capturedEnd(1));
            hide(m.capturedStart(), m.capturedEnd());
        }
    }
    for (const auto &item : MarkdownHighlighter::inlineMarkup(masked)) {
        using Kind = MarkdownHighlighter::InlineKind;
        const auto token = item.kind == Kind::Bold ? Strong : item.kind == Kind::Italic ? Emphasis :
                           item.kind == Kind::Strikethrough ? Strike : Link;
        const int a = item.markers[0].start, b = item.markers[1].start + item.markers[1].length;
        const auto url = token == Link ? normalizeLink(line.mid(item.destination.start, item.destination.length))
                                        : QString();
        add(token, a, b, item.content.start, item.content.start + item.content.length, url);
        if (token == Link) hide(item.markers[1].start, b);
    }
    static const QRegularExpression extra(
        R"(==(\S(?:.*?\S)?)==|<(u|kbd|sup|sub|mark)>(.+?)</\2>|\[\^([^\]\s]+)\])");
    auto iter = extra.globalMatch(masked);
    while (iter.hasNext()) {
        auto m = iter.next();
        const auto name = m.captured(2);
        const int k = m.lastCapturedIndex();
        const auto kind = k == 4 ? Reference : name == "u" ? Underline : name == "kbd" ? Key :
                          name == "sub" ? Sub : name == "sup" ? Sup : Mark;
        add(kind, m.capturedStart(), m.capturedEnd(), m.capturedStart(k), m.capturedEnd(k),
            kind == Reference ? m.captured(k) : QString());
    }
    QHash<int, int> breaks;
    if (masked.contains('<')) {
        static const QRegularExpression br(R"(<br\s*/?>)", QRegularExpression::CaseInsensitiveOption);
        auto tags = br.globalMatch(masked);
        while (tags.hasNext()) {
            auto m = tags.next();
            int a = m.capturedStart(), b = m.capturedEnd();
            breaks.insert(a, b);
            add(Break, a, b, a, b);
        }
    }
    if (tokens.isEmpty() && !literal) {
        textRun(begin, end, m_base);
        return;
    }

    QVector<bool> hidden(line.size());
    QVector<int> styles(line.size());
    for (const auto &t : std::as_const(tokens)) {
        if (t.kind == Image || t.kind == Formula) continue;
        std::fill(hidden.begin() + t.begin, hidden.begin() + t.left, true);
        std::fill(hidden.begin() + t.right, hidden.begin() + t.end, true);
        for (int j = t.left; j < t.right; ++j)
            styles[j] |= 1 << t.kind;
    }
    constexpr int marker = 1 << 24;
    if (literal) {
        const QString punctuation = QStringLiteral("`$*_~!<>\\{}()[]=#");
        for (int j = exposed.start - begin; j < exposed.end - begin; ++j)
            if (punctuation.contains(line[j])) styles[j] |= marker;
    }
    const auto format = [&](int flags) {
        auto f = m_base;
        auto has = [&](Token k) { return flags & (1 << k); };
        if (flags & marker) f.setForeground(style.accent);
        if (has(Strong)) f.setFontWeight(QFont::Bold);
        if (has(Emphasis)) f.setFontItalic(true);
        if (has(Strike)) f.setFontStrikeOut(true);
        if (has(Link) || has(Underline)) f.setFontUnderline(true);
        if (has(Link) || has(Reference)) f.setForeground(style.accent);
        if (has(Mono) || has(Key)) {
            f.setForeground(has(Key) ? style.accent : style.warm);
            f.setProperty(QTextFormat::FontPixelSize, qRound(.95 * style.em()));
        }
        if (has(Sub) || has(Sup) || has(Reference))
            f.setVerticalAlignment(has(Sub) ? QTextCharFormat::AlignSubScript :
                                              QTextCharFormat::AlignSuperScript);
        if (has(Mark)) f.setBackground(mix(style.paper, style.warm, .26));
        return f;
    };
    QVector<int> positions(line.size() + 1);
    for (int i = 0; i < line.size();) {
        int at = m_cursor.position();
        positions[i] = at;
        if (breaks.contains(i)) {
            int j = breaks.value(i);
            m_cursor.insertText(QString(QChar::LineSeparator), format(styles[i]));
            m_units.append({begin + i, begin + j});
            std::fill(positions.begin() + i, positions.begin() + j, at);
            i = j;
        } else if (images.contains(i)) {
            const auto token = std::find_if(tokens.cbegin(), tokens.cend(), [i](const Span &s) {
                return s.begin == i && (s.kind == Image || s.kind == Formula);
            });
            object(begin + i, begin + token->end, images.value(i), token->value, true);
            std::fill(positions.begin() + i, positions.begin() + token->end, at);
            i = token->end;
        } else if (hidden[i]) {
            ++i;
        } else {
            int j = i + 1;
            while (j < line.size() && !hidden[j] && styles[j] == styles[i] &&
                   !images.contains(j) && !breaks.contains(j)) {
                positions[j] = at + j - i;
                ++j;
            }
            textRun(begin + i, begin + j, format(styles[i]));
            i = j;
        }
    }
    positions.last() = m_cursor.position();
    for (auto t : std::as_const(tokens)) {
        t.from = positions[t.begin];
        t.to = positions[t.end];
        t.begin += begin;
        t.end += begin;
        t.left += begin;
        t.right += begin;
        if (t.from < t.to) spans.append(t);
    }
}

void VisualDocument::codeLine(int begin, int end, const QString &language) {
    const auto lang = language.toLower().section(' ', 0, 0);
    if (lang.isEmpty() || lang == "text" || lang == "txt" || lang == "plain" || lang == "plaintext") {
        textRun(begin, end, m_base);
        return;
    }
    static const QRegularExpression syntax(
        R"re(("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|(//.*|#.*)|(\b(?:and|as|async|await|break|case|class|const|continue|def|do|elif|else|enum|except|export|false|False|final|finally|fn|for|from|function|if|import|in|include|int|is|let|new|not|null|None|of|or|pass|private|public|raise|return|static|struct|switch|throw|true|True|try|using|var|void|while|with|yield)\b)|(\b\d+(?:\.\d+)?\b)|(\b\w+(?=\()|--?[\w-]+))re");
    auto iter = syntax.globalMatch(source.mid(begin, end - begin));
    int prev = begin;
    while (iter.hasNext()) {
        const auto m = iter.next();
        textRun(prev, begin + m.capturedStart(), m_base);
        auto f = m_base;
        const int k = m.lastCapturedIndex();
        f.setForeground(k == 1 ? style.green : k == 2 ? style.muted : k == 3 ? style.pink :
                        k == 4 ? style.warm : style.accent);
        prev = begin + m.capturedEnd();
        textRun(begin + m.capturedStart(), prev, f);
    }
    textRun(prev, end, m_base);
}


int VisualDocument::rowAt(int pos) const {
    if (rows.isEmpty()) return -1;
    auto it = std::upper_bound(rows.cbegin(), rows.cend(), pos,
                               [](int p, const Row &r) { return p < r.from; });
    return qMax(0, int(it - rows.cbegin()) - 1);
}

int VisualDocument::toSource(int pos) const {
    if (rows.isEmpty() || pos < rows.front().from) return 0;
    const auto &row = rows[rowAt(pos)];
    if (pos > row.to)
        return row.group >= 0 ? groups[row.group].end : row.end;
    if (row.kind == Display || row.kind == Picture)
        return pos == row.from ? row.begin : pos == row.to ? row.end : m_units[pos].start;
    if (pos == row.from) return row.left;
    if (pos == row.to) return row.right;
    if (m_units[pos].start == m_units[pos - 1].end)
        return m_units[pos].start;
    // Typing immediately after a formatted run should continue in plain text.
    int result = m_units[pos - 1].end;
    for (const auto &s : spans)
        if (s.to == pos)
            result = qMax(result, s.end);
    return result;
}

int VisualDocument::toVisual(int offset) const {
    if (rows.isEmpty() || offset < 0) return 0;
    auto row = std::lower_bound(rows.cbegin(), rows.cend(), offset,
                                [](const Row &r, int p) { return r.end < p; });
    if (row == rows.cend()) return rows.last().to;
    if (offset <= row->begin) return row->from;
    if (offset >= row->end) return row->to;
    auto it = std::lower_bound(m_units.cbegin() + row->from, m_units.cbegin() + row->to, offset,
                               [](const Range &r, int p) { return r.end <= p; });
    return int(it - m_units.cbegin());
}

VisualDocument::Range VisualDocument::rangeFor(int first, int last, bool includeStyle) const {
    if (first > last) std::swap(first, last);
    if (rows.isEmpty()) return {0, 0};
    first = qBound(0, first, int(rendered.size()));
    last = qBound(first, last, int(rendered.size()));
    if (first == last) return {toSource(first), toSource(first)};
    if (includeStyle && first == 0 && last == rendered.size())
        return {0, int(source.size())};

    const Row &a = rows[rowAt(first)], &b = rows[rowAt(last)];
    int l = first >= a.from && first < a.to ? m_units[first].start : toSource(first);
    int r = last > b.from && last <= b.to ? m_units[last - 1].end : toSource(last);
    for (const Span &s : spans) {
        if (s.to <= first || last <= s.from) continue;
        // When a selection crosses just one delimiter, consume its matching
        // delimiter only if the run itself is fully selected. Otherwise move
        // the unpaired delimiter to the surviving text in edit().
        if (first <= s.from && last >= s.to &&
            (includeStyle || s.kind == Escape || first < s.from || last > s.to)) {
            l = qMin(l, s.begin);
            r = qMax(r, s.end);
        }
    }
    if (includeStyle) {
        if (first <= a.from && last >= a.to && a.kind != Code) l = a.begin;
        if (last >= b.to && first <= b.from && b.kind != Code) r = b.end;
        for (const auto &g : groups) {
            if (first <= rows[g.first].from && last >= rows[g.last].to) {
                l = qMin(l, g.begin);
                r = qMax(r, g.end);
            }
        }
    }
    return {l, qMax(l, r)};
}

VisualDocument::Edit VisualDocument::edit(int first, int last, const QString &added) const {
    if (first > last) std::swap(first, last);
    auto [start, end] = rangeFor(first, last);
    QString replacement = added;
    if (rows.isEmpty()) return {0, 0, added, int(added.size())};
    const auto &a = rows[rowAt(first)], &b = rows[rowAt(last)];
    if (first == 0 && last == rendered.size() && first != last &&
            (added.isEmpty() || &a != &b)) {
        return {0, int(source.size()), added, int(added.size())};
    }
    if (a.kind == Cell && &a == &b) {
        // In a cell consisting of a single formatted value, inserting the
        // first digit/letter edits that value, just like replacing it.
        if (first == last && first == a.from && a.from < a.to && m_units[a.from].start > a.left)
            start = end = m_units[a.from].start;
        // A literal pipe in a cell must not split the Markdown table.
        QString escaped;
        for (auto c : added) {
            if (c == '|' && !escapedAt(escaped, escaped.size())) escaped += '\\';
            escaped += c == '\n' ? QStringLiteral("<br>") : QString(c);
        }
        replacement = escaped;
    }
    if (a.kind == Code && a.left == a.right && a.right < a.end &&
            source.mid(a.right, groups[a.group].fence.size()) == groups[a.group].fence)
        replacement += '\n';
    if (first == last && !added.isEmpty() && !added.contains('\n')) {
        // Images and standalone equations are atomic. Preserve both lines of
        // their delimiters when typing directly next to them.
        if (((a.kind == Picture || a.kind == Display) && a.to == a.from + 1) ||
                (a.kind == Cell && (first < a.from || first > a.to))) {
            if (first <= a.from)
                return {start, start, added + "\n\n", start + int(added.size())};
            return {start, start, "\n\n" + added, start + 2 + int(added.size())};
        }
    }

    QString before, after;
    if (first < last) {
        QVector<Range> leading, trailing;
        for (const auto &s : spans) {
            if (last <= s.from || first >= s.to) continue;
            if (first <= s.from && last >= s.to) {
                if (added.isEmpty()) {
                    start = qMin(start, s.begin);
                    end = qMax(end, s.end);
                }
            } else if (s.from < first && s.to < last) {
                trailing.append({s.right, s.end});
            } else if (first < s.from && last < s.to) {
                leading.append({s.begin, s.left});
            }
        }
        auto delimiters = [&](QVector<Range> ranges) {
            std::sort(ranges.begin(), ranges.end(), [](Range x, Range y) { return x.start < y.start; });
            QString result;
            for (auto part : ranges) result += source.mid(part.start, part.length());
            return result;
        };
        before = delimiters(trailing);
        after = delimiters(leading);
        if (&a != &b) {
            if (first == a.from && a.kind != Code && a.kind != Cell) start = a.begin;
            if (last == b.from && first == a.from && b.kind != Cell) end = b.begin;
            for (const auto &g : groups) {
                auto &left = rows[g.first], &right = rows[g.last];
                if (first <= left.from && last >= right.to) {
                    start = qMin(start, g.begin);
                    end = qMax(end, g.end);
                }
            }
        }
    }
    const int caret = start + before.size() + (a.kind == Code ? added.size() : replacement.size());
    return {start, end, before + replacement + after, caret};
}

// Keep the offsets current synchronously while Qt finishes its input event.
// Reparse markup after delivery, never inside an IME preedit or cursor move.
bool VisualDocument::advance(int first, int last, const QString &added, const Edit &edit) {
    const int index = rowAt(first), final = rowAt(last);
    if (index < 0 || first < 0 || last < first || last > rendered.size()) return false;
    if (!first && last == rendered.size() && first != last && !edit.start &&
            edit.end == source.size() && edit.replacement == added) {
        // Replacing a selection that includes the entire document also drops
        // invisible table frames, heading markers and fences in one step.
        source = rendered = added;
        groups.clear();
        spans.clear();
        Row plain;
        plain.to = plain.right = plain.end = added.size();
        rows = {plain};
        m_units.resize(added.size());
        for (int i = 0; i < added.size(); ++i) m_units[i] = {i, i + 1};
        return false;
    }
    const int delta = added.size() - (last - first);
    const int sourceDelta = edit.replacement.size() - (edit.end - edit.start);
    auto &row = rows[index];
    bool simple = index == final && first >= row.from && last <= row.to &&
                  !added.contains('\n') && edit.replacement == added &&
                  edit.start >= row.left && edit.end <= row.right &&
                  row.kind != Display && row.kind != Picture && row.kind != Rule;
    const auto shift = [](int &p, int d, int min) { p = qMax(min, p + d); };
    auto &tail = rows[final];
    row.to = tail.to + delta;
    row.right = qMax(row.left, tail.right + sourceDelta);
    row.end = qMax(row.right, tail.end + sourceDelta);
    if (index != final) {
        row.kind = Paragraph;
        row.group = -1;
        rows.remove(index + 1, final - index);
    }
    for (int i = index + 1; i < rows.size(); ++i) {
        auto &r = rows[i];
        r.begin += sourceDelta;
        r.end += sourceDelta;
        r.left += sourceDelta;
        r.right += sourceDelta;
        if (r.check >= 0) r.check += sourceDelta;
        r.from += delta;
        r.to += delta;
    }
    for (auto &g : groups) {
        if (g.first > final) {
            g.begin += sourceDelta;
            g.end += sourceDelta;
            g.first -= final - index;
            g.last -= final - index;
        } else if (g.last >= index) {
            g.end += sourceDelta;
            g.first = qMin(index, g.first);
            g.last = qMax(index, g.last - (final - index));
        }
    }
    for (auto &span : spans) {
        if (span.end <= edit.start) continue;
        if (span.begin >= edit.end) {
            span.begin += sourceDelta;
            span.end += sourceDelta;
            span.left += sourceDelta;
            span.right += sourceDelta;
            span.from += delta;
            span.to += delta;
        } else if (edit.start >= span.left && edit.end <= span.right) {
            span.to += delta;
            span.end += sourceDelta;
            span.right += sourceDelta;
        } else {
            simple = false;
            span.to = span.from;
        }
    }
    spans.removeIf([](const Span &s) { return s.from >= s.to; });
    if (delta > 0) m_units.insert(first, delta, {0, 0});
    if (delta < 0) m_units.remove(first, -delta);
    int at = edit.start;
    if (!added.isEmpty() && edit.replacement != added && edit.replacement.contains(added))
        at += edit.replacement.indexOf(added);
    for (int i = 0; i < added.size(); ++i) {
        int next = at + 1;
        if (added[i] == '|' && edit.replacement.mid(at - edit.start, 2) == "\\|") ++next;
        m_units[first + i] = {at, next};
        at = next;
    }
    if (sourceDelta) {
        for (int i = first + added.size(); i < m_units.size(); ++i) {
            if (m_units[i].end == 0) continue;
            shift(m_units[i].start, sourceDelta, edit.start);
            shift(m_units[i].end, sourceDelta, edit.start);
        }
    }
    rendered.replace(first, last - first, added);
    source.replace(edit.start, edit.end - edit.start, edit.replacement);
    return simple;
}
