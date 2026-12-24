#include "visualassets.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QJSEngine>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>

namespace {

QString assetKey(const QString &id) {
    return "write-asset:/" + QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex();
}

Illustration missing(const QString &reason) {
    return {{}, {}, reason, {}};
}

} // namespace

VisualAssets::VisualAssets() = default;
VisualAssets::~VisualAssets() = default;

void VisualAssets::clear() {
    m_cache.clear();
}

Illustration VisualAssets::store(const QString &key, Illustration image) {
    image.name = key;
    m_cache.insert(key, new Illustration(image), 1 + image.pixels.sizeInBytes() / 1024);
    return image;
}

Illustration VisualAssets::equation(const QString &input, bool display, const QColor &ink,
                                    int px, int width) {
    if (input.isEmpty() || input.size() > 8192 || width <= 0)
        return missing("Empty or oversized formula");
    const auto key = assetKey(QStringLiteral("math:%1:%2:%3:%4:").arg(display).arg(ink.name())
                              .arg(px).arg(width) + input);
    if (auto *cached = m_cache.object(key))
        return *cached;

    if (!m_engine) {
        QFile file(":/math/math.js");
        if (!file.open(QIODevice::ReadOnly))
            return missing(file.errorString());
        m_engine = std::make_unique<QJSEngine>();
        m_typeset = m_engine->evaluate("var globalThis=this;\n" + QString::fromUtf8(file.readAll())
                                       + "\nrenderer.typeset", "math.js");
    }
    if (!m_typeset.isCallable())
        return missing("Formula engine unavailable");

    // User text is a value, never JavaScript. No HTML, external resource loader,
    // command execution or JavaScript bindings to the application are installed.
    const QJSValue result = m_typeset.call({input, display});
    if (result.isError())
        return store(key, missing(result.toString().left(200)));
    const auto svg = result.toString().replace("currentColor", ink.name()).toUtf8();
    if (svg.size() > 4 * 1024 * 1024)
        return store(key, missing("Formula too large"));
    QSvgRenderer renderer(svg);
    if (!renderer.isValid() || renderer.viewBoxF().isEmpty())
        return store(key, missing("Invalid formula"));
    // MathJax uses 1000 units per em, independent of display scale.
    auto size = renderer.viewBoxF().size() * (px * (display ? 1.25 : 1.04) / 1000.);
    if (size.width() > width || size.height() > 1200)
        size.scale(width, 1200, Qt::KeepAspectRatio);
    if (size.width() < 0.5 || size.height() < 0.5)
        return store(key, missing("Empty formula"));
    size += QSizeF(4, 4);
    QImage image(qCeil(size.width() * 2), qCeil(size.height() * 2),
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    renderer.render(&p, QRectF(image.rect()).adjusted(4, 4, -4, -4));
    p.end();
    return store(key, {image, size, {}, key});
}

Illustration VisualAssets::picture(const QString &href, const QUrl &file, int width) {
    // Never contact a server just because a document contains a link.
    const QUrl url(href);
    if (!url.scheme().isEmpty() && !url.isLocalFile())
        return missing("Only local images are displayed");
    const QString relative = url.isLocalFile() ? url.toLocalFile() :
                             QUrl::fromPercentEncoding(href.toUtf8());
    const QDir folder = file.isLocalFile() ? QFileInfo(file.toLocalFile()).dir() : QDir::home();
    const QFileInfo info(folder, relative);
    if (!info.isFile() || !info.isReadable() || info.size() > 32 * 1024 * 1024)
        return missing("Missing or oversized image");
    const auto key = assetKey("picture:" + info.canonicalFilePath() + ":" +
                              QString::number(info.lastModified().toMSecsSinceEpoch()) + ":" +
                              QString::number(width));
    if (auto *cached = m_cache.object(key))
        return *cached;
    QImageReader reader(info.absoluteFilePath());
    reader.setAutoTransform(true);
    const auto format = reader.format().toLower();
    static const QList<QByteArray> allowed{"png", "jpeg", "jpg", "webp", "gif", "bmp", "svg", "avif"};
    const auto source = reader.size();
    if (!allowed.contains(format) || source.isEmpty() ||
            quint64(source.width()) * source.height() > 40000000 || width <= 0)
        return store(key, missing("Unsupported image"));
    if (format == "svg" || source.width() > width * 2 || source.height() > 1800)
        reader.setScaledSize(source.scaled(width * 2, 1800, Qt::KeepAspectRatio));
    const auto image = reader.read();
    if (image.isNull())
        return store(key, missing(reader.errorString()));
    auto size = QSizeF(image.size());
    if (size.width() > width || size.height() > 900)
        size.scale(width, 900, Qt::KeepAspectRatio);
    return store(key, {image, size, {}, key});
}
