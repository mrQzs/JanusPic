# 对比选片 v2（选片决策层）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task.

**Goal:** 为对比选片补裁决层：活动窗格图打分 / 采用·淘汰 / 最佳，按路径经 `IConfigStore` 持久化，窗格角标 + 实时计数。

**Architecture:** `CullStore`（路径→裁决，注入 `IConfigStore`，JSON 持久化，可测）+ `CompareWindow` 裁决控制行（作用于活动窗格）+ 窗格角标绘制。spec：`docs/superpowers/specs/2026-06-21-compare-cull-v2-design.md`。

**Tech Stack:** Qt 6.10 Widgets、QtTest、CMake（`build/vs-x64-opencv`）。

---

## Task 1: CullStore（裁决持久化）

**Files:** Create `ui/src/CullStore.{h,cpp}`, `tests/CullStoreTest.cpp`; Modify `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: 写失败测试** `tests/CullStoreTest.cpp`

```cpp
#include "CullStore.h"
#include "janus/base/ConfigStore.h"
#include <QtTest>

using namespace janus::ui;

class CullStoreTest : public QObject {
    Q_OBJECT
private slots:
    void rating_clamps();
    void verdict_counts();
    void best_exclusive();
    void clearBest_works();
    void unknownPath_default();
    void persists_roundTrip();
    void nullConfig_inMemory();
};

void CullStoreTest::rating_clamps() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull1"));
    CullStore s(&cfg);
    s.setRating(QStringLiteral("a"), 9);
    QCOMPARE(s.record(QStringLiteral("a")).rating, 5);
    s.setRating(QStringLiteral("a"), -1);
    QCOMPARE(s.record(QStringLiteral("a")).rating, 0);
}

void CullStoreTest::verdict_counts() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull2"));
    CullStore s(&cfg);
    s.setVerdict(QStringLiteral("a"), Verdict::Adopt);
    s.setVerdict(QStringLiteral("b"), Verdict::Adopt);
    s.setVerdict(QStringLiteral("c"), Verdict::Reject);
    QCOMPARE(s.adoptedCount(), 2);
    QCOMPARE(s.rejectedCount(), 1);
}

void CullStoreTest::best_exclusive() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull3"));
    CullStore s(&cfg);
    s.setBest(QStringLiteral("p1"));
    s.setBest(QStringLiteral("p2"));
    QVERIFY(!s.record(QStringLiteral("p1")).best);
    QVERIFY(s.record(QStringLiteral("p2")).best);
}

void CullStoreTest::clearBest_works() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull4"));
    CullStore s(&cfg);
    s.setBest(QStringLiteral("p1"));
    s.clearBest();
    QVERIFY(!s.record(QStringLiteral("p1")).best);
}

void CullStoreTest::unknownPath_default() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Cull5"));
    CullStore s(&cfg);
    const CullRecord r = s.record(QStringLiteral("nope"));
    QCOMPARE(r.rating, 0);
    QVERIFY(r.verdict == Verdict::None);
    QVERIFY(!r.best);
}

void CullStoreTest::persists_roundTrip() {
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CullRT"));
    {
        CullStore s1(&cfg);
        s1.setRating(QStringLiteral("x"), 4);
        s1.setVerdict(QStringLiteral("x"), Verdict::Adopt);
        s1.setBest(QStringLiteral("x"));
    }
    CullStore s2(&cfg);
    const CullRecord r = s2.record(QStringLiteral("x"));
    QCOMPARE(r.rating, 4);
    QVERIFY(r.verdict == Verdict::Adopt);
    QVERIFY(r.best);
}

void CullStoreTest::nullConfig_inMemory() {
    CullStore s(nullptr);
    s.setRating(QStringLiteral("a"), 3);
    QCOMPARE(s.record(QStringLiteral("a")).rating, 3);   // 内存可读，不崩
}

QTEST_GUILESS_MAIN(CullStoreTest)
#include "CullStoreTest.moc"
```

- [ ] **Step 2: 写 `CullStore.h`**

```cpp
#pragma once

#include "janus/base/ConfigStore.h"

#include <QHash>
#include <QString>

namespace janus::ui {

enum class Verdict { None, Adopt, Reject };
struct CullRecord { int rating = 0; Verdict verdict = Verdict::None; bool best = false; };

// 对比选片裁决存储：路径 -> {评分/采用淘汰/最佳}，经 IConfigStore 单键 JSON 持久化。
class CullStore {
public:
    explicit CullStore(janus::base::IConfigStore* config,
                       QString key = QStringLiteral("compareCull"));
    CullRecord record(const QString& path) const;
    void setRating(const QString& path, int rating);   // 钳 0..5
    void setVerdict(const QString& path, Verdict v);
    void setBest(const QString& path);                 // 互斥：清其余
    void clearBest();
    int  adoptedCount() const;
    int  rejectedCount() const;

private:
    void load();
    void save() const;
    janus::base::IConfigStore* m_config = nullptr;
    QString m_key;
    QHash<QString, CullRecord> m_records;
};

}  // namespace janus::ui
```

- [ ] **Step 3: 写 `CullStore.cpp`**

```cpp
#include "CullStore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <utility>

namespace janus::ui {

CullStore::CullStore(janus::base::IConfigStore* config, QString key)
    : m_config(config), m_key(std::move(key)) {
    load();
}

CullRecord CullStore::record(const QString& path) const {
    return m_records.value(path);   // 缺省构造 = {0, None, false}
}

void CullStore::setRating(const QString& path, int rating) {
    if (path.isEmpty()) return;
    m_records[path].rating = std::clamp(rating, 0, 5);
    save();
}

void CullStore::setVerdict(const QString& path, Verdict v) {
    if (path.isEmpty()) return;
    m_records[path].verdict = v;
    save();
}

void CullStore::setBest(const QString& path) {
    if (path.isEmpty()) return;
    for (auto it = m_records.begin(); it != m_records.end(); ++it)
        it.value().best = false;
    m_records[path].best = true;
    save();
}

void CullStore::clearBest() {
    for (auto it = m_records.begin(); it != m_records.end(); ++it)
        it.value().best = false;
    save();
}

int CullStore::adoptedCount() const {
    int n = 0;
    for (const auto& r : m_records) if (r.verdict == Verdict::Adopt) ++n;
    return n;
}

int CullStore::rejectedCount() const {
    int n = 0;
    for (const auto& r : m_records) if (r.verdict == Verdict::Reject) ++n;
    return n;
}

void CullStore::load() {
    m_records.clear();
    if (!m_config) return;
    const QString js = m_config->get(m_key, QString()).toString();
    if (js.isEmpty()) return;
    const QJsonDocument doc = QJsonDocument::fromJson(js.toUtf8());
    if (!doc.isObject()) return;
    const QJsonObject obj = doc.object();
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        const QJsonArray a = it.value().toArray();   // [rating, verdictInt, best]
        if (a.size() < 3) continue;
        CullRecord r;
        r.rating = std::clamp(a[0].toInt(), 0, 5);
        const int vi = a[1].toInt();
        r.verdict = (vi >= 0 && vi <= 2) ? static_cast<Verdict>(vi) : Verdict::None;
        r.best = a[2].toBool();
        m_records.insert(it.key(), r);
    }
}

void CullStore::save() const {
    if (!m_config) return;
    QJsonObject obj;
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
        const CullRecord& r = it.value();
        if (r.rating == 0 && r.verdict == Verdict::None && !r.best) continue;   // 不存空记录
        obj.insert(it.key(), QJsonArray{r.rating, int(r.verdict), r.best});
    }
    m_config->set(m_key, QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
}

}  // namespace janus::ui
```

- [ ] **Step 4: 入库源 + 注册测试**

`ui/CMakeLists.txt` `_sources` 内（`CompareWindow.h` 之后）加：
```cmake
    src/CullStore.cpp
    src/CullStore.h
```
`tests/CMakeLists.txt`（`tCompareWindow` 块之后）加：
```cmake
# 对比选片 · 裁决存储（持久化逻辑；真实 ConfigStore，GUILESS）。
add_executable(tCullStore
    CullStoreTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
)
target_include_directories(tCullStore PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/base/include)
target_link_libraries(tCullStore PRIVATE janus::janus-base Qt6::Test)
add_test(NAME CullStore COMMAND tCullStore)
set_tests_properties(CullStore PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

- [ ] **Step 5: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCullStore`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CullStore --output-on-failure`
Expected: 7 用例 PASS。

- [ ] **Step 6: 提交**

```bash
git add ui/src/CullStore.h ui/src/CullStore.cpp tests/CullStoreTest.cpp ui/CMakeLists.txt tests/CMakeLists.txt
git commit -m "feat(compare): CullStore 裁决存储（评分/采用淘汰/最佳，IConfigStore JSON 持久化）+ tCullStore"
```

---

## Task 2: CompareWindow 裁决控制行 + 角标；MainWindow 传 config

**Files:** Modify `ui/src/CompareWindow.{h,cpp}`, `ui/src/MainWindow.cpp`, `tests/CompareWindowTest.cpp`

- [ ] **Step 1: 追加失败测试**（`CompareWindowTest.cpp` 顶部加 `#include "CullStore.h"`；既有 7 用例不动）

声明加：
```cpp
    void cullAdoptActsOnActivePane();
    void cullRatingActsOnActivePane();
    void cullBestExclusiveAcrossPanes();
    void cullPersistsViaConfig();
```
实现加（`makePaths` 已有）：
```cpp
void CompareWindowTest::cullAdoptActsOnActivePane() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.controllerForTest()->setActivePane(1);
    auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
    QVERIFY(adopt);
    adopt->click();
    const QString active = w.controllerForTest()->pathForPane(1);
    QVERIFY(w.cullStoreForTest()->record(active).verdict == janus::ui::Verdict::Adopt);
    auto* counts = w.findChild<QLabel*>(QStringLiteral("cullCounts"));
    QVERIFY(counts && counts->text().contains(QStringLiteral("采用 1")));
}

void CompareWindowTest::cullRatingActsOnActivePane() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* star3 = w.findChild<QPushButton*>(QStringLiteral("cullStar3"));
    QVERIFY(star3);
    star3->click();
    const QString active = w.controllerForTest()->pathForPane(0);
    QCOMPARE(w.cullStoreForTest()->record(active).rating, 3);
}

void CompareWindowTest::cullBestExclusiveAcrossPanes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* best = w.findChild<QPushButton*>(QStringLiteral("cullBest"));
    QVERIFY(best);
    const QString p0 = w.controllerForTest()->pathForPane(0);
    best->click();                                   // 活动=0 设最佳
    w.controllerForTest()->setActivePane(1);
    const QString p1 = w.controllerForTest()->pathForPane(1);
    best->click();                                   // 活动=1 设最佳（互斥）
    QVERIFY(!w.cullStoreForTest()->record(p0).best);
    QVERIFY(w.cullStoreForTest()->record(p1).best);
}

void CompareWindowTest::cullPersistsViaConfig() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCullRT"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    QString active;
    {
        CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
        auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
        adopt->click();
        active = w.controllerForTest()->pathForPane(0);
    }
    janus::ui::CullStore reopened(&cfg);
    QVERIFY(reopened.record(active).verdict == janus::ui::Verdict::Adopt);
}
```

- [ ] **Step 2: `CompareWindow.h` 改造**（加 include、ctor config 参数、test 访问器、成员）

头部 include 区加：
```cpp
#include "CullStore.h"
#include <memory>
```
`namespace janus::base { class IConfigStore; }` 前置（QListView 前置旁）加；构造签名改为：
```cpp
    CompareWindow(janus::core::IImageSourceRegistry* sources,
                  const QStringList& paths, int startIndex,
                  janus::base::IConfigStore* config = nullptr,
                  QWidget* parent = nullptr);

    CompareController* controllerForTest() const { return m_ctrl; }
    CullStore* cullStoreForTest() const { return m_cull.get(); }
    QImage decodeCandidate(int candidateIndex);
```
私有区加 helper + 成员：
```cpp
    void buildCullBar();
    void refreshCull();
    QString activePath() const;
    void applyRating(int n);
    void applyVerdict(Verdict v);
    void applyBest();
```
```cpp
    std::unique_ptr<CullStore> m_cull;
    QWidget*     m_cullBar = nullptr;
    QPushButton* m_stars[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
    QPushButton* m_adoptBtn = nullptr;
    QPushButton* m_rejectBtn = nullptr;
    QPushButton* m_bestBtn = nullptr;
    QLabel*      m_cullCounts = nullptr;
```
（`#include <QPushButton>` 已在 cpp；头里因成员是指针，仅需前置 `class QPushButton;`，已含 `class QLabel;`——补 `class QPushButton;`。）

- [ ] **Step 3: `CompareWindow.cpp` 改造**

ctor 签名同步改（加 `janus::base::IConfigStore* config`），在 `m_ctrl = new CompareController(this);` 后加：
```cpp
    m_cull = std::make_unique<CullStore>(config);
```
在 `root->addLayout(trow);` 之后、`root->addStretch(1);` 之前插入裁决行构建与挂载：
```cpp
    buildCullBar();
    root->addWidget(m_cullBar);
```
`changed` 连接的 lambda 末尾加 `refreshCull();`（即在 `update();` 前），构造末尾 `updateZoomLabel();` 后加 `refreshCull();`。

新增方法（放 `updateZoomLabel` 之后）：
```cpp
QString CompareWindow::activePath() const {
    return m_ctrl->pathForPane(m_ctrl->activePane());
}

void CompareWindow::buildCullBar() {
    m_cullBar = new QWidget(this);
    m_cullBar->setObjectName(QStringLiteral("cullBar"));
    auto* h = new QHBoxLayout(m_cullBar);
    h->setContentsMargins(14, 6, 14, 6);
    for (int i = 0; i < 5; ++i) {
        m_stars[i] = new QPushButton(QStringLiteral("★"), m_cullBar);
        m_stars[i]->setObjectName(QStringLiteral("cullStar%1").arg(i + 1));
        m_stars[i]->setCheckable(true);
        m_stars[i]->setFlat(true);
        const int n = i + 1;
        connect(m_stars[i], &QPushButton::clicked, this, [this, n] { applyRating(n); });
        h->addWidget(m_stars[i]);
    }
    h->addSpacing(16);
    m_adoptBtn = new QPushButton(QStringLiteral("采用"), m_cullBar);
    m_adoptBtn->setObjectName(QStringLiteral("cullAdopt"));
    m_adoptBtn->setCheckable(true);
    m_rejectBtn = new QPushButton(QStringLiteral("淘汰"), m_cullBar);
    m_rejectBtn->setObjectName(QStringLiteral("cullReject"));
    m_rejectBtn->setCheckable(true);
    m_bestBtn = new QPushButton(QStringLiteral("最佳"), m_cullBar);
    m_bestBtn->setObjectName(QStringLiteral("cullBest"));
    m_bestBtn->setCheckable(true);
    connect(m_adoptBtn,  &QPushButton::clicked, this, [this] { applyVerdict(Verdict::Adopt); });
    connect(m_rejectBtn, &QPushButton::clicked, this, [this] { applyVerdict(Verdict::Reject); });
    connect(m_bestBtn,   &QPushButton::clicked, this, [this] { applyBest(); });
    h->addWidget(m_adoptBtn); h->addWidget(m_rejectBtn); h->addWidget(m_bestBtn);
    h->addStretch(1);
    m_cullCounts = new QLabel(m_cullBar);
    m_cullCounts->setObjectName(QStringLiteral("cullCounts"));
    h->addWidget(m_cullCounts);
}

void CompareWindow::applyRating(int n) {
    const QString p = activePath();
    if (p.isEmpty()) return;
    const int cur = m_cull->record(p).rating;
    m_cull->setRating(p, (n == cur) ? 0 : n);   // 再点同级 = 归零
    refreshCull(); update();
}

void CompareWindow::applyVerdict(Verdict v) {
    const QString p = activePath();
    if (p.isEmpty()) return;
    const Verdict cur = m_cull->record(p).verdict;
    m_cull->setVerdict(p, (cur == v) ? Verdict::None : v);   // 再点同值 = 取消
    refreshCull(); update();
}

void CompareWindow::applyBest() {
    const QString p = activePath();
    if (p.isEmpty()) return;
    if (m_cull->record(p).best) m_cull->clearBest();
    else m_cull->setBest(p);
    refreshCull(); update();
}

void CompareWindow::refreshCull() {
    const CullRecord r = m_cull->record(activePath());
    for (int i = 0; i < 5; ++i)
        if (m_stars[i]) m_stars[i]->setChecked(i < r.rating);
    if (m_adoptBtn)  m_adoptBtn->setChecked(r.verdict == Verdict::Adopt);
    if (m_rejectBtn) m_rejectBtn->setChecked(r.verdict == Verdict::Reject);
    if (m_bestBtn)   m_bestBtn->setChecked(r.best);
    if (m_cullCounts) {
        const int a = m_cull->adoptedCount(), rj = m_cull->rejectedCount();
        const int todo = qMax(0, m_ctrl->candidateCount() - a - rj);
        m_cullCounts->setText(QStringLiteral("采用 %1 · 淘汰 %2 · 待定 %3").arg(a).arg(rj).arg(todo));
    }
}
```

`canvasRect()` 顶改为以裁决行下沿为准：
```cpp
QRect CompareWindow::canvasRect() const {
    const QWidget* topMost = m_cullBar ? m_cullBar : m_topBar;
    const int top = topMost ? topMost->geometry().bottom() + kGap : kGap;
    const int bottom = m_strip ? m_strip->geometry().top() - kGap : height() - kGap;
    return QRect(kGap, top, width() - 2 * kGap, bottom - top);
}
```

`paintEvent` 中，画完文件名后、活动框前，插入裁决角标（用 `m_cull->record(...)`）：
```cpp
        const CullRecord rec = m_cull->record(m_ctrl->pathForPane(i));
        if (rec.verdict == Verdict::Reject)
            p.fillRect(pane, QColor(0, 0, 0, 90));            // 淘汰：压暗
        if (rec.verdict != Verdict::None) {
            const bool adopt = rec.verdict == Verdict::Adopt;
            const QString tag = adopt ? QStringLiteral("采用") : QStringLiteral("淘汰");
            QRect badge(pane.right() - 64, pane.top() + 8, 56, 22);
            p.fillRect(badge, adopt ? QColor("#2f9e44") : QColor("#c92a2a"));
            p.setPen(Qt::white);
            p.drawText(badge, Qt::AlignCenter, tag);
        }
        if (rec.best) {
            p.setPen(QColor("#ffd43b"));
            p.drawText(pane.adjusted(10, 30, -10, -10), Qt::AlignTop | Qt::AlignLeft,
                       QStringLiteral("★ 最佳"));
        }
        if (rec.rating > 0) {
            p.setPen(QColor("#ffd43b"));
            p.drawText(pane.adjusted(10, 0, -10, -8), Qt::AlignBottom | Qt::AlignLeft,
                       QString(rec.rating, QChar(u'●')));
        }
```

- [ ] **Step 4: `MainWindow.cpp` 传 config**

`onCompare` 内构造改为：
```cpp
    m_compare = new CompareWindow(m_ctx->imageSources(), paths, nav ? nav->index() : 0,
                                  m_ctx ? m_ctx->config() : nullptr, this);
```

- [ ] **Step 5: `tests/CMakeLists.txt` — `tCompareWindow` 加编 `CullStore.cpp`**

`tCompareWindow` 的 `add_executable(...)` 源列表加：
```cmake
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CullStore.h
```
其 `target_include_directories` 追加 `${CMAKE_SOURCE_DIR}/base/include`；`target_link_libraries` 已含 `janus::janus-base`。

- [ ] **Step 6: 全量构建 + 全量回归**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（`CullStore` + `CompareWindow` v2 11 用例 + 既有）。

- [ ] **Step 7: 提交**

```bash
git add ui/src/CompareWindow.h ui/src/CompareWindow.cpp ui/src/MainWindow.cpp tests/CompareWindowTest.cpp tests/CMakeLists.txt
git commit -m "feat(compare): 对比选片裁决控制行 + 窗格角标 + 计数，落库 CullStore（活动窗格）"
```

---

## Self-Review

**1. Spec coverage:** CullStore 评分/裁决/最佳/计数/持久化 → Task 1；活动窗格控制行 + 角标 + 计数 + config 落库 → Task 2。v2 deferred（A·B 滑块、收藏归插件、胶片条徽标、键盘裁决）未实现 ✓。

**2. Placeholder 扫描:** 无 TBD；CullStore 全量代码、窗口增量方法全量代码、CMake 片段可粘贴。

**3. 类型一致性:** `CullStore`/`Verdict{None,Adopt,Reject}`/`CullRecord`/`cullStoreForTest`/objectName(`cullBar`/`cullStarN`/`cullAdopt`/`cullReject`/`cullBest`/`cullCounts`) 贯穿头/实现/测试；构造新增 `config` 插在 `startIndex` 与 `parent` 间，**MainWindow 调用显式传 `m_ctx->config()` + `this`**（v1 测试 3 参不受影响）。`canvasRect` 改以 `cullBar` 下沿为顶，避免裁决行覆盖画布。

**4. 构建顺序:** CullStore（Task 1）先于窗口（Task 2 编入其源 + 测试加编）；ctor 签名变更同步 MainWindow（Task 2 同一提交），保证全量构建绿。
