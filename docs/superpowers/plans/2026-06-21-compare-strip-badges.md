# 对比选片胶片条裁决徽标 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task.

**Goal:** 胶片条缩略图叠显槽位字母 + 裁决色点 + 最佳 + 评分。

**Architecture:** `CompareController::paneOfCandidate`（纯）+ `CompareStripDelegate`（QStyledItemDelegate 叠徽标）+ `CompareWindow` 安装 delegate & `changed` 刷新。spec：`docs/superpowers/specs/2026-06-21-compare-strip-badges-design.md`。

---

## Task 1: CompareController::paneOfCandidate

**Files:** Modify `ui/src/CompareController.{h,cpp}`, `tests/CompareControllerTest.cpp`

- [ ] **Step 1: 追加失败测试**（既有 11 用例不动）

声明加：
```cpp
    void paneOfCandidate_twoUp();
    void paneOfCandidate_fourUp();
    void paneOfCandidate_afterLoad();
```
实现加：
```cpp
void CompareControllerTest::paneOfCandidate_twoUp() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    QCOMPARE(c.paneOfCandidate(0), 0);
    QCOMPARE(c.paneOfCandidate(1), 1);
    QCOMPARE(c.paneOfCandidate(2), -1);   // 超出 paneCount(2)
}

void CompareControllerTest::paneOfCandidate_fourUp() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    c.setMode(CompareMode::Four);
    QCOMPARE(c.paneOfCandidate(2), 2);
    QCOMPARE(c.paneOfCandidate(3), 3);
}

void CompareControllerTest::paneOfCandidate_afterLoad() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    c.setActivePane(0);
    c.loadIntoActivePane(5);
    QCOMPARE(c.paneOfCandidate(5), 0);
    QCOMPARE(c.paneOfCandidate(0), -1);
}
```

- [ ] **Step 2: `CompareController.h`** — 声明（`pathForPane` 后）

```cpp
    int     paneOfCandidate(int candidateIndex) const;   // 候选所在窗格(0..paneCount-1)，不在则 -1
```

- [ ] **Step 3: `CompareController.cpp`** — 实现（`pathForPane` 后）

```cpp
int CompareController::paneOfCandidate(int candidateIndex) const {
    for (int pane = 0; pane < paneCount(); ++pane)
        if (m_slots.value(pane, -1) == candidateIndex) return pane;
    return -1;
}
```

- [ ] **Step 4: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCompareController`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CompareController --output-on-failure`
Expected: 14 用例 PASS。

- [ ] **Step 5: 提交**

```bash
git add ui/src/CompareController.h ui/src/CompareController.cpp tests/CompareControllerTest.cpp
git commit -m "feat(compare): CompareController::paneOfCandidate（候选→窗格归属，纯函数）"
```

---

## Task 2: CompareStripDelegate + 接线

**Files:** Create `ui/src/CompareStripDelegate.{h,cpp}`; Modify `ui/src/CompareWindow.cpp`, `ui/CMakeLists.txt`, `tests/CompareWindowTest.cpp`, `tests/CMakeLists.txt`

- [ ] **Step 1: 追加失败测试**（`CompareWindowTest.cpp` 顶部加 `#include "CompareStripDelegate.h"`；既有 13 用例不动）

声明加：
```cpp
    void stripDelegateInstalled();
    void stripBadgePaintSmoke();
```
实现加：
```cpp
void CompareWindowTest::stripDelegateInstalled() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBadge1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* strip = w.findChild<QListView*>(QStringLiteral("compareStrip"));
    QVERIFY(strip);
    QVERIFY(qobject_cast<janus::ui::CompareStripDelegate*>(strip->itemDelegate()) != nullptr);
}

void CompareWindowTest::stripBadgePaintSmoke() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBadge2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.cullStoreForTest()->setVerdict(paths[0], janus::ui::Verdict::Adopt);
    w.cullStoreForTest()->setRating(paths[0], 3);
    w.resize(900, 600);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                    // delegate 叠徽标不崩
    QVERIFY(!shot.isNull());
}
```

- [ ] **Step 2: 写 `CompareStripDelegate.h`**

```cpp
#pragma once

#include <QStyledItemDelegate>

namespace janus::ui {

class CompareController;
class CullStore;
class ThumbnailModel;

// 对比选片胶片条徽标：在缩略图上叠槽位字母 + 裁决色点 + 最佳 + 评分。
class CompareStripDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    CompareStripDelegate(CompareController* ctrl, CullStore* cull,
                         ThumbnailModel* model, QObject* parent = nullptr);
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override;

private:
    CompareController* m_ctrl = nullptr;
    CullStore*         m_cull = nullptr;
    ThumbnailModel*    m_model = nullptr;
};

}  // namespace janus::ui
```

- [ ] **Step 3: 写 `CompareStripDelegate.cpp`**

```cpp
#include "CompareStripDelegate.h"

#include "CompareController.h"
#include "CullStore.h"
#include "ThumbnailModel.h"

#include <QPainter>

namespace janus::ui {

namespace {
const char* const kLetters[] = {"A", "B", "C", "D"};
}

CompareStripDelegate::CompareStripDelegate(CompareController* ctrl, CullStore* cull,
                                           ThumbnailModel* model, QObject* parent)
    : QStyledItemDelegate(parent), m_ctrl(ctrl), m_cull(cull), m_model(model) {}

void CompareStripDelegate::paint(QPainter* p, const QStyleOptionViewItem& opt,
                                 const QModelIndex& idx) const {
    QStyledItemDelegate::paint(p, opt, idx);   // 缩略图本体
    if (!m_ctrl || !m_cull || !m_model) return;
    const int row = idx.row();
    const QRect r = opt.rect;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);

    const int pane = m_ctrl->paneOfCandidate(row);
    if (pane >= 0 && pane < 4) {                      // 槽位字母（左上）
        const QRect badge(r.left() + 4, r.top() + 4, 18, 18);
        p->fillRect(badge, QColor("#1ca2c3"));
        p->setPen(Qt::white);
        p->drawText(badge, Qt::AlignCenter, QString::fromUtf8(kLetters[pane]));
    }

    const CullRecord rec = m_cull->record(m_model->pathAt(row));
    if (rec.verdict != Verdict::None) {               // 裁决色点（右上）
        const bool adopt = rec.verdict == Verdict::Adopt;
        p->setPen(Qt::NoPen);
        p->setBrush(adopt ? QColor("#2f9e44") : QColor("#c92a2a"));
        p->drawEllipse(QPoint(r.right() - 10, r.top() + 10), 6, 6);
    }
    if (rec.best) {                                   // 最佳星
        p->setPen(QColor("#ffd43b"));
        p->drawText(QRect(r.right() - 24, r.top() + 18, 20, 16), Qt::AlignCenter, QStringLiteral("★"));
    }
    if (rec.rating > 0) {                             // 评分点（底部）
        p->setPen(QColor("#ffd43b"));
        p->drawText(r.adjusted(4, 0, -4, -3), Qt::AlignBottom | Qt::AlignHCenter,
                    QString(rec.rating, QChar(u'●')));
    }
    p->restore();
}

}  // namespace janus::ui
```

- [ ] **Step 4: `CompareWindow.cpp`** — 安装 delegate + changed 刷新

include 区加：
```cpp
#include "CompareStripDelegate.h"
```
`m_strip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);` 后加：
```cpp
    m_strip->setItemDelegate(new CompareStripDelegate(m_ctrl, m_cull.get(), m_stripModel, this));
```
`changed` lambda 内 `refreshCull();` 后加：
```cpp
        if (m_strip) m_strip->viewport()->update();
```

- [ ] **Step 5: CMake** — 入库 + 测试加编

`ui/CMakeLists.txt` `_sources`（`CullStore.h` 后）加：
```cmake
    src/CompareStripDelegate.cpp
    src/CompareStripDelegate.h
```
`tests/CMakeLists.txt` 的 `tCompareWindow` 源列表加：
```cmake
    ${CMAKE_SOURCE_DIR}/ui/src/CompareStripDelegate.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareStripDelegate.h
```

- [ ] **Step 6: 全量构建 + 全量回归**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（`CompareWindow` 15 用例）。

- [ ] **Step 7: 提交**

```bash
git add ui/src/CompareStripDelegate.h ui/src/CompareStripDelegate.cpp ui/src/CompareWindow.cpp ui/CMakeLists.txt tests/CompareWindowTest.cpp tests/CMakeLists.txt
git commit -m "feat(compare): 胶片条 CompareStripDelegate 叠裁决徽标（槽位/采用淘汰/最佳/评分）"
```

---

## Self-Review

**1. Spec coverage:** paneOfCandidate → Task 1；delegate 徽标 + 接线 + 刷新 → Task 2。deferred（收藏星、拖拽、点击改裁决）未实现 ✓。

**2. Placeholder 扫描:** 无 TBD；delegate 全量代码、接线点具体。

**3. 类型一致性:** `paneOfCandidate`/`CompareStripDelegate`/objectName `compareStrip` 贯穿头/实现/测试；徽标色与窗格角标一致（`#2f9e44`/`#c92a2a`/`#ffd43b`/`#1ca2c3`）；delegate 编入 `tCompareWindow`（其余源已含 CullStore/Controller/ThumbnailModel）。

**4. 风险:** 离屏只冒烟（`render` 不崩）+ `paneOfCandidate` 纯函数覆盖归属；delegate paint 用 `save/restore` 隔离 painter 状态。
