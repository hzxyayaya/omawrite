#include "visualeditor.h"
#include "visuallayer.h"

#include "backend.h"
#include "markdownhighlighter.h"

#include <QAbstractTextDocumentLayout>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputMethod>
#include <QMimeData>
#include <QQuickTextDocument>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QUuid>

using Page = VisualDocument;

VisualEditor::VisualEditor(Backend *backend, QObject *parent) :
    QObject(parent), m_backend(backend) {
    m_refresh.setSingleShot(true);
    m_arrange.setSingleShot(true);
    connect(&m_refresh, &QTimer::timeout, this, &VisualEditor::refresh);
    connect(&m_arrange, &QTimer::timeout, this, [this] {
        if (m_active && !m_building && m_layer && m_view && !m_refresh.isActive())
            m_layer->arrange(m_page, m_view);
    });
    connect(backend, &Backend::fileOpened, this, [this] {
        stopTypingStyle();
        m_reset = true;
        m_pendingCaret = -1;
        schedule();
    });
    connect(backend, &Backend::fileUrlChanged, this, [this] { schedule(); });
    connect(backend, &Backend::themeColorsChanged, this, &VisualEditor::layoutChanged);
}

void VisualEditor::attach(QObject *raw, QObject *view, QQuickItem *item) {
    auto *input = qobject_cast<QQuickTextDocument *>(raw);
    auto *output = qobject_cast<QQuickTextDocument *>(view);
    if (!input || !output || !item || m_item) return;
    m_item = item;
    m_raw = input->textDocument();
    m_view = output->textDocument();
    m_layer = new VisualLayer(item);
    m_backend->showSourceMarkers();
    connect(m_view, &QTextDocument::contentsChange, this, &VisualEditor::changed);
    connect(m_raw, &QTextDocument::contentsChanged, this, [this] {
        if (!m_writing && !m_building && m_active && m_page.source != m_backend->documentText())
            schedule();
    });
    rebuild(0);
}

VisualStyle VisualEditor::style() const {
    QFont font = m_item->property("font").value<QFont>();
    auto theme = VisualStyle::fromTheme(font, qMax(60, qFloor(m_item->width())),
            QColor(m_backend->themeForeground()), QColor(m_backend->themeBackground()),
            QColor(m_backend->themePanelBackground()), QColor(m_backend->themeAccent()));
    if (!m_backend->themeOrange().isEmpty()) theme.warm = QColor(m_backend->themeOrange());
    if (!m_backend->themeMagenta().isEmpty()) theme.pink = QColor(m_backend->themeMagenta());
    if (!m_backend->themeGreen().isEmpty()) theme.green = QColor(m_backend->themeGreen());
    return theme;
}

void VisualEditor::viewport(qreal top, qreal height) {
    if (m_layer) m_layer->viewport(qMax(0., top), height);
}

void VisualEditor::layoutChanged() {
    if (!m_building && m_view) schedule(16);
}

bool VisualEditor::composing() const {
    return m_item && m_item->property("inputMethodComposing").toBool();
}

void VisualEditor::inputSettled() {
    if (m_deferred && !composing()) schedule();
}

int VisualEditor::cursor() const {
    return m_item ? m_item->property("cursorPosition").toInt() : 0;
}

VisualEditor::Range VisualEditor::selection() const {
    return {m_item->property("selectionStart").toInt(), m_item->property("selectionEnd").toInt()};
}

int VisualEditor::anchor() const {
    auto s = selection();
    return cursor() == s.start ? s.end : s.start;
}

void VisualEditor::select(int anchor, int position) {
    if (!m_view || !m_item) return;
    const int limit = m_view->characterCount() - 1;
    anchor = qBound(0, anchor, limit);
    position = qBound(0, position, limit);
    if (anchor == position) {
        m_item->setProperty("cursorPosition", position);
    } else {
        QMetaObject::invokeMethod(m_item, "select", Q_ARG(int, anchor), Q_ARG(int, position));
    }
}

void VisualEditor::setActive(bool active) {
    stopTypingStyle();
    m_page.exposed = {-1, -1};
    m_active = active;
    m_refresh.stop();
    if (active && m_view) rebuild(0);
}

int VisualEditor::toSource(int position) const {
    return m_page.toSource(position);
}

int VisualEditor::toVisual(int offset) const {
    return m_page.toVisual(offset);
}

void VisualEditor::selectSource(int anchor, int cursor) {
    if (!m_active) return;
    if (m_refresh.isActive() || m_page.source != m_backend->documentText()) {
        rebuild(cursor, anchor);
    } else {
        select(m_page.toVisual(anchor), m_page.toVisual(cursor));
    }
}

void VisualEditor::schedule(int ms) {
    if (!m_active || !m_view || m_building) return;
    if (!m_refresh.isActive() || m_refresh.remainingTime() > ms) m_refresh.start(ms);
}

void VisualEditor::refresh() {
    if (m_reset) rebuild(0);
    else rebuild(m_pendingCaret);
}

void VisualEditor::rebuild(int sourceCursor, int sourceAnchor) {
    if (!m_active || m_building || !m_view || !m_item) return;
    if (composing()) {
        m_deferred = true;
        return;
    }
    m_deferred = false;
    m_refresh.stop();
    m_arrange.stop();
    m_pendingCaret = -1;
    if (sourceCursor < 0) {
        sourceCursor = m_page.toSource(cursor());
        sourceAnchor = m_page.toSource(anchor());
    }
    if (sourceAnchor < 0) sourceAnchor = sourceCursor;
    m_building = true;
    emit buildingChanged();
    if (m_reset || sourceCursor < m_page.exposed.start || sourceCursor > m_page.exposed.end)
        m_page.exposed = {-1, -1};
    m_page.build(m_backend->documentText(), m_view, style(), m_backend->fileUrl());
    select(m_page.toVisual(sourceAnchor), m_page.toVisual(sourceCursor));
    m_layer->arrange(m_page, m_view);
    m_reset = false;
    m_building = false;
    emit buildingChanged();
}

bool VisualEditor::protectedSelection(int from, int to) const {
    if (from == to || (from == 0 && to == m_page.rendered.size())) return false;
    const int i = m_page.rowAt(from), j = m_page.rowAt(to);
    if (i == j || i < 0) return false;
    for (const auto &g : m_page.groups) {
        if (g.last < i || g.first > j) continue;
        if (from <= m_page.rows[g.first].from && to >= m_page.rows[g.last].to) continue;
        if (g.kind == Page::Code && i >= g.first && j <= g.last) continue;
        return true;
    }
    return false;
}

void VisualEditor::changed(int pos, int removed, int inserted) {
    if (!m_active || m_building || m_writing || !m_view || !m_raw) return;
    const auto now = Page::visibleText(m_view);
    const auto &before = m_page.rendered;
    if (before == now) return;
    if (m_page.source != m_backend->documentText()) {
        schedule();
        return;
    }
    // IMEs may re-submit an entire surrounding paragraph. Minimize just that
    // region, preserving the actual location when there are repeated letters.
    int a = qBound(0, pos, int(qMin(before.size(), now.size())));
    int b = qBound(a, pos + removed, int(before.size()));
    int c = qBound(a, pos + inserted, int(now.size()));
    if (before.size() - b != now.size() - c || QStringView(before).mid(b) != QStringView(now).mid(c)) {
        b = before.size();
        c = now.size();
    }
    while (b > a && c > a && before[b - 1] == now[c - 1]) { --b; --c; }
    while (a < b && a < c && before[a] == now[a]) ++a;
    const auto added = now.mid(a, c - a);
    static const QRegularExpression objects(QStringLiteral("[\\x{fdd0}\\x{fdd1}\\x{fffc}]"));
    if (protectedSelection(a, b) || added.contains(objects)) {
        m_pendingCaret = m_page.toSource(a);
        schedule();
        return;
    }
    m_reset = false;
    auto edit = m_page.edit(a, b, added);
    const bool styled = !m_marker.isEmpty() && a == m_markPosition && a == b &&
                        !added.isEmpty() && !added.contains('\n');
    if (styled) {
        if (m_markOffset < 0) {
            // Defer writing a pair of delimiters until it has actual content.
            edit.replacement = m_marker + edit.replacement + m_marker;
            edit.caret += m_marker.size();
        } else {
            edit.start = edit.end = m_markOffset;
            edit.caret = m_markOffset + edit.replacement.size();
        }
        m_markOffset = edit.caret;
        m_markPosition += added.size();
    } else {
        stopTypingStyle();
    }
    const auto row = m_page.rows.value(m_page.rowAt(a));
    const auto deleted = before.mid(a, b - a);
    {
        // Consecutive keystrokes form one undo step. Never join a paste,
        // a composition commit, a structural edit, a replacement or a save.
        const bool letter = edit.start == edit.end && added.size() == 1 &&
                            added == edit.replacement && added.at(0).isLetterOrNumber();
        const bool join = letter && edit.start == m_lastEnd && m_raw->revision() == m_lastRevision &&
                          m_lastInput.isValid() && m_lastInput.elapsed() < 900 &&
                          m_raw->isUndoAvailable() && m_backend->modified();
        QScopedValueRollback guard(m_writing, true);
        m_backend->editRange(edit.start, edit.end, edit.replacement, join);
        m_lastEnd = letter ? edit.caret : -1;
        m_lastRevision = m_raw->revision();
        m_lastInput.start();
    }
    auto &range = m_page.exposed;
    if (range.start >= 0) {
        if (edit.start >= range.start && edit.end <= range.end)
            range.end += edit.replacement.size() - (edit.end - edit.start);
        else
            range = {-1, -1};
    }
    const auto simple = m_page.advance(a, b, added, edit);
    m_pendingCaret = simple && !styled ? -1 : edit.caret;
    static const QRegularExpression special(R"([\s*#`~_|\-+=$\[\]><()!\\.:])");
    bool nearSpan = false;
    if (simple && !styled) {
        for (const auto &span : std::as_const(m_page.spans)) {
            if (span.from == a || span.to == a || span.from == c || span.to == c) {
                nearSpan = true;
                break;
            }
        }
    }
    // Ordinary typing updates the native document directly. Rebuild only
    // when syntax or inherited formatting might have changed.
    if (!simple || styled || nearSpan || row.kind == Page::Code ||
        added.contains(special) || deleted.contains(special) ||
        ((a == row.from || a == row.to) && m_page.source.mid(row.begin, row.end - row.begin).contains(special)) ||
        m_page.source != m_backend->documentText()) {
        schedule(simple && !styled ? 24 : 0);
    } else if (m_layer) {
        m_arrange.start(0);
    }
}

void VisualEditor::replace(int start, int end, const QString &text, int caret, int anchor) {
    stopTypingStyle();
    if (!m_raw || m_building || !m_active || m_page.source != m_backend->documentText()) {
        schedule();
        return;
    }
    {
        QScopedValueRollback guard(m_writing, true);
        auto &range = m_page.exposed;
        if (range.start >= 0 && start >= range.start && end <= range.end)
            range.end += text.size() - (end - start);
        else
            range = {-1, -1};
        m_backend->replaceRange(start, end, text);
    }
    rebuild(caret < 0 ? start + int(text.size()) : caret, anchor);
    emit revealRequested();
}

void VisualEditor::apply(const Edit &edit) {
    replace(edit.start, edit.end, edit.replacement, edit.caret);
}

void VisualEditor::stopTypingStyle() {
    if (m_marker.isEmpty()) return;
    m_marker.clear();
    m_markOffset = m_markPosition = -1;
    emit typingMarkerChanged();
}

void VisualEditor::cursorMoved() {
    if (!m_marker.isEmpty() && !m_building && cursor() != m_markPosition &&
            m_page.rendered == Page::visibleText(m_view))
        stopTypingStyle();
}

void VisualEditor::undo(bool redo) {
    stopTypingStyle();
    m_page.exposed = {-1, -1};
    if (!m_raw || (redo ? !m_raw->isRedoAvailable() : !m_raw->isUndoAvailable())) return;
    QTextCursor position(m_raw);
    {
        QScopedValueRollback guard(m_writing, true);
        if (redo) m_raw->redo(&position);
        else m_raw->undo(&position);
    }
    rebuild(position.position());
    emit revealRequested();
}

void VisualEditor::wrap(const QString &marker) {
    if (m_page.rows.isEmpty()) return;
    auto [a, b] = selection();
    const auto row = m_page.rows[m_page.rowAt(a)];
    if (row.kind == Page::Code || row.kind == Page::Display || b > row.to) return;
    if (a == b && m_marker == marker) {
        stopTypingStyle();
        return;
    }
    stopTypingStyle();
    const auto kind = marker == "**" ? Page::Strong : marker == "*" ? Page::Emphasis :
                      marker == "~~" ? Page::Strike : marker == "==" ? Page::Mark : Page::Mono;
    for (const auto &span : std::as_const(m_page.spans)) {
        if (span.kind != kind || span.from > a || span.to < b) continue;
        if (a == b && a == span.to) {
            m_markOffset = span.right;
            break;
        }
        const auto body = m_page.source.mid(span.left, span.right - span.left);
        const int offset = qBound(0, m_page.toSource(a) - span.left, int(body.size()));
        replace(span.begin, span.end, body, span.begin + (a == b ? offset : int(body.size())),
                a == b ? -1 : span.begin);
        return;
    }
    if (a == b) {
        m_marker = marker;
        m_markPosition = a;
        emit typingMarkerChanged();
        return;
    }
    const auto range = m_page.rangeFor(a, b);
    const auto text = m_page.source.mid(range.start, range.length());
    const int start = range.start + marker.size();
    replace(range.start, range.end, marker + text + marker, start + text.size(), start);
}

void VisualEditor::toggleTask(int index) {
    if (index < 0 || index >= m_page.rows.size()) return;
    const auto row = m_page.rows[index];
    if (row.kind != Page::Task || row.check < 0 || row.check >= m_page.source.size()) return;
    const QString state = m_page.source[row.check] == ' ' ? "x" : " ";
    replace(row.check, row.check + 1, state, row.left);
}

void VisualEditor::revealSyntax(int position) {
    if (!m_active || m_building || composing() || m_page.rows.isEmpty() ||
        cursor() != anchor() || m_page.source != m_backend->documentText()) return;
    if (position < 0) position = cursor();
    const auto row = m_page.rows[m_page.rowAt(position)];
    int offset = m_page.toSource(position);
    auto &range = m_page.exposed;
    if (range.start >= 0 && offset >= range.start && offset <= range.end) return;
    Page::Range next{-1, -1};
    bool literal = false;
    if (row.kind == Page::Code) {
        const auto &group = m_page.groups[row.group];
        next = {group.begin, group.end};
    } else if (row.kind == Page::Display || row.kind == Page::Picture || row.kind == Page::Rule) {
        next = {row.begin, row.end};
    } else if (row.kind != Page::Cell) {
        const Page::Span *active = nullptr;
        for (const auto &span : std::as_const(m_page.spans)) {
            if (position < span.from || position > span.to) continue;
            if (!active || span.end - span.begin < active->end - active->begin)
                active = &span;
        }
        if (active) {
            next = {active->begin, active->end};
            literal = true;
            offset = qBound(active->left, offset, active->right);
        } else if (row.left > row.begin) {
            next = {row.begin, row.left};
            literal = true;
        }
    }
    if (next.start == range.start && next.end == range.end) return;
    m_page.inlineSource = literal;
    range = next;
    rebuild(offset);
    emit revealRequested();
}

void VisualEditor::tap(qreal x, qreal y, int mods) {
    if (!m_layer || !m_active) return;
    const QPointF point(x, y);
    const auto check = m_layer->hitCheckbox(point);
    if (check >= 0) {
        toggleTask(check);
        return;
    }
    const auto i = m_layer->hitObject(point);
    if (i < 0 || i >= m_page.spans.size()) {
        revealSyntax();
        return;
    }
    auto span = m_page.spans[i];
    if (span.kind == Page::Reference) {
        for (const auto &r : std::as_const(m_page.rows))
            if (r.kind == Page::Note && r.label == span.value) {
                select(r.from, r.from);
                emit revealRequested();
                break;
            }
    } else if (span.kind == Page::Link &&
               ((mods | QGuiApplication::keyboardModifiers().toInt()) & Qt::ControlModifier)) {
        auto url = Backend::normalizedLinkUrl(span.value);
        if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
    } else if ((span.kind == Page::Formula || span.kind == Page::Image) &&
               (mods & Qt::ControlModifier || m_page.rows[m_page.rowAt(span.from)].kind == Page::Cell)) {
        startComposition(i);
    } else if (span.kind == Page::Formula || span.kind == Page::Image) {
        const auto row = m_page.rows[m_page.rowAt(span.from)];
        m_page.inlineSource = row.kind != Page::Display && row.kind != Page::Picture;
        m_page.exposed = {span.begin, span.end};
        rebuild(span.right);
        emit revealRequested();
    } else {
        revealSyntax();
    }
}

bool VisualEditor::interactive(qreal x, qreal y) const {
    return m_layer && (m_layer->hitCheckbox({x, y}) >= 0 || m_layer->hitObject({x, y}) >= 0);
}

bool VisualEditor::key(int key, int mods) {
    if (!m_active || m_building || m_page.rows.isEmpty() || composing()) return false;
    // A pending escape (e.g. a pipe in a table) has a new source offset.
    // Commit it before navigation so the queued redraw cannot undo a Tab.
    if (m_pendingCaret >= 0 && m_refresh.isActive()) refresh();
    const bool ctrl = mods & Qt::ControlModifier, shift = mods & Qt::ShiftModifier;
    if (m_page.exposed.start >= 0) {
        if (key == Qt::Key_Escape || (ctrl && (key == Qt::Key_Return || key == Qt::Key_Enter))) {
            m_page.exposed = {-1, -1};
            rebuild();
            emit revealRequested();
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            auto [a, b] = selection();
            apply(m_page.edit(a, b, "\n"));
            return true;
        }
    }
    if (mods & (Qt::MetaModifier | Qt::AltModifier)) return false;
    if (ctrl) {
        switch (key) {
        case Qt::Key_C: if (shift) return false; copy(false); return true;
        case Qt::Key_X: if (shift) return false; copy(true); return true;
        case Qt::Key_V: paste(); return true;
        case Qt::Key_Z: undo(shift); return true;
        case Qt::Key_Y: undo(true); return true;
        case Qt::Key_A: select(0, m_page.rendered.size()); return true;
        case Qt::Key_B: wrap("**"); return true;
        case Qt::Key_I: wrap("*"); return true;
        case Qt::Key_K: compose("link"); return true;
        case Qt::Key_QuoteLeft: wrap("`"); return true;
        case Qt::Key_Return:
        case Qt::Key_Enter: enter(shift, true); return true;
        default: return false;
        }
    }
    if (key == Qt::Key_Insert && shift) { paste(); return true; }
    if (key == Qt::Key_Return || key == Qt::Key_Enter) { enter(shift, false); return true; }
    if (key == Qt::Key_Backspace || key == Qt::Key_Delete) return remove(key == Qt::Key_Backspace);
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) return indent(shift || key == Qt::Key_Backtab);
    return false;
}

void VisualEditor::enter(bool shift, bool ctrl) {
    auto [a, b] = selection();
    const int idx = m_page.rowAt(a);
    const auto row = m_page.rows[idx];
    const auto &src = m_page.source;
    if (row.kind == Page::Cell) {
        if (ctrl) leaveGroup(m_page.groups[row.group]);
        else if (shift && b <= row.to) apply(m_page.edit(a, b, "\n"));
        else moveCell(m_page.groups[row.group].columns);
        return;
    }
    if (protectedSelection(a, b)) return;
    if (row.kind == Page::Code) {
        if (ctrl) {
            leaveGroup(m_page.groups[row.group]);
            return;
        }
        const auto line = src.mid(row.left, m_page.toSource(a) - row.left);
        int spaces = 0;
        while (spaces < line.size() && line[spaces].isSpace()) ++spaces;
        apply(m_page.edit(a, b, "\n" + line.left(spaces)));
        return;
    }
    if (row.kind == Page::Task && ctrl) {
        toggleTask(idx);
        return;
    }
    if (shift) {
        apply(m_page.edit(a, b, "\n"));
        return;
    }
    if (row.kind == Page::Display || row.kind == Page::Picture || row.kind == Page::Rule) {
        replace(row.end, row.end, "\n\n");
        return;
    }
    if (row.kind == Page::Task || row.kind == Page::Item || row.kind == Page::Quote) {
        if (row.from == row.to || (a == row.from && b == row.to)) {
            replace(row.begin, row.end, "");
            return;
        }
        auto prefix = src.mid(row.begin, row.left - row.begin);
        if (row.kind == Page::Task) prefix[row.check - row.begin] = ' ';
        if (row.label.size() > 1 && row.label.at(0).isDigit()) {
            const auto number = row.label.chopped(1);
            prefix.replace(number + row.label.right(1),
                           QString::number(number.toLongLong() + 1) + row.label.right(1));
        }
        apply(m_page.edit(a, b, "\n" + prefix));
        return;
    }
    if (a == row.to && a == b && row.kind == Page::Paragraph) {
        const auto text = src.mid(row.left, row.right - row.left);
        const auto size = MarkdownHighlighter::openingFenceLength(text);
        if (size > 0) {
            replace(row.end, row.end, "\n\n" + text.trimmed().left(size), row.end + 1);
            return;
        }
        if (text.trimmed() == "$$") {
            select(row.from, row.to);
            compose("formula");
            return;
        }
    }
    apply(m_page.edit(a, b, row.to == row.from ? "\n" : "\n\n"));
}

bool VisualEditor::remove(bool backwards) {
    auto [a, b] = selection();
    if (a != b) {
        if (!protectedSelection(a, b)) apply(m_page.edit(a, b, {}));
        return true;
    }
    const int i = m_page.rowAt(a);
    auto row = m_page.rows[i];
    if (row.kind == Page::Rule) {
        replace(row.begin, row.end, "");
        return true;
    }
    if (backwards ? (a > row.from && a <= row.to) : (a >= row.from && a < row.to))
        return false;
    if (row.kind == Page::Cell) return true;
    if (backwards && (row.kind == Page::Heading || row.kind == Page::Item ||
                      row.kind == Page::Task || row.kind == Page::Quote || row.kind == Page::Note)) {
        replace(row.begin, row.left, "");
        return true;
    }
    if (row.kind == Page::Code && row.from == row.to && row.begin != row.left && row.end != row.right) {
        replace(row.begin, row.end, "");
        return true;
    }
    const auto next = i + (backwards ? -1 : 1);
    if (next < 0 || next >= m_page.rows.size()) return true;
    const auto &other = m_page.rows[next];
    if (row.group != other.group) {
        if (row.from == row.to && row.group < 0) {
            if (backwards) replace(other.end, row.end, "");
            else replace(row.begin, other.begin, "");
        } else {
            int target = backwards ? other.to : other.from;
            select(target, target);
        }
        return true;
    }
    const auto &left = backwards ? other : row;
    const auto &right = backwards ? row : other;
    if (left.kind == Page::Display || left.kind == Page::Picture || left.kind == Page::Rule) {
        if (right.from == right.to) replace(left.end, right.end, "");
        else select(left.to, left.to);
        return true;
    }
    if (right.kind == Page::Display || right.kind == Page::Picture || right.kind == Page::Rule) {
        if (left.from == left.to) replace(left.begin, right.begin, "");
        else select(right.from, right.from);
        return true;
    }
    replace(left.end, right.left, "");
    return true;
}

bool VisualEditor::indent(bool backwards) {
    const auto [a, b] = selection();
    const int i = m_page.rowAt(a);
    const auto row = m_page.rows[i];
    if (row.kind == Page::Cell) {
        moveCell(backwards ? -1 : 1);
        return true;
    }
    if (row.kind != Page::Item && row.kind != Page::Task && row.kind != Page::Code &&
        row.kind != Page::Quote)
        return false;
    if (!backwards && row.kind == Page::Code && a == b) {
        apply(m_page.edit(a, b, "    "));
        return true;
    }
    const int last = m_page.rowAt(b);
    const int start = row.kind == Page::Code ? row.left : row.begin;
    const int end = m_page.rows[last].right;
    QString out = m_page.source.mid(start, end - start);
    int size = 0;
    for (int j = last; j >= i; --j) {
        auto r = m_page.rows[j];
        if (r.group != row.group || (r.kind != row.kind && r.kind != Page::Task && r.kind != Page::Item))
            return true;
        const int at = (r.kind == Page::Code ? r.left : r.begin) - start;
        const auto prefix = row.kind == Page::Quote ? "> " : row.kind == Page::Code ? "    " : "  ";
        if (!backwards) {
            out.insert(at, prefix);
        } else if (out.mid(at).startsWith(prefix)) {
            out.remove(at, qstrlen(prefix));
        } else if (out.mid(at).startsWith(' ') || out.mid(at).startsWith('\t')) {
            out.remove(at, 1);
        }
        if (j == i) size = out.size() - (end - start);
    }
    replace(start, end, out, qMax(start, m_page.toSource(b) + size),
            a == b ? -1 : start);
    return true;
}


bool VisualEditor::inTable() const {
    auto i = m_page.rowAt(cursor());
    return i >= 0 && m_page.rows[i].kind == Page::Cell;
}

void VisualEditor::leaveGroup(const Group &group) {
    if (group.last + 1 < m_page.rows.size()) {
        int at = m_page.rows[group.last + 1].from;
        select(at, at);
        emit revealRequested();
    } else {
        replace(group.end, group.end, "\n\n");
    }
}

void VisualEditor::moveCell(int step) {
    const int i = m_page.rowAt(cursor());
    const auto &g = m_page.groups[m_page.rows[i].group];
    if (i + step < g.first) return;
    if (i + step > g.last) {
        const int target = i + step;
        tableAction("rowEnd");
        if (target >= m_page.rows.size()) return;
        const auto &r = m_page.rows[target];
        select(r.from, r.to);
    } else {
        const auto &r = m_page.rows[i + step];
        select(r.from, r.to);
    }
    emit revealRequested();
}

void VisualEditor::tableAction(const QString &action) {
    if (action == "insert") {
        if (inTable()) return;
        auto [a, b] = selection();
        if (protectedSelection(a, b)) return;
        auto target = m_page.rangeFor(a, b);
        auto pre = target.start && m_page.source[target.start - 1] != '\n' ? "\n\n" : "";
        auto post = target.end < m_page.source.size() && m_page.source[target.end] != '\n' ? "\n\n" : "";
        const auto label = tr("Column");
        const auto content = pre + QString("| %1 1 | %1 2 |\n| --- | --- |\n|  |  |").arg(label) + post;
        const int at = target.start + qstrlen(pre) + 2;
        replace(target.start, target.end, content, at + label.size() + 2, at);
        return;
    }
    if (!inTable()) return;
    const int i = m_page.rowAt(cursor());
    const auto &g = m_page.groups[m_page.rows[i].group];
    const auto &src = m_page.source;
    const int row = (i - g.first) / g.columns;
    const int col = (i - g.first) % g.columns;
    if (action == "row" || action == "rowEnd") {
        auto end = g.end;
        if (action == "row") {
            end = src.indexOf('\n', m_page.rows[i].right);
            if (row == 0 && end >= 0) end = src.indexOf('\n', end + 1);
            if (end < 0) end = g.end;
        }
        const auto text = "\n|" + QString("  |").repeated(g.columns);
        replace(end, end, text, end + 3);
    } else if (action == "removeRow") {
        if (row == 0) return;
        const int start = src.lastIndexOf('\n', m_page.rows[i].left - 1);
        int end = src.indexOf('\n', m_page.rows[i].right);
        if (end < 0) end = g.end;
        if (start >= g.begin) replace(start, end, "", m_page.rows[i - g.columns].right);
    } else if (action == "column" || action == "removeColumn") {
        const bool remove = action == "removeColumn";
        if ((remove && g.columns < 2) || (!remove && g.columns >= 64)) return;
        auto lines = src.mid(g.begin, g.end - g.begin).split('\n');
        int target = 0, offset = g.begin;
        for (int j = 0; j < lines.size(); ++j) {
            auto &line = lines[j];
            QVector<int> separators;
            for (int k = 0; k < line.size(); ++k) {
                if (line[k] == '\\') ++k;
                else if (line[k] == '|') separators.append(k);
            }
            if (!line.trimmed().startsWith('|')) separators.prepend(-1);
            if (separators.size() == g.columns) separators.append(line.size());
            if (separators.size() != g.columns + 1) return;
            int from = separators[col], to = separators[col + 1];
            if (remove) {
                if (to == line.size()) line.remove(from, to - from);
                else line.remove(from + 1, to - from);
            } else {
                line.insert(to, j == 1 ? "| --- " : "|  ");
            }
            if (j == (row ? row + 1 : 0))
                target = offset + (remove ? qMax(0, from + 1) : to + 2);
            offset += line.size() + 1;
        }
        replace(g.begin, g.end, lines.join('\n'), target);
    } else if (action == "leave") {
        leaveGroup(g);
    }
}

void VisualEditor::copy(bool cut) {
    auto [a, b] = selection();
    if (a == b) return;
    const auto selection = m_page.rangeFor(a, b, true);
    const auto text = m_page.source.mid(selection.start, selection.length());
    QGuiApplication::clipboard()->setText(text);
    if (cut && !protectedSelection(a, b)) apply(m_page.edit(a, b, ""));
}

bool VisualEditor::saveClipboardImage() {
    const auto url = m_backend->fileUrl();
    if (!url.isLocalFile()) {
        m_backend->setStatus(tr("Save the note before pasting images."));
        return false;
    }
    const auto image = QGuiApplication::clipboard()->image();
    if (image.isNull()) return false;
    const QFileInfo file(url.toLocalFile());
    QDir dir = file.dir();
    const auto name = file.completeBaseName() + ".assets";
    if (!dir.mkpath(name) || !dir.cd(name)) return false;
    const auto filename = QUuid::createUuid().toString(QUuid::WithoutBraces) + ".png";
    QSaveFile dest(dir.filePath(filename));
    if (!dest.open(QIODevice::WriteOnly) || !image.save(&dest, "PNG") || !dest.commit()) {
        m_backend->setStatus(tr("Could not save the image."));
        return false;
    }
    const auto path = QString::fromLatin1(QUrl::toPercentEncoding(name)) + "/" + filename;
    auto [a, b] = selection();
    apply(m_page.edit(a, b, "![](" + path + ")"));
    return true;
}

void VisualEditor::paste() {
    const auto [a, b] = selection();
    if (protectedSelection(a, b)) return;
    const auto *clipboard = QGuiApplication::clipboard()->mimeData();
    if (!clipboard) return;
    if (clipboard->hasImage() && !clipboard->hasText()) {
        saveClipboardImage();
        return;
    }
    auto text = m_backend->clipboardText();
    text.replace("\r\n", "\n").replace('\r', '\n');
    if (text.isEmpty()) return;
    if (a != b && m_page.rows[m_page.rowAt(a)].kind != Page::Code) {
        const auto url = Backend::normalizedLinkUrl(text);
        if (!url.isEmpty()) {
            const auto range = m_page.rangeFor(a, b);
            auto label = m_page.source.mid(range.start, range.length());
            text = "[" + label + "](" + QString(url).replace("(", "\\(").replace(")", "\\)") + ")";
        }
    }
    apply(m_page.edit(a, b, text));
}

void VisualEditor::insertBlock(const QString &type) {
    const auto [a, b] = selection();
    if (protectedSelection(a, b) || inTable()) return;
    const auto &row = m_page.rows[m_page.rowAt(a)];
    const auto &src = m_page.source;
    if (type == "code") {
        const auto range = m_page.rangeFor(a, b, true);
        auto body = src.mid(range.start, range.length());
        QString ticks = "```";
        while (body.contains(ticks)) ticks += '`';
        QString pre = range.start && src[range.start - 1] != '\n' ? "\n\n" : "";
        QString post = range.end < src.size() && src[range.end] != '\n' ? "\n\n" : "";
        replace(range.start, range.end, pre + ticks + "\n" + body + "\n" + ticks + post,
                range.start + pre.size() + ticks.size() + 1 + body.size());
    } else if (row.group == -1 && row.kind != Page::Display && row.kind != Page::Picture) {
        const auto prefix = type == "quote" ? "> " : type == "task" ? "- [ ] " :
                            type == "h1" ? "# " : type == "h2" ? "## " : type == "h3" ? "### " : "";
        const auto next = src.mid(row.begin, row.left - row.begin) == prefix ? "" : prefix;
        replace(row.begin, row.left, next, row.begin + qstrlen(next) + a - row.from);
    }
}


void VisualEditor::startComposition(int i) {
    auto span = m_page.spans[i];
    m_target = {span.begin, span.end};
    m_initialSource = m_page.source;
    m_composition = span.kind == Page::Formula ? "formula" : span.kind == Page::Image ? "image" : "link";
    const auto &src = m_page.source;
    m_open = src.mid(span.begin, span.left - span.begin);
    m_close = src.mid(span.right, span.end - span.right);
    const bool block = m_page.rows[m_page.rowAt(span.from)].kind == Page::Display;
    QString label;
    if (span.kind == Page::Link) label = src.mid(span.left, span.right - span.left);
    if (span.kind == Page::Image) label = m_open.mid(2, m_open.size() - 4);
    emit composeRequested(m_composition, span.value, label, block);
}

void VisualEditor::compose(const QString &kind) {
    if (!m_active || m_page.rows.isEmpty()) return;
    auto [a, b] = selection();
    if (protectedSelection(a, b)) return;
    const auto &row = m_page.rows[m_page.rowAt(a)];
    if (row.kind == Page::Code) return;
    const auto token = kind == "formula" ? Page::Formula : kind == "link" ? Page::Link : Page::Image;
    for (int i = 0; i < m_page.spans.size(); ++i) {
        const auto &s = m_page.spans[i];
        if (s.kind == token && s.from <= a && b <= s.to) {
            startComposition(i);
            return;
        }
    }
    m_target = m_page.rangeFor(a, b);
    m_composition = kind;
    m_initialSource = m_page.source;
    m_open.clear();
    m_close.clear();
    const auto selected = m_initialSource.mid(m_target.start, m_target.length());
    const bool block = kind == "formula" && row.kind == Page::Paragraph &&
                       ((a == row.from && b == row.to) || selected.contains('\n'));
    const QString value = kind == "formula" ? selected == "$$" ? "" : selected :
                          kind == "link" ? m_backend->clipboardUrl() : "";
    emit composeRequested(kind, value, kind == "formula" ? QString() : selected, block);
}

void VisualEditor::acceptComposition(const QString &value, const QString &title, bool block) {
    if (m_composition.isEmpty() || m_backend->documentText() != m_initialSource || value.isEmpty())
        return;
    QString replacement;
    if (m_composition == "formula") {
        bool wasBlock = m_open.startsWith("$$") || m_open.startsWith("\\[");
        if (!m_open.isEmpty() && block == wasBlock) {
            replacement = m_open + value + m_close;
        } else if (block) {
            const bool pre = m_target.start && m_initialSource[m_target.start - 1] != '\n';
            const bool post = m_target.end < m_initialSource.size() && m_initialSource[m_target.end] != '\n';
            replacement = (pre ? "\n\n$$\n" : "$$\n") + value + (post ? "\n$$\n\n" : "\n$$");
        } else {
            replacement = "$" + QString(value).replace('\n', ' ') + "$";
        }
    } else {
        QString href = value.trimmed();
        const bool image = m_composition == "image";
        if (image && QFileInfo(href).isAbsolute() && m_backend->fileUrl().isLocalFile())
            href = QFileInfo(m_backend->fileUrl().toLocalFile()).dir().relativeFilePath(href);
        href.replace("(", "\\(").replace(")", "\\)");
        QString label = title.isEmpty() && !image ? value : title;
        label.replace(']', "\\]");
        replacement = (image ? "![" : "[") + label + "](" + href + ")";
    }
    m_composition.clear();
    m_initialSource.clear();
    replace(m_target.start, m_target.end, replacement);
}

QString VisualEditor::preview(QQuickItem *item, const QString &tex, bool display) {
    if (!item) return {};
    if (!m_preview || m_preview->parentItem() != item) m_preview = new FormulaView(item);
    auto image = m_assets.equation(tex, display, style().ink, style().em(), qMax(32, qFloor(item->width())));
    m_preview->setImage(image);
    return tex.isEmpty() ? QString() : image.error;
}
