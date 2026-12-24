#include "visualdocument.h"
#include "visualeditor.h"
#include "backend.h"
#include "translator.h"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QQuickTextDocument>
#include <QSettings>
#include <QTemporaryDir>
#include <QInputMethodEvent>

#include <QApplication>
#include <QFile>
#include <QStandardPaths>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextTable>

#include <QClipboard>

namespace {
struct Session {
    QTemporaryDir folder;
    Translator translator;
    Backend backend;
    VisualEditor editor{&backend};
    QQmlApplicationEngine engine;
    QQuickWindow *win = nullptr;
    QQuickItem *view = nullptr, *raw = nullptr, *scroll = nullptr;
    const VisualDocument &page = editor.page();

    bool load(const QString &text) {
        qApp->installTranslator(&translator);
        const auto file = folder.filePath("test.md");
        QFile f(file);
        if (!f.open(QIODevice::WriteOnly)) return false;
        f.write(text.toUtf8());
        f.close();
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("visualEditor", &editor);
        engine.load(QUrl("qrc:/Main.qml"));
        if (engine.rootObjects().isEmpty()) return false;
        win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        if (!win) return false;
        win->resize(950, 850);
        view = win->findChild<QQuickItem *>("visualText");
        raw = win->findChild<QQuickItem *>("sourceEditor");
        scroll = win->findChild<QQuickItem *>("editorScroll");
        if (!view || !scroll || !raw) return false;
        backend.open(QUrl::fromLocalFile(file));
        const auto ready = QTest::qWaitFor([&] {
            return view->hasActiveFocus() && page.source == text && !page.rows.isEmpty();
        }, 1500);
        QTest::qWait(80);
        return ready;
    }
    ~Session() { backend.discardRecovery(); }
    void key(Qt::Key k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QTest::keyClick(win, k, mods);
    }
    void at(int position) { view->setProperty("cursorPosition", position); }
    int at() const { return view->property("cursorPosition").toInt(); }
    void select(int begin, int end) {
        QMetaObject::invokeMethod(view, "select", Q_ARG(int, begin), Q_ARG(int, end));
    }
    QPoint point(int position) {
        QRectF box;
        QMetaObject::invokeMethod(view, "positionToRectangle", Q_RETURN_ARG(QRectF, box),
                                  Q_ARG(int, position));
        return view->mapToScene(box.center()).toPoint();
    }
    void click(QPoint p) { QTest::mouseClick(win, Qt::LeftButton, {}, p); }
    void input(const QString &text) {
        QInputMethodEvent event;
        event.setCommitString(text);
        QCoreApplication::sendEvent(view, &event);
    }
    void paste(const QString &text) {
        QGuiApplication::clipboard()->setText(text);
        key(Qt::Key_V, Qt::ControlModifier);
    }
};
} // namespace


class VisualTests : public QObject {
    Q_OBJECT

    QTemporaryDir settings;
    VisualAssets assets;
    VisualDocument page{assets};
    QTextDocument doc;

    void build(const QString &input) {
        QFont font("monospace");
        font.setPixelSize(20);
        page.build(input, &doc, VisualStyle::fromTheme(font, 700, QColor("#d3c6aa"),
                   QColor("#2d353b"), QColor("#343f44"), QColor("#7fbbb3")), {});
        QCOMPARE(page.source, input);
        QCOMPARE(page.rendered.size(), doc.characterCount() - 1);
        for (auto &r : page.rows) {
            QVERIFY(r.from <= r.to);
            QVERIFY(r.begin <= r.left && r.left <= r.right && r.right <= r.end);
            for (int i = r.from; i <= r.to; ++i) {
                auto offset = page.toSource(i);
                QVERIFY(offset >= 0 && offset <= input.size());
                QCOMPARE(page.toVisual(offset), i);
            }
        }
    }

    QString changed(int from, int to, const QString &text) {
        const auto edit = page.edit(from, to, text);
        return QString(page.source).replace(edit.start, edit.end - edit.start, edit.replacement);
    }

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        QQuickStyle::setStyle("Material");
    }

    void prose() {
        build("# 中文\n\n**粗体**、*斜体*、***重要***、~~删除~~、==标记==、<u>下划线</u>、H<sub>2</sub>O、<sup>3</sup>。"
              "\n\n> [示例](https://example.org) 和 ``a`b``\n> > \\*星号\\*");
        QCOMPARE(page.rendered, "中文\n粗体、斜体、重要、删除、标记、下划线、H2O、3。\n示例 和 a`b\n*星号*");
        QCOMPARE(page.rows.last().depth, 2);
        QCOMPARE(changed(3, 5, "测试"), QString(page.source).replace("粗体", "测试"));
        QCOMPARE(changed(3, 5, ""), QString(page.source).remove("**粗体**"));
        QCOMPARE(changed(5, 5, "!"), QString(page.source).replace("**粗体**", "**粗体**!"));
        int at = page.rendered.indexOf("示例");
        QCOMPARE(changed(at, at + 2, "链接"), QString(page.source).replace("示例", "链接"));
    }

    void literalCode() {
        build("a\n\n```text\n  **嗯**\n  ![图](url)\n  $x$\n```\n\nb");
        QCOMPARE(page.rendered, "a\n  **嗯**\n  ![图](url)\n  $x$\nb");
        QCOMPARE(changed(4, 10, "hello"), QString(page.source).replace("**嗯**\n", "hello"));
        QCOMPARE(page.groups.size(), 1);
        build("~~~python\nif True:\n    print(\"hello\")\n~~~");
        QCOMPARE(page.rendered, "if True:\n    print(\"hello\")");
        QCOMPARE(changed(0, 0, ">"), QString(page.source).replace("\nif", "\n>if"));
    }

    void math() {
        build("公式 $x^2$ 和 \\(y_1\\)，`$foo$`\n\n$$\n\\frac{1}{2} + \\sqrt{x}\n$$\n\n尾");
        QCOMPARE(page.rendered, QStringLiteral("公式 \ufffc 和 \ufffc，$foo$\n\ufffc\n尾"));
        QCOMPARE(changed(3, 4, "一"), QString(page.source).replace("$x^2$", "一"));
        QVERIFY(assets.equation("\\begin{cases}\\text{精读}&x>0\\\\0&x\\le0\\end{cases}",
                                true, Qt::black, 20, 500));
        QVERIFY(!assets.equation("\\frac{a", true, Qt::black, 20, 500));
    }

    void table() {
        build("顶部\n\n| 条目 | 数量 |\n|:---|---:|\n| A\\|B | **42** |\n| 词 |  |\n\n底部");
        QCOMPARE(page.groups.size(), 1);
        QCOMPARE(page.groups.first().columns, 2);
        QCOMPARE(page.rows.size(), 8);
        auto r = page.rows[4];
        QCOMPARE(page.rendered.mid(r.from, r.to - r.from), "42");
        QCOMPARE(changed(r.from, r.to, "99"), QString(page.source).replace("42", "99"));
        QCOMPARE(changed(r.to, r.to, "|"), QString(page.source).replace("42**", "42**\\|"));
        QCOMPARE(changed(page.rows[6].from, page.rows[6].from, "测试"),
                 QString(page.source).replace("词 |  |", "词 | 测试 |"));
        build("| H | A |\n| --- | --- |\n| X | Y |");
        QCOMPARE(page.rows.size(), 4);
        QCOMPARE(changed(page.rows[3].from, page.rows[3].to, "Z"),
                 QString(page.source).replace("Y", "Z"));
    }

    void consecutiveInput() {
        build("- [x] 写字\n\n**abc** 以及 [链接](https://example.org)\n\n结束");
        for (auto c : QString("汉字test")) {
            int at = page.rendered.indexOf("bc");
            auto e = page.edit(at, at, QString(c));
            QVERIFY(page.advance(at, at, QString(c), e));
            QCOMPARE(page.toVisual(e.caret), at + 1);
        }
        QCOMPARE(page.source, "- [x] 写字\n\n**a汉字testbc** 以及 [链接](https://example.org)\n\n结束");
        QCOMPARE(changed(page.rendered.size()-2, page.rendered.size(), "完"),
                 QString(page.source).replace("结束", "完"));
    }


    void sourceShowsEveryMarker() {
        Session ui;
        QVERIFY(ui.load("**bold** and [link](https://example.org)\n\nend"));
        ui.at(ui.page.rendered.size());
        ui.key(Qt::Key_Slash, Qt::ControlModifier);
        QVERIFY(ui.raw->isVisible());
        auto *quick = ui.raw->property("textDocument").value<QQuickTextDocument *>();
        QVERIFY(quick);
        auto *doc = quick->textDocument();
        const auto formats = doc->firstBlock().layout()->formats();
        QVERIFY(!formats.isEmpty());
        for (const auto &f : formats)
            QVERIFY(f.format.fontPointSize() != 1.0);
        QInputMethodEvent event;
        event.setCommitString("正文");
        QCoreApplication::sendEvent(ui.raw, &event);
        ui.key(Qt::Key_Slash, Qt::ControlModifier);
        QCOMPARE(ui.page.rendered, "bold and link\nend正文");
        QCOMPARE(ui.page.source, "**bold** and [link](https://example.org)\n\nend正文");
    }

    void typingStyle() {
        Session ui;
        QVERIFY(ui.load(""));
        ui.key(Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(ui.page.source, "");
        ui.input("中文");
        ui.input("连续");
        QTest::qWait(75);
        ui.input("输入");
        QTest::qWait(75);
        QCOMPARE(ui.page.source, "**中文连续输入**");
        QCOMPARE(ui.page.rendered, "中文连续输入");
        ui.key(Qt::Key_B, Qt::ControlModifier);
        ui.input("正文");
        QCOMPARE(ui.page.source, "**中文连续输入**正文");
        ui.key(Qt::Key_I, Qt::ControlModifier);
        ui.input("italics");
        QTest::qWait(60);
        QCOMPARE(ui.page.source, "**中文连续输入**正文*italics*");
        ui.at(0);
        ui.input("前面");
        QCOMPARE(ui.page.source, "前面**中文连续输入**正文*italics*");
    }


    void markdownEdges() {
        build("a\n\n---\n\nend");
        auto row = page.rows[1];
        QCOMPARE(changed(row.from, row.from, "x"), "a\n\n---x\n\nend");
        build("$$x^2$$");
        QCOMPARE(changed(0, 0, "A"), "A\n\n$$x^2$$");
        QCOMPARE(changed(1, 1, "B"), "$$x^2$$\n\nB");
        build("\\[x^2\\]");
        QCOMPARE(page.rows.first().kind, VisualDocument::Display);
        QCOMPARE(page.rendered, QString(QChar::ObjectReplacementCharacter));
        build("one<br>two <br/>three");
        QCOMPARE(page.rendered, QStringLiteral("one\u2028two \u2028three"));
        QCOMPARE(changed(3, 4, ""), "onetwo <br/>three");
        build("a **word** and *text*");
        QCOMPARE(changed(4, 9, "1"), "a **wo**1d *text*");
        build("abc **word** xyz");
        QCOMPARE(changed(1, 6, "Q"), "aQ**rd** xyz");
        build("a\n\n```cpp\n```\n\nb");
        QCOMPARE(changed(page.rows[1].from, page.rows[1].from, "hi"), "a\n\n```cpp\nhi\n```\n\nb");
        build("# 标题\n\n- [x] done\n\n!! <kbd>A</kbd> \\*b\\* $x$");
        QCOMPARE(changed(0, page.rendered.size(), "新"), "新");
    }

    void liveMarkdown() {
        Session ui;
        QVERIFY(ui.load("start\n\n"));
        ui.at(ui.page.rendered.size());
        ui.input("**bold** and `code` and $x^2$");
        QTRY_COMPARE_WITH_TIMEOUT(ui.page.rendered, QStringLiteral("start\nbold and code and \ufffc"), 800);
        ui.key(Qt::Key_Return);
        ui.input("```python");
        ui.key(Qt::Key_Return);
        ui.input("print(1)");
        ui.key(Qt::Key_Return);
        ui.input("print(2)");
        ui.key(Qt::Key_Return, Qt::ControlModifier);
        ui.input("尾注");
        QTRY_VERIFY_WITH_TIMEOUT(ui.page.source.endsWith("```python\nprint(1)\nprint(2)\n```\n\n尾注"), 500);
        auto old = ui.page.source;
        ui.key(Qt::Key_A, Qt::ControlModifier);
        ui.key(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), old);
        ui.key(Qt::Key_Delete);
        QCOMPARE(ui.page.source, "");
        ui.key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(ui.page.source, old);
        ui.key(Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(ui.page.source, "");
    }

    void clipboardImage() {
        Session ui;
        QVERIFY(ui.load("图\n\n"));
        ui.at(ui.page.rendered.size());
        QImage image(250, 50, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        QGuiApplication::clipboard()->setImage(image);
        ui.key(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(ui.page.rendered, QStringLiteral("图\n\ufffc"));
        QCOMPARE(ui.page.spans.size(), 1);
        const auto path = ui.folder.filePath(ui.page.spans.first().value);
        QVERIFY(QFileInfo::exists(path));
        QCOMPARE(QImage(path).size(), image.size());
        ui.key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(ui.page.source, "图\n\n");
        QVERIFY(QFileInfo::exists(path));
    }

    void tableFromScratch() {
        Session ui;
        QVERIFY(ui.load(""));
        ui.key(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(ui.editor.inTable());
        ui.input("标题");
        ui.key(Qt::Key_Tab);
        ui.input("单位");
        ui.key(Qt::Key_Tab);
        ui.input("A|B");
        ui.key(Qt::Key_Tab);
        ui.input("个");
        ui.key(Qt::Key_Return, Qt::ControlModifier);
        ui.input("结束");
        QCOMPARE(ui.page.source, "| 标题 | 单位 |\n| --- | --- |\n| A\\|B | 个 |\n\n结束");
        auto text = ui.page.source;
        ui.key(Qt::Key_A, Qt::ControlModifier);
        ui.key(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), text);
        ui.key(Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(ui.page.source, "");
        ui.key(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(ui.page.source, text);
    }

    void longDocument() {
        const int size = qEnvironmentVariableIntValue("WRITE_BENCH");
        const auto text = QString("一行中文 **格式** with [a link](https://example.org) and `xyz`.\n\n")
                          .repeated(size > 0 ? size : 128);
        Session ui;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(ui.load(text));
        if (size) qInfo() << "Load" << text.size() << "UTF-16 units in" << timer.restart() << "ms";
        ui.at(ui.page.rendered.size());
        for (int i = 0; i < 20; ++i) {
            ui.input("输入");
            qApp->processEvents();
        }
        if (size) qInfo() << "20 commits" << timer.restart() << "ms";
        ui.input("**a**");
        QTest::qWait(40);
        if (size) qInfo() << "Reformat (incl. 40ms)" << timer.elapsed() << "ms";
        QVERIFY(ui.page.rendered.endsWith("输入a"));
    }


    void isolatedInlineSource() {
        Session ui;
        QVERIFY(ui.load("$q$ and $d$ and $s$ and $1$\n\n**bold** *italic* ~~gone~~\n\n`Inbox` and `paper`"));
        auto clickText = [&](QString text) {
            int pos = ui.page.rendered.indexOf(text);
            QVERIFY(pos >= 0);
            ui.click(ui.point(pos + 2));
        };
        int q = ui.page.rendered.indexOf(QChar::ObjectReplacementCharacter);
        ui.click((ui.point(q)+ui.point(q+1))/2);
        QVERIFY(ui.page.rendered.startsWith("$q$ and "));
        QCOMPARE(ui.page.rendered.count(QChar::ObjectReplacementCharacter), 3);
        ui.input("2");
        clickText("and");
        QCOMPARE(ui.page.rendered.count(QChar::ObjectReplacementCharacter), 4);
        clickText("bold");
        QVERIFY(ui.page.rendered.contains("**bold** italic gone"));
        clickText("italic");
        QVERIFY(ui.page.rendered.contains("bold *italic* gone"));
        clickText("Inbox");
        QVERIFY(ui.page.rendered.endsWith("`Inbox` and paper"));
        clickText("paper");
        QVERIFY(ui.page.rendered.endsWith("Inbox and `paper`"));
        QVERIFY(ui.page.source.startsWith("$q2$ and $d$"));
    }

    void localSource() {
        Session ui;
        QVERIFY(ui.load("**bold** and $x$\n\n```py\nabc\n```\n\n$$\nx+1\n$$\n\nend"));
        ui.click(ui.point(2));
        QVERIFY(ui.page.rendered.startsWith("**bold**"));
        ui.click(ui.point(ui.page.rendered.indexOf("abc")+1));
        QVERIFY(ui.page.rendered.contains("```py"));
        QVERIFY(ui.page.rendered.startsWith("bold"));
        ui.input("Z");
        ui.key(Qt::Key_Escape);
        QVERIFY(ui.page.source.contains("aZbc"));
        QVERIFY(!ui.page.rendered.contains("```"));
        int pos = ui.page.rendered.lastIndexOf(QChar::ObjectReplacementCharacter);
        ui.click((ui.point(pos)+ui.point(pos+1))/2);
        QVERIFY(ui.page.rendered.contains("$$\nx+1\n$$"));
        ui.input("2");
        ui.key(Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(ui.page.source.contains("x+12"));
        QVERIFY(!ui.page.rendered.contains("$$"));
        int inlinePos = ui.page.rendered.indexOf(QChar::ObjectReplacementCharacter);
        ui.click((ui.point(inlinePos)+ui.point(inlinePos+1))/2);
        QVERIFY(ui.page.rendered.contains("$x$"));
        ui.input("y");
        ui.click(ui.point(ui.page.rendered.indexOf("end")+1));
        QVERIFY(ui.page.source.contains("$xy$"));
        QVERIFY(!ui.page.rendered.contains("$xy$"));
        ui.at(1);
        ui.key(Qt::Key_Right);
        QVERIFY(ui.page.rendered.startsWith("**bold**"));
    }

    void nativeMouse() {
        Session ui;
        QVERIFY(ui.load("# Example\n\n- [ ] task\n\n$x^2$ and text\n\n$$\n\\frac{1}{2}\n$$\n\nfin"));
        QTest::qWait(80);
        const auto place = ui.point(ui.page.rendered.indexOf("task"));
        ui.click(place - QPoint(19, 0));
        QTRY_VERIFY_WITH_TIMEOUT(ui.page.source.contains("- [x] task"), 500);
        ui.click(place - QPoint(19, 0));
        QTRY_VERIFY_WITH_TIMEOUT(ui.page.source.contains("- [ ] task"), 500);
        auto *dialog = ui.win->findChild<QObject *>("compositionDialog");
        auto *source = ui.win->findChild<QObject *>("compositionSource");
        QVERIFY(dialog && source);
        const auto eq = ui.page.rendered.indexOf(QChar::ObjectReplacementCharacter);
        QTest::mouseClick(ui.win, Qt::LeftButton, Qt::ControlModifier, (ui.point(eq) + ui.point(eq + 1)) / 2);
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 800);
        QCOMPARE(source->property("text").toString(), "x^2");
        source->setProperty("text", "x^3");
        ui.key(Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool(), 700);
        QVERIFY(ui.page.source.contains("$x^3$"));
        const auto second = ui.page.rendered.lastIndexOf(QChar::ObjectReplacementCharacter);
        QTest::mouseClick(ui.win, Qt::LeftButton, Qt::ControlModifier, (ui.point(second) + ui.point(second + 1)) / 2);
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 700);
        QCOMPARE(source->property("text").toString(), "\\frac{1}{2}");
        source->setProperty("text", "\\frac{2}{3}");
        ui.key(Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool(), 700);
        QVERIFY(ui.page.source.contains("$$\n\\frac{2}{3}\n$$"));
        QVERIFY(ui.view->hasActiveFocus());
        ui.key(Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(ui.page.source.contains("$$\n\\frac{1}{2}\n$$"));
    }

    void typingAndComposition() {
        Session ui;
        QVERIFY(ui.load(""));
        ui.key(Qt::Key_NumberSign);
        ui.key(Qt::Key_Space);
        ui.input("新标题");
        QTRY_COMPARE_WITH_TIMEOUT(ui.page.rendered, "新标题", 500);
        QCOMPARE(ui.page.source, "# 新标题");
        QCOMPARE(ui.at(), 3);
        ui.key(Qt::Key_Return);
        ui.input("测试");
        QCOMPARE(ui.page.source, "# 新标题\n\n测试");
        QInputMethodEvent preedit("pinyin", {});
        QCoreApplication::sendEvent(ui.view, &preedit);
        QTest::qWait(80);
        QCOMPARE(ui.page.source, "# 新标题\n\n测试");
        ui.input("拼音");
        QCOMPARE(ui.page.source, "# 新标题\n\n测试拼音");
        ui.key(Qt::Key_Backspace);
        ui.key(Qt::Key_Backspace);
        QCOMPARE(ui.page.source, "# 新标题\n\n测试");
        ui.select(4, 6);
        ui.key(Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(ui.page.source, "# 新标题\n\n**测试**");
        QCOMPARE(ui.page.rendered, "新标题\n测试");
        ui.key(Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(ui.page.source, "# 新标题\n\n测试");
        ui.at(6);
        ui.key(Qt::Key_Return);
        ui.paste("- [x] 第一项");
        ui.key(Qt::Key_Return);
        ui.input("第二项");
        QCOMPARE(ui.page.source, "# 新标题\n\n测试\n\n- [x] 第一项\n- [ ] 第二项");
        ui.key(Qt::Key_Return);
        ui.key(Qt::Key_Return);
        ui.input("正文");
        QCOMPARE(ui.page.source, "# 新标题\n\n测试\n\n- [x] 第一项\n- [ ] 第二项\n正文");
        QCOMPARE(ui.backend.documentText(), ui.page.source);
    }

    void tableEditing() {
        Session ui;
        const auto original = QStringLiteral("title\n\n| name | score |\n| ---- | ----: |\n| 例子 | **80%** |\n\nend");
        QVERIFY(ui.load(original));
        QTest::qWait(40);
        ui.click(ui.point(ui.page.rendered.indexOf("80%") + 1));
        QVERIFY(ui.editor.inTable());
        ui.key(Qt::Key_Backspace);
        ui.key(Qt::Key_9);
        QCOMPARE(ui.page.source, QString(original).replace("80%", "90%"));
        ui.key(Qt::Key_Tab);
        ui.input("第二行");
        ui.key(Qt::Key_Tab);
        ui.input("10%");
        QCOMPARE(ui.page.source, QString(original).replace("80%", "90%").replace("\n\nend", "\n| 第二行 | 10% |\n\nend"));
        ui.editor.tableAction("column");
        QCOMPARE(ui.page.groups.first().columns, 3);
        ui.input("abc");
        QVERIFY(ui.page.source.contains("| 10% | abc |"));
        ui.editor.tableAction("removeColumn");
        QCOMPARE(ui.page.groups.first().columns, 2);
        QVERIFY(!ui.page.source.contains("abc"));
        ui.at(ui.page.rendered.indexOf("第二行"));
        ui.editor.tableAction("removeRow");
        QCOMPARE(ui.page.source, QString(original).replace("80%", "90%"));
        ui.key(Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(!ui.editor.inTable());
        ui.input("after ");
        QVERIFY(ui.page.source.endsWith("after end"));
    }

    void scrollStaysPut() {
        Session ui;
        QVERIFY(ui.load(QString("para **bold**\n\n").repeated(120) + "end"));
        ui.at(ui.page.rendered.size());
        QTest::qWait(100);
        auto y = ui.scroll->property("contentY").toReal();
        QVERIFY(y > 500);
        ui.key(Qt::Key_Space);
        ui.input("中");
        QTest::qWait(100);
        QVERIFY(ui.page.source.endsWith("end 中"));
        QVERIFY(qAbs(ui.scroll->property("contentY").toReal() - y) < 100);
        ui.key(Qt::Key_Slash, Qt::ControlModifier);
        ui.key(Qt::Key_Slash, Qt::ControlModifier);
        QTest::qWait(80);
        QVERIFY(qAbs(ui.scroll->property("contentY").toReal() - y) < 100);
        QCOMPARE(ui.at(), ui.page.rendered.size());
        ui.key(Qt::Key_Z, Qt::ControlModifier);
        QTest::qWait(80);
        QVERIFY(ui.at() >= ui.page.rendered.size() - 2);
        QVERIFY(qAbs(ui.scroll->property("contentY").toReal() - y) < 100);
    }

    void editorSession() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const auto sample = qEnvironmentVariable("WRITE_SAMPLE");
        const auto file = temporary.filePath(sample.isEmpty() ? "test.md" : QFileInfo(sample).fileName());
        const auto screenshot = qEnvironmentVariable("WRITE_CAPTURE");
        if (sample.isEmpty()) {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QStringLiteral("# Title\n\n中文 **abc**\n\n- [ ] task\n\n"
                                   "| A | B |\n|---|---:|\n| 文 | **42** |\n\n"
                                   "$$\n\\frac{1}{2}\n$$\n\nend").toUtf8());
        } else {
            QVERIFY(QFile::copy(sample, file));
            const auto dir = QFileInfo(sample).dir();
            for (const auto &image : dir.entryList({"*.svg", "*.png"}, QDir::Files)) {
                QVERIFY(QFile::copy(dir.filePath(image), temporary.filePath(image)));
            }
        }
        Translator translator;
        qApp->installTranslator(&translator);
        Backend backend;
        VisualEditor editor(&backend);
        if (qEnvironmentVariableIsSet("WRITE_FONT"))
            backend.setEditorFont(qEnvironmentVariable("WRITE_FONT"));
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("visualEditor", &editor);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(win);
        auto *view = win->findChild<QQuickItem *>("visualText");
        auto *raw = win->findChild<QQuickItem *>("sourceEditor");
        auto *flick = win->findChild<QQuickItem *>("editorScroll");
        QVERIFY(view && raw && flick);
        const int width = qEnvironmentVariableIntValue("WRITE_WIDTH");
        const int requestedHeight = qEnvironmentVariableIntValue("WRITE_HEIGHT");
        win->resize(width > 0 ? width : 950, requestedHeight > 0 ? requestedHeight : 880);
        backend.open(QUrl::fromLocalFile(file));
        QTRY_COMPARE(editor.page().source, backend.documentText());
        QTest::qWait(100);
        QVERIFY(view->isVisible() && !raw->isVisible());
        QVERIFY(view->hasActiveFocus());
        QVERIFY(!backend.modified());
        if (!screenshot.isEmpty()) {
            qInfo() << "QML layout:" << view->size() << "Flick" << flick->size()
                    << editor.page().style.font;
            int section = 0;
            for (auto &row : editor.page().rows) {
                if (row.kind != VisualDocument::Heading || row.depth > 2) continue;
                QRectF box;
                QMetaObject::invokeMethod(view, "positionToRectangle", Q_RETURN_ARG(QRectF, box),
                                          Q_ARG(int, row.from));
                flick->setProperty("contentY", qMax(0., box.y()));
                QTest::qWait(40);
                QVERIFY(win->grabWindow().save(screenshot + "section-" + QString::number(section++) + ".png"));
                if (section >= 24) break;
            }
            qreal height = flick->height();
            for (int i = 0; i * (height - 120) < view->height() && i < 32; ++i) {
                flick->setProperty("contentY", i * (height - 120));
                QTest::qWait(40);
                QVERIFY(win->grabWindow().save(screenshot + QString::number(i) + ".png"));
            }
        }
        if (!sample.isEmpty()) return;
        auto start = backend.documentText();
        auto pos = editor.page().rendered.indexOf("abc") + 1;
        view->setProperty("cursorPosition", pos);
        QInputMethodEvent event;
        event.setCommitString("输入");
        QCoreApplication::sendEvent(view, &event);
        QTRY_COMPARE(backend.documentText(), QString(start).replace("abc","a输入bc"));
        QVERIFY(backend.modified());
        QTest::keyClick(win, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(backend.documentText(), start);
        QTest::keyClick(win, Qt::Key_Slash, Qt::ControlModifier);
        QTRY_VERIFY(raw->isVisible() && !view->isVisible());
        QTest::keyClick(win, Qt::Key_Slash, Qt::ControlModifier);
        QTRY_VERIFY(view->isVisible() && !raw->isVisible());
        QCOMPARE(backend.documentText(), start);
        view->setProperty("cursorPosition", editor.page().rendered.indexOf("42"));
        QTest::keyClick(win, Qt::Key_9);
        QTRY_COMPARE(backend.documentText(), QString(start).replace("42","942"));
        QTest::keyClick(win, Qt::Key_Tab);
        QTRY_VERIFY(backend.documentText().contains("|  |  |"));
        QTest::keyClick(win, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!backend.modified());
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), backend.documentText().toUtf8());
    }

};

QTEST_MAIN(VisualTests)
#include "visual_tests.moc"
