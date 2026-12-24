#pragma once

#include "visualdocument.h"

#include <QObject>
#include <QElapsedTimer>
#include <QPointer>
#include <QQuickItem>
#include <QTextDocument>
#include <QTimer>
#include <QVariantMap>

class Backend;
class VisualLayer;
class FormulaView;

class VisualEditor : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString typingMarker READ typingMarker NOTIFY typingMarkerChanged)
    Q_PROPERTY(bool building READ building NOTIFY buildingChanged)

public:
    explicit VisualEditor(Backend *backend, QObject *parent = nullptr);
    QString typingMarker() const { return m_marker; }
    bool building() const { return m_building; }
    const VisualDocument &page() const { return m_page; }

    Q_INVOKABLE void attach(QObject *raw, QObject *view, QQuickItem *item);
    Q_INVOKABLE void viewport(qreal top, qreal height);
    Q_INVOKABLE void layoutChanged();
    Q_INVOKABLE void inputSettled();
    Q_INVOKABLE void cursorMoved();
    Q_INVOKABLE void revealSyntax(int position = -1);
    Q_INVOKABLE void setActive(bool active);
    Q_INVOKABLE int toSource(int position) const;
    Q_INVOKABLE int toVisual(int offset) const;
    Q_INVOKABLE void selectSource(int anchor, int cursor);
    Q_INVOKABLE void undo(bool redo);
    Q_INVOKABLE void wrap(const QString &marker);
    Q_INVOKABLE bool key(int key, int modifiers);
    Q_INVOKABLE void tap(qreal x, qreal y, int modifiers);
    Q_INVOKABLE bool interactive(qreal x, qreal y) const;
    Q_INVOKABLE bool inTable() const;
    Q_INVOKABLE void tableAction(const QString &action);
    Q_INVOKABLE void compose(const QString &kind);
    Q_INVOKABLE void acceptComposition(const QString &value, const QString &title, bool block);
    Q_INVOKABLE QString preview(QQuickItem *item, const QString &tex, bool display);
    Q_INVOKABLE void copy(bool cut);
    Q_INVOKABLE void paste();
    Q_INVOKABLE void insertBlock(const QString &type);

signals:
    void buildingChanged();
    void typingMarkerChanged();
    void revealRequested();
    void composeRequested(QString kind, QString value, QString title, bool block);

private:
    using Edit = VisualDocument::Edit;
    using Range = VisualDocument::Range;
    using Row = VisualDocument::Row;
    using Group = VisualDocument::Group;

    bool composing() const;
    void stopTypingStyle();
    VisualStyle style() const;
    int cursor() const;
    int anchor() const;
    Range selection() const;
    void select(int anchor, int cursor);
    void rebuild(int sourceCursor = -1, int sourceAnchor = -1);
    void refresh();
    void schedule(int ms = 0);
    void changed(int from, int removed, int added);
    void replace(int start, int end, const QString &text, int caret = -1, int anchor = -1);
    void apply(const Edit &edit);
    bool protectedSelection(int from, int to) const;
    void toggleTask(int row);
    void enter(bool shift, bool ctrl);
    bool remove(bool backwards);
    bool indent(bool backwards);
    void moveCell(int step);
    void leaveGroup(const Group &group);
    void startComposition(int span);
    bool saveClipboardImage();

    Backend *m_backend;
    VisualAssets m_assets;
    VisualDocument m_page{m_assets};
    QPointer<QQuickItem> m_item;
    QPointer<QTextDocument> m_raw, m_view;
    QPointer<VisualLayer> m_layer;
    QPointer<FormulaView> m_preview;
    QTimer m_refresh, m_arrange;
    bool m_active = true, m_building = false, m_writing = false;
    bool m_reset = false, m_deferred = false;
    int m_pendingCaret = -1;
    QElapsedTimer m_lastInput;
    int m_lastRevision = -1, m_lastEnd = -1;
    QString m_marker;
    int m_markPosition = -1, m_markOffset = -1;
    QString m_composition, m_initialSource;
    Range m_target{0, 0};
    QString m_open, m_close;
};
