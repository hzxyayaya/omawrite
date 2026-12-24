#pragma once

#include <QCache>
#include <QColor>
#include <QImage>
#include <QJSValue>
#include <QSizeF>
#include <QUrl>
#include <memory>

class QJSEngine;

// Scaled pixel data for QTextDocument; width/height are logical pixels.
struct Illustration {
    QImage pixels;
    QSizeF size;
    QString error;
    QString name;
    explicit operator bool() const { return !pixels.isNull(); }
};

class VisualAssets {
public:
    VisualAssets();
    ~VisualAssets();
    Illustration equation(const QString &input, bool display, const QColor &ink, int px, int width);
    Illustration picture(const QString &href, const QUrl &file, int width);
    void clear();

private:
    std::unique_ptr<QJSEngine> m_engine;
    QJSValue m_typeset;
    QCache<QString, Illustration> m_cache{48 * 1024};
    Illustration store(const QString &name, Illustration image);
};
