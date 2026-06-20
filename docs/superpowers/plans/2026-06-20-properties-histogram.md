# 属性对话框 信息侧栏 + RGB 直方图 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为 `ImagePropertiesDialog` 新增左信息侧栏（缩略图 + 文件名 + 尺寸 + RGB 直方图），直方图为可测纯函数 + 可复用 `HistogramView`；向后兼容（QImage 默认空 → 现状纯表格）。

**Architecture:** `ImageHistogram`（`computeRgbHistogram` 纯函数 + `HistogramView` 控件，ui 本地，与 color-adjust 插件直方图有意分离不触碰）；`ImagePropertiesDialog` 构造加可选 QImage，双栏 `[信息栏 | EXIF 表]`；`MainWindow` 传当前图。

**Tech Stack:** Qt 6.10 Widgets（MSVC，Windows）；CMake build dir `build/vs-x64-opencv`；Qt Test（offscreen QPA）。

参考规格：`docs/superpowers/specs/2026-06-20-properties-histogram-design.md`。

---

## 文件结构

- `ui/src/ImageHistogram.h` / `.cpp` — RGB 直方图计算 + 显示控件。
- `tests/ImageHistogramTest.cpp` — 纯计算 + 控件冒烟。
- 改 `ui/src/ImagePropertiesDialog.{h,cpp}`、`ui/src/MainWindow.cpp`、`ui/CMakeLists.txt`、`tests/CMakeLists.txt`、`tests/ImagePropertiesDialogTest.cpp`。

构建/测试：
- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tImageHistogram]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R "Histogram|ImageProperties"] --output-on-failure`（良性 `'pwsh.exe'` 非致命）。

---

## Task 1: ImageHistogram — 计算 + 显示控件

**Files:**
- Create: `ui/src/ImageHistogram.h`
- Create: `ui/src/ImageHistogram.cpp`
- Create: `tests/ImageHistogramTest.cpp`
- Modify: `ui/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: 写头文件**

Create `ui/src/ImageHistogram.h`:

```cpp
#pragma once

#include <QWidget>

#include <array>
#include <cstdint>

class QImage;

namespace janus::ui {

// 看图态只读 RGB 直方图。与 color-adjust 插件 color_adjust::computeHistogram 有意分离
// （插件版=编辑态分通道实时预览，含 luma，绑定 color-adjust 管线）；不触碰插件。
struct RgbHistogram {
    std::array<quint32, 256> r{};
    std::array<quint32, 256> g{};
    std::array<quint32, 256> b{};
    quint32 total = 0;                 // 计入像素数（= w·h）
    quint32 peak() const noexcept;     // R/G/B 全 bin 最大计数；空图 0
};

// 统计 RGB 直方图；空图返回全零。忽略 alpha（按像素 RGB 值计）。
RgbHistogram computeRgbHistogram(const QImage& src);

// 只读 RGB 直方图显示控件。setImage 重算并重绘。
class HistogramView : public QWidget {
    Q_OBJECT
public:
    explicit HistogramView(QWidget* parent = nullptr);
    void setImage(const QImage& img);
    const RgbHistogram& histogram() const noexcept { return m_hist; }
    QSize sizeHint() const override { return QSize(220, 96); }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    RgbHistogram m_hist;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 写实现**

Create `ui/src/ImageHistogram.cpp`:

```cpp
#include "ImageHistogram.h"

#include <QImage>
#include <QPainter>

#include <algorithm>

namespace janus::ui {

quint32 RgbHistogram::peak() const noexcept {
    quint32 m = 0;
    for (int i = 0; i < 256; ++i) {
        m = std::max(m, r[i]);
        m = std::max(m, g[i]);
        m = std::max(m, b[i]);
    }
    return m;
}

RgbHistogram computeRgbHistogram(const QImage& src) {
    RgbHistogram h;
    if (src.isNull()) return h;
    const QImage img = (src.format() == QImage::Format_ARGB32)
                           ? src : src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int hh = img.height();
    for (int y = 0; y < hh; ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = line[x];
            ++h.r[qRed(p)];
            ++h.g[qGreen(p)];
            ++h.b[qBlue(p)];
        }
    }
    h.total = quint32(w) * quint32(hh);
    return h;
}

HistogramView::HistogramView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("histogramView"));
}

void HistogramView::setImage(const QImage& img) {
    m_hist = computeRgbHistogram(img);
    update();
}

void HistogramView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0x16, 0x18, 0x1c));
    const quint32 pk = m_hist.peak();
    if (pk == 0) return;
    const int w = width();
    const int hh = height();
    auto drawChannel = [&](const std::array<quint32, 256>& bins, const QColor& col) {
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        for (int i = 0; i < 256; ++i) {
            const int bh = int(qreal(bins[i]) / pk * hh);
            if (bh <= 0) continue;
            const int x  = i * w / 256;
            const int x2 = (i + 1) * w / 256;
            p.drawRect(QRect(x, hh - bh, std::max(1, x2 - x), bh));
        }
    };
    p.setCompositionMode(QPainter::CompositionMode_Plus);   // 加色叠绘
    drawChannel(m_hist.r, QColor(220, 60, 60));
    drawChannel(m_hist.g, QColor(60, 200, 90));
    drawChannel(m_hist.b, QColor(70, 110, 230));
}

}  // namespace janus::ui
```

- [ ] **Step 3: 加入 ui 构建 + 注册测试目标**

In `ui/CMakeLists.txt` `_sources`，在 `src/ImagePropertiesDialog.h` 行后加：

```cmake
    src/ImageHistogram.cpp
    src/ImageHistogram.h
```

In `tests/CMakeLists.txt`，在 `tImagePropertiesDialog` 的 `add_test(...)` 行（约 173 行）之后追加：

```cmake
# RGB 直方图（纯计算 + 控件，编入源；offscreen）。
add_executable(tImageHistogram
    ImageHistogramTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
)
target_include_directories(tImageHistogram PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tImageHistogram PRIVATE janus::janus-core Qt6::Widgets Qt6::Test)
add_test(NAME ImageHistogram COMMAND tImageHistogram)
set_tests_properties(ImageHistogram PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
```

- [ ] **Step 4: 写测试**

Create `tests/ImageHistogramTest.cpp`:

```cpp
#include "ImageHistogram.h"

#include <QImage>
#include <QtTest/QtTest>

using namespace janus::ui;

class ImageHistogramTest : public QObject {
    Q_OBJECT
private slots:
    void solidRed() {
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(QColor(255, 0, 0));
        const RgbHistogram h = computeRgbHistogram(img);
        QCOMPARE(h.r[255], 16u);
        QCOMPARE(h.g[0], 16u);
        QCOMPARE(h.b[0], 16u);
        QCOMPARE(h.total, 16u);
        QCOMPARE(h.peak(), 16u);
    }
    void emptyImage() {
        const RgbHistogram h = computeRgbHistogram(QImage());
        QCOMPARE(h.total, 0u);
        QCOMPARE(h.peak(), 0u);
    }
    void twoColors() {
        QImage img(4, 4, QImage::Format_ARGB32);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                img.setPixel(x, y, (y < 2) ? qRgb(255, 0, 0) : qRgb(0, 0, 255));
        const RgbHistogram h = computeRgbHistogram(img);
        QCOMPARE(h.r[255], 8u);
        QCOMPARE(h.b[255], 8u);
        QCOMPARE(h.g[0], 16u);
        QCOMPARE(h.total, 16u);
    }
    void viewSetImageComputes() {
        HistogramView v;
        QImage img(8, 8, QImage::Format_ARGB32);
        img.fill(Qt::white);
        v.setImage(img);
        QCOMPARE(v.histogram().total, 64u);
    }
};

QTEST_MAIN(ImageHistogramTest)
#include "ImageHistogramTest.moc"
```

- [ ] **Step 5: 构建 + 跑测试**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tImageHistogram` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ImageHistogram --output-on-failure`
Expected: PASS（4 用例）。

- [ ] **Step 6: Commit**

```bash
git add ui/src/ImageHistogram.h ui/src/ImageHistogram.cpp ui/CMakeLists.txt tests/ImageHistogramTest.cpp tests/CMakeLists.txt
git commit -m "feat(properties): RGB 直方图计算（纯函数）+ HistogramView 显示控件 + 单测"
```

---

## Task 2: ImagePropertiesDialog 信息侧栏 + MainWindow 接线

**Files:**
- Modify: `ui/src/ImagePropertiesDialog.h`
- Modify: `ui/src/ImagePropertiesDialog.cpp`
- Modify: `ui/src/MainWindow.cpp`
- Modify: `tests/ImagePropertiesDialogTest.cpp`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: 头文件加 QImage 参数 + 成员**

Replace `ui/src/ImagePropertiesDialog.h` 内容为：

```cpp
#pragma once

#include "janus/core/ImageMetadata.h"

#include <QDialog>
#include <QImage>

class QLabel;
class QTableWidget;
class QWidget;

namespace janus::ui {

class HistogramView;

// 只读图像属性对话框：左信息栏（缩略图/文件名/尺寸/RGB 直方图，传图时）+ 右 EXIF 分组表。
// image 缺省为空 → 仅 EXIF 表（向后兼容既有调用）。
class ImagePropertiesDialog final : public QDialog {
    Q_OBJECT
public:
    ImagePropertiesDialog(const QString& fileName,
                          const janus::core::ImageMetadata& meta,
                          const QImage& image = {},
                          QWidget* parent = nullptr);

private:
    void populate(const QString& fileName, const janus::core::ImageMetadata& meta);
    void buildAside(const QString& fileName, const QImage& image);

    QTableWidget*  m_table = nullptr;
    QWidget*       m_aside = nullptr;
    HistogramView* m_histo = nullptr;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 实现 — 双栏布局 + 信息栏**

In `ui/src/ImagePropertiesDialog.cpp`：

(a) 顶部 include 区补：

```cpp
#include "ImageHistogram.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
```

（保留既有 `#include <QDialogButtonBox> <QFont> <QHeaderView> <QTableWidget> <QVBoxLayout>`。）

(b) 替换构造函数实现（`ImagePropertiesDialog::ImagePropertiesDialog(...) { ... }` 整段）为：

```cpp
ImagePropertiesDialog::ImagePropertiesDialog(const QString& fileName,
                                             const janus::core::ImageMetadata& meta,
                                             const QImage& image,
                                             QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("属性 — %1").arg(fileName));
    resize(image.isNull() ? 420 : 640, 480);

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;

    if (!image.isNull()) {
        buildAside(fileName, image);
        body->addWidget(m_aside);
    }

    m_table = new QTableWidget(this);
    m_table->setColumnCount(2);
    m_table->setHorizontalHeaderLabels({QStringLiteral("属性"), QStringLiteral("值")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    body->addWidget(m_table, 1);

    root->addLayout(body, 1);

    populate(fileName, meta);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    root->addWidget(buttons);
}

void ImagePropertiesDialog::buildAside(const QString& fileName, const QImage& image) {
    m_aside = new QWidget(this);
    m_aside->setObjectName(QStringLiteral("propAside"));
    m_aside->setFixedWidth(196);
    auto* col = new QVBoxLayout(m_aside);
    col->setContentsMargins(0, 0, 12, 0);

    auto* thumb = new QLabel(m_aside);
    thumb->setObjectName(QStringLiteral("propThumb"));
    thumb->setAlignment(Qt::AlignCenter);
    thumb->setPixmap(QPixmap::fromImage(image).scaled(
        160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    col->addWidget(thumb);

    auto* name = new QLabel(fileName, m_aside);
    name->setObjectName(QStringLiteral("propName"));
    name->setWordWrap(true);
    name->setAlignment(Qt::AlignCenter);
    col->addWidget(name);

    auto* dims = new QLabel(m_aside);
    dims->setObjectName(QStringLiteral("propDims"));
    dims->setAlignment(Qt::AlignCenter);
    const double mp = double(image.width()) * double(image.height()) / 1.0e6;
    dims->setText(QStringLiteral("%1 × %2（%3 MP）")
                      .arg(image.width()).arg(image.height()).arg(mp, 0, 'f', 1));
    col->addWidget(dims);

    auto* histLbl = new QLabel(QStringLiteral("直方图 · RGB"), m_aside);
    histLbl->setObjectName(QStringLiteral("propHistLbl"));
    col->addWidget(histLbl);

    m_histo = new HistogramView(m_aside);
    m_histo->setImage(image);
    col->addWidget(m_histo);
    col->addStretch(1);
}
```

> `populate` 与 `friendlyLabel`/`addRow`/`addSectionHeader`/`addSpanRow` 等保持不变。

- [ ] **Step 3: MainWindow 传当前图**

In `ui/src/MainWindow.cpp` `onImageProperties()`：把
```cpp
    ImagePropertiesDialog dlg(fileName, m_currentMeta, this);
```
改为：
```cpp
    ImagePropertiesDialog dlg(fileName, m_currentMeta, doc->currentImage(), this);
```

- [ ] **Step 4: 测试目标加编 ImageHistogram.cpp**

In `tests/CMakeLists.txt` `tImagePropertiesDialog` 的 `add_executable(...)` 列表里追加（在 `ImagePropertiesDialog.h` 行后）：

```cmake
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
```

- [ ] **Step 5: 加两个用例**

In `tests/ImagePropertiesDialogTest.cpp`：

(a) include 区补：

```cpp
#include "ImageHistogram.h"

#include <QImage>
```

(b) `private slots:` 声明区追加：

```cpp
    void withImageShowsHistogramAside();
    void withoutImageHasNoAside();
```

(c) 文件内（`QTEST_MAIN` 之前）追加实现：

```cpp
void ImagePropertiesDialogTest::withImageShowsHistogramAside() {
    QImage img(16, 16, QImage::Format_ARGB32);
    img.fill(QColor(255, 0, 0));
    ImagePropertiesDialog dlg(QStringLiteral("red.png"), ImageMetadata{}, img);

    auto* histo = dlg.findChild<janus::ui::HistogramView*>();
    QVERIFY(histo);
    QCOMPARE(histo->histogram().total, 256u);

    auto* dims = dlg.findChild<QLabel*>(QStringLiteral("propDims"));
    QVERIFY(dims);
    QVERIFY(dims->text().contains(QStringLiteral("16 × 16")));

    QVERIFY(dlg.findChild<QTableWidget*>());   // EXIF 表仍在
}

void ImagePropertiesDialogTest::withoutImageHasNoAside() {
    ImagePropertiesDialog dlg(QStringLiteral("plain.png"), ImageMetadata{});
    QVERIFY(!dlg.findChild<janus::ui::HistogramView*>());   // 无信息栏
    QVERIFY(dlg.findChild<QTableWidget*>());                // 仅表格
}
```

> 需在测试文件顶部确保有 `#include <QLabel>`（若无则补）。既有 5 用例用 2 参构造（image 缺省空）→ 不受影响。

- [ ] **Step 6: 构建 + 全量测试**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Expected: 成功。
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（含 ImageHistogram + ImagePropertiesDialog 7 用例 + 既有 E2E 无回归）。

- [ ] **Step 7: Commit**

```bash
git add ui/src/ImagePropertiesDialog.h ui/src/ImagePropertiesDialog.cpp ui/src/MainWindow.cpp tests/ImagePropertiesDialogTest.cpp tests/CMakeLists.txt
git commit -m "feat(properties): 属性对话框信息侧栏（缩略图+尺寸+RGB 直方图）+ MainWindow 传当前图"
```

---

## Self-Review（计划作者）

**Spec coverage：**
- `computeRgbHistogram` 纯函数 → Task 1（实现 + 用例 1-3）。✅
- `HistogramView` 控件 → Task 1（实现 + 用例 4）。✅
- ImagePropertiesDialog 可选 QImage + 双栏 + 信息栏 → Task 2 Step 1-2。✅
- MainWindow 传当前图 → Task 2 Step 3。✅
- 向后兼容（不传图退化纯表格，既有 5 用例不动）→ Task 2（`if (!image.isNull())` 才建栏）+ 用例 `withoutImageHasNoAside`。✅
- 尺寸 MP 公式 → Task 2（`w*h/1e6`，一位小数）。✅
- 与插件直方图有意分离 → Task 1 头注释。✅

**Placeholder scan：** 无 TBD/TODO；每步含可抄代码与精确命令。

**Type consistency：** `RgbHistogram`/`computeRgbHistogram`/`HistogramView`/`setImage`/`histogram()`/`peak()` 头-实现-对话框-测试一致；`ImagePropertiesDialog` 新签名（image 默认空）在头/实现/MainWindow/测试一致；objectName（`propAside`/`propThumb`/`propDims`/`propHistLbl`/`histogramView`）一致；`QCOMPARE` 用无符号字面量（`16u`/`256u`/`64u`）匹配 `quint32`。

**已知风险/缓解：**
- offscreen 无字体 → 测试断言计数/文本/findChild，不断像素（见 [[janus-ui-test-constraints]]）。
- 与 `color_adjust::computeHistogram` 重复 → 有意分离、不触碰插件，头注释说明；统一留后续。
- 既有 `tImagePropertiesDialog` 用 2 参构造 → 默认 QImage 空保证零改动通过；新增 2 用例覆盖传图/不传图。
- `CompositionMode_Plus` 在 offscreen 光栅后端支持良好（纯绘制，无测试像素断言）。
