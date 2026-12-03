// F06 片1：打印选项持久化往返 / 缺键回退 / 越界钳制 / 前缀隔离。

#include "PrintOptionsStore.h"
#include "PrintPreviewDialog.h"
#include "janus/base/ConfigStore.h"

#include <QtTest>
#include <QHash>
#include <QVariant>

using janus::ui::PrintPreviewDialog;
using janus::ui::loadPrintOptions;
using janus::ui::savePrintOptions;
using Options = PrintPreviewDialog::Options;
using janus::ui::print_layout::LayoutMode;
using janus::ui::print_layout::ScaleMode;

namespace {

// 纯内存 IConfigStore，避免测试污染真实 QSettings 注册表。
class MemoryConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& def) const override {
        return m_map.value(key, def);
    }
    void set(const QString& key, const QVariant& value) override {
        m_map.insert(key, value);
    }
    void remove(const QString& key) override { m_map.remove(key); }
    void sync() override {}

    QHash<QString, QVariant> m_map;
};

// 逐字段断言两组选项相等（枚举以 int 比较，double 精确到整数 mm 粒度）。
void compareOptions(const Options& a, const Options& b) {
    QCOMPARE(a.paperIndex, b.paperIndex);
    QCOMPARE(a.landscape, b.landscape);
    QCOMPARE(a.borderless, b.borderless);
    QCOMPARE(int(a.layout), int(b.layout));
    QCOMPARE(a.nupCount, b.nupCount);
    QCOMPARE(a.contactColumns, b.contactColumns);
    QCOMPARE(a.gapMm, b.gapMm);
    QCOMPARE(a.rotateToFit, b.rotateToFit);
    QCOMPARE(int(a.scale), int(b.scale));
    QCOMPARE(a.customPercent, b.customPercent);
    QCOMPARE(a.centered, b.centered);
    QCOMPARE(a.marginTop, b.marginTop);
    QCOMPARE(a.marginLeft, b.marginLeft);
    QCOMPARE(a.marginRight, b.marginRight);
    QCOMPARE(a.marginBottom, b.marginBottom);
    QCOMPARE(a.copies, b.copies);
    QCOMPARE(a.collate, b.collate);
    QCOMPARE(a.reverse, b.reverse);
    QCOMPARE(a.grayscale, b.grayscale);
    QCOMPARE(a.sharpen, b.sharpen);
    QCOMPARE(a.markCrop, b.markCrop);
    QCOMPARE(a.markName, b.markName);
    QCOMPARE(a.markNum, b.markNum);
}

// 一套显著偏离默认值的选项（每个字段都不等于 Options{} 默认）。
Options nonDefaultOptions() {
    Options o;
    o.paperIndex = 4;                 // Letter
    o.landscape = true;
    o.borderless = true;
    o.layout = LayoutMode::ContactSheet;
    o.nupCount = 9;
    o.contactColumns = 6;
    o.gapMm = 8.0;
    o.rotateToFit = false;
    o.scale = ScaleMode::Custom;
    o.customPercent = 150.0;
    o.centered = false;
    o.marginTop = 20.0;
    o.marginLeft = 18.0;
    o.marginRight = 16.0;
    o.marginBottom = 14.0;
    o.copies = 3;
    o.collate = false;
    o.reverse = true;
    o.grayscale = true;
    o.sharpen = 2;
    o.markCrop = true;
    o.markName = true;
    o.markNum = true;
    return o;
}

}  // namespace

class PrintOptionsStoreTest : public QObject {
    Q_OBJECT
private slots:
    void roundTripPreservesAllFields();
    void emptyConfigFallsBackToFallback();
    void outOfRangeValuesClampOrFallBack();
    void nupCountRejectsNonDiscrete();
    void malformedBoolFallsBackToFallback();
    void prefixIsolatesLastFromDefault();
};

void PrintOptionsStoreTest::roundTripPreservesAllFields() {
    MemoryConfig cfg;
    const Options src = nonDefaultOptions();
    savePrintOptions(cfg, src);
    const Options got = loadPrintOptions(cfg);
    compareOptions(got, src);
}

void PrintOptionsStoreTest::emptyConfigFallsBackToFallback() {
    MemoryConfig cfg;   // 空：从未写入任何键
    const Options fb = nonDefaultOptions();
    const Options got = loadPrintOptions(cfg, QStringLiteral("print/last/"), fb);
    compareOptions(got, fb);   // 全部回退到 fallback
}

void PrintOptionsStoreTest::outOfRangeValuesClampOrFallBack() {
    MemoryConfig cfg;
    // 手写越界 / 非法值（模拟旧数据或手改配置文件）。
    cfg.set(QStringLiteral("print/last/paperIndex"), 99);
    cfg.set(QStringLiteral("print/last/layout"), 7);
    cfg.set(QStringLiteral("print/last/scale"), -1);
    cfg.set(QStringLiteral("print/last/copies"), 0);
    cfg.set(QStringLiteral("print/last/contactColumns"), 50);
    cfg.set(QStringLiteral("print/last/customPercent"), 999.0);
    cfg.set(QStringLiteral("print/last/marginTop"), -5.0);
    cfg.set(QStringLiteral("print/last/sharpen"), 9);

    const Options got = loadPrintOptions(cfg);   // fallback = 默认 Options{}
    const Options def;
    // 越界字段回退默认，未写字段亦为默认。
    QCOMPARE(got.paperIndex, def.paperIndex);
    QCOMPARE(int(got.layout), int(def.layout));
    QCOMPARE(int(got.scale), int(def.scale));
    QCOMPARE(got.copies, def.copies);
    QCOMPARE(got.contactColumns, def.contactColumns);
    QCOMPARE(got.customPercent, def.customPercent);
    QCOMPARE(got.marginTop, def.marginTop);
    QCOMPARE(got.sharpen, def.sharpen);
}

void PrintOptionsStoreTest::nupCountRejectsNonDiscrete() {
    MemoryConfig cfg;
    Options fb;
    fb.nupCount = 4;
    // 合法离散档保留。
    cfg.set(QStringLiteral("print/last/nupCount"), 16);
    QCOMPARE(loadPrintOptions(cfg, QStringLiteral("print/last/"), fb).nupCount, 16);
    // 非档值回退 fallback。
    cfg.set(QStringLiteral("print/last/nupCount"), 3);
    QCOMPARE(loadPrintOptions(cfg, QStringLiteral("print/last/"), fb).nupCount, 4);

    // fallback 自身非法（3）时退到安全档 4（Codex 复核）。
    Options badFb;
    badFb.nupCount = 3;
    cfg.remove(QStringLiteral("print/last/nupCount"));   // 缺键 → 走 fallback
    QCOMPARE(loadPrintOptions(cfg, QStringLiteral("print/last/"), badFb).nupCount, 4);
}

void PrintOptionsStoreTest::malformedBoolFallsBackToFallback() {
    MemoryConfig cfg;
    const Options fb;   // 默认：rotateToFit/centered/collate=true，grayscale=false
    // 垃圾字符串 → 回退 fallback（此前 toBool() 会误判成 false）。
    cfg.set(QStringLiteral("print/last/rotateToFit"), QStringLiteral("garbage"));
    cfg.set(QStringLiteral("print/last/grayscale"), QStringLiteral("nonsense"));
    const Options got = loadPrintOptions(cfg, QStringLiteral("print/last/"), fb);
    QCOMPARE(got.rotateToFit, fb.rotateToFit);   // true 保持
    QCOMPARE(got.grayscale, fb.grayscale);       // false 保持

    // 明确布尔字面量（含 INI 后端的字符串形式）仍正确解析。
    cfg.set(QStringLiteral("print/last/collate"), QStringLiteral("false"));
    cfg.set(QStringLiteral("print/last/borderless"), QStringLiteral("1"));
    cfg.set(QStringLiteral("print/last/reverse"), true);   // 原生 bool
    const Options got2 = loadPrintOptions(cfg, QStringLiteral("print/last/"), fb);
    QVERIFY(!got2.collate);
    QVERIFY(got2.borderless);
    QVERIFY(got2.reverse);
}

void PrintOptionsStoreTest::prefixIsolatesLastFromDefault() {
    MemoryConfig cfg;
    const Options src = nonDefaultOptions();
    savePrintOptions(cfg, src, QStringLiteral("print/last/"));

    // 用不同前缀读取（设置页默认命名空间）应拿不到上次值，回退 fallback。
    const Options fb;   // 默认
    const Options other =
        loadPrintOptions(cfg, QStringLiteral("print/default/"), fb);
    compareOptions(other, fb);

    // 同前缀仍能取回。
    compareOptions(loadPrintOptions(cfg, QStringLiteral("print/last/")), src);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PrintOptionsStore, PrintOptionsStoreTest)
#include "PrintOptionsStoreTest.moc"
