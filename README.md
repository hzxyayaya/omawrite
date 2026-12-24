# Write Visual

Write Visual 是基于 Omawrite 0.7.9 的 Qt 6 原生 Markdown 编辑器。打开文件即可编辑渲染后的正文，按 `Ctrl+/` 或点左下角的 `</>` 查看和编辑完整源码。

The default writing surface is an editable Qt Quick `TextEdit` backed by a `QTextDocument`. It follows Omarchy's font, scale and colors. A source map applies edits to the original Markdown ranges, so other markup and spacing survive a visual edit. Equations are typeset locally by [MathJax](src/math/README.md) in Qt's JavaScript engine and drawn with QtSvg. No WebView, external TeX installation or runtime network connection is needed.

## 试用和安装

在 Omarchy 上需要 `qt6-base`、`qt6-declarative`、`qt6-svg`、`cmake`、`gcc`、`make` 和桌面文件选择器。编译好的程序可以和发行版的 Write 同时安装。

```sh
git clone --branch write-visual https://github.com/hzxyayaya/omawrite.git
cd omawrite
bin/install-visual
omawrite-visual
```

The installer writes `~/.local/bin/omawrite-visual` and a **Write Visual** launcher under the user's XDG applications directory. It leaves the system package and default file associations alone. The first launch picks up the original writing font and zoom. Preferences and recovery files are separate.

## 编辑

点击行内公式、加粗、链接或行内代码时，只展开当前这一处标记。同一行的其他内容保留排版。独立公式和代码块按块展开，包含围栏及语言名。方向键移入也会展开。离开或按 `Esc`、`Ctrl+Enter` 恢复排版，已输入的修改会保留。表格继续按单元格编辑。

| 操作 | 用法 |
|---|---|
| 正文和标题 | 直接点文字修改。输入 `# ` 或 `## ` 开始标题 |
| 源码 | `Ctrl+/` 或 `Ctrl+Shift+R` 来回切换 |
| 加粗、斜体、删除线 | `Ctrl+B`、`Ctrl+I`、`Ctrl+Shift+X` |
| 链接 | `Ctrl+K` 修改文字和目标，按住 `Ctrl` 点击打开网络链接 |
| 公式 | 点击现有公式原位编辑，Ctrl + 点击打开预览弹窗，或按 `Ctrl+Shift+M` 新建。`Ctrl+Enter` 应用，`Esc` 取消 |
| 表格 | `Ctrl+Shift+T` 新建。`Tab` 和 `Shift+Tab` 换格，`Enter` 向下，`Shift+Enter` 格内换行 |
| 增删行列 | 在单元格内右键。`Ctrl+Enter` 移到表格之后 |
| 代码块 | 输入三个反引号和语言名再按回车，或按 `Ctrl+Shift+K`。`Ctrl+Enter` 离开 |
| 待办 | `Ctrl+Shift+L`，点复选框或按 `Ctrl+Enter` 切换完成状态 |
| 图片 | `Ctrl+Shift+I` 输入本地路径，也可以在保存过的笔记中粘贴剪贴板图片 |
| 快捷键 | `F1` |

The visual editor supports inline math with `$…$` and `\(…\)`, display math with `$$…$$` and `\[…\]`, task lists, nested quotes, local images, code fences, inline code, pipe tables and common inline formatting. Long code lines wrap visually without introducing newlines in the file. Pasted screenshots go into a sibling `<note>.assets` directory. Move this directory along with the note.

For unsupported TeX, remote images, irregular tables, edits spanning part of a table and adjacent text, or custom Markdown, use source mode. Printing and Copy as HTML use Omawrite's existing Markdown exporter, which has different math and image support. Named files keep the original automatic saving behavior. For experiments, edit a copy.

## Verification

```sh
cmake -S . -B build
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

The upstream tests exercise the original editor and storage backend. The visual suite checks native typing, Chinese composition events, mouse clicks, source preservation, tables, equations, undo, clipboard images, and viewport stability.

---

## Upstream Omawrite


A dead-simple Markdown writing app built with Qt Quick and C++ that automatically follows system dark/light mode.

<img width="2948" height="3227" alt="screenshot-2026-06-23_15-24-08" src="https://github.com/user-attachments/assets/4e930c0d-edda-4046-b444-a59eff523329" />
<img width="2948" height="3227" alt="screenshot-2026-06-23_15-23-23" src="https://github.com/user-attachments/assets/8ced7c26-961b-4ded-b263-84403001a951" />


### Upstream installation

Install via the Omarchy Package Repository via the `omawrite` package. It's installed by default in new installations of Omarchy (from Quattro forward).

### Upstream command line

`omawrite` opens an empty document and `omawrite FILE` opens a Markdown file.
`omawrite --help` answers in the terminal without opening a window.

### Original shortcuts

- `Ctrl+S` saves. Unsaved documents use the XDG desktop portal file picker.
- `Ctrl+Shift+S` saves as.
- `Ctrl+O` opens a Markdown file through the portal picker.
- `Ctrl+P` opens the system print dialog.
- `Ctrl+N` opens a new Omawrite window.
- `Ctrl+Z`, `Ctrl+Shift+Z`, and `Ctrl+Y` handle undo and redo.
- `Super+F` toggles fullscreen. Qt maps this key as `Meta+F`.
- `Ctrl+F` searches the document. Use `Enter` or `Ctrl+G` for the next match and `Shift+Enter` for the previous match.
- `Ctrl+H` opens find and replace.
- `Ctrl+B`, `Ctrl+I`, and `Ctrl+Shift+X` toggle bold, italic, and strikethrough Markdown. `Ctrl+K` inserts a link.
- `Ctrl+=` and `Ctrl+-` change the text size, `Ctrl+0` returns to the default.
  `Ctrl+scroll` does the same.
- `Ctrl+Shift+C` copies the rendered document as HTML, with plain text as a fallback.
- `Ctrl+?` or `F1` shows the keyboard shortcut reference.
- In the unsaved-changes dialog, `C`, `D`, and `S` choose Cancel, Discard, and Save, with or without `Alt`. `Escape` cancels.

Once a document has been saved to a file, edits are auto-saved to that file a
moment after you stop typing, so `Ctrl+S` is rarely needed. Untitled drafts are
never auto-saved — they wait for an explicit save so Omawrite never picks a file
name for you. Unsaved drafts are recovered after an abnormal exit. Omawrite also
watches open files and warns before an external change can replace local work;
auto-save pauses until you reload, keep your version, or save. A recovered draft
is never auto-saved over its file — save it to keep it.

The font button in the footer picks the writing font from any installed text font,
and Omawrite remembers the choice. IBM Plex Mono is the default.

Text follows the desktop text size — `omarchy display text size`, or GNOME's
`text-scaling-factor` — and re-flows without a restart. The default of 12px leaves
Omawrite at the size it is designed around; larger and smaller sizes scale from there.
`Ctrl+=`, `Ctrl+-`, and `Ctrl+scroll` set your own size on top of that, from 50% to
300% in browser-sized steps. It is remembered for the next window you open.

Omawrite speaks the language picked under Omarchy's Setup > Language and switches with it, without a restart. Right-to-left languages mirror the window. The translations live in `src/i18n/`, one JSON file per language keyed by the English text, and `src/i18n/en.json` lists every string to translate.

### Requirements

- Qt 6: `qt6-base` `qt6-declarative` (which includes Qt Quick Controls) and `qt6-svg`
- `xdg-desktop-portal` and a portal backend

The IBM Plex Mono font is bundled under the SIL Open Font License 1.1; see
`fonts/OFL.txt`. The font is copyright IBM Corp.

### Local build

For a local build, install the Qt requirements above, a C++17 compiler such as `gcc`, `cmake`, and `make`. `bin/build` configures and builds into `build/`, and `bin/test` builds and runs the Qt test suite through `ctest`.

```sh
./bin/test
./build/omawrite
```

`bin/test` runs the Qt test suite with the offscreen platform, so it does not
require an active graphical session. To open a file with the local build:

```sh
./build/omawrite path/to/document.md
```
