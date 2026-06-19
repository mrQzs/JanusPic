#include "CommandPaletteModel.h"

#include <QAction>
#include <QMenu>
#include <QMenuBar>
#include <QtTest/QtTest>

using namespace janus::ui;

class CommandPaletteTest : public QObject {
    Q_OBJECT
private slots:
    void fuzzyScore_tiers() {
        QCOMPARE(fuzzyScore(QString(), QStringLiteral("调色")), 0);          // 空查询
        QVERIFY(fuzzyScore(QStringLiteral("调"), QStringLiteral("调色")) == 1000);  // 前缀
        const int sub = fuzzyScore(QStringLiteral("色"), QStringLiteral("调色"));
        QVERIFY(sub > 0 && sub < 1000);                                     // 子串
        QVERIFY(fuzzyScore(QStringLiteral("zoom"), QStringLiteral("zoom in")) == 1000);
        QVERIFY(fuzzyScore(QStringLiteral("ZI"), QStringLiteral("zoom in")) == 200); // 子序列(大小写无关)
        QVERIFY(fuzzyScore(QStringLiteral("xyz"), QStringLiteral("调色")) < 0);       // 不匹配
    }
    void rankCommands_filtersAndSorts() {
        QList<PaletteCommand> all;
        all.append({"a", QStringLiteral("调色"),   {}, {}, true, nullptr});
        all.append({"b", QStringLiteral("色调曲线"), {}, {}, true, nullptr});
        all.append({"c", QStringLiteral("裁剪"),   {}, {}, true, nullptr});
        const auto r = rankCommands(QStringLiteral("调"), all);
        QCOMPARE(r.size(), 2);                                  // 裁剪被过滤
        QCOMPARE(r.first().id, QStringLiteral("a"));            // 前缀命中排首
    }
    void mapCategory_prefixAndFallback() {
        QCOMPARE(mapCategory(QStringLiteral("com.janus.geometry.rotate180"), QStringLiteral("插件")),
                 QStringLiteral("几何变换"));
        QCOMPARE(mapCategory(QStringLiteral("com.janus.color-adjust.dialog"), QStringLiteral("插件")),
                 QStringLiteral("调整"));
        QCOMPARE(mapCategory(QStringLiteral("com.janus.sorting.controls"), QStringLiteral("插件")),
                 QStringLiteral("工具"));
        QCOMPARE(mapCategory(QStringLiteral("builtin/视图/适应窗口"), QStringLiteral("视图")),
                 QStringLiteral("视图"));                       // 兜底
    }
    void pushRecent_dedupTopCap() {
        QStringList m;
        m = pushRecent(m, QStringLiteral("a"), 3);
        m = pushRecent(m, QStringLiteral("b"), 3);
        m = pushRecent(m, QStringLiteral("a"), 3);              // 去重置顶
        QCOMPARE(m, (QStringList{QStringLiteral("a"), QStringLiteral("b")}));
        m = pushRecent(m, QStringLiteral("c"), 3);
        m = pushRecent(m, QStringLiteral("d"), 3);              // 超 cap 截断
        QCOMPARE(m.size(), 3);
        QCOMPARE(m.first(), QStringLiteral("d"));
    }
    void cleanCommandTitle_strips() {
        QCOMPARE(cleanCommandTitle(QStringLiteral("打开(&O)...")), QStringLiteral("打开"));
        QCOMPARE(cleanCommandTitle(QStringLiteral("属性(&I)…")),   QStringLiteral("属性"));
        QCOMPARE(cleanCommandTitle(QStringLiteral("适应窗口")),    QStringLiteral("适应窗口"));
    }
    void collect_flattensAndExcludes() {
        QMenuBar bar;
        QMenu* file = bar.addMenu(QStringLiteral("文件(&F)"));
        QAction* open = file->addAction(QStringLiteral("打开(&O)..."));
        file->addSeparator();
        QMenu* recent = file->addMenu(QStringLiteral("最近文件(&R)"));   // 排除其内容
        recent->addAction(QStringLiteral("C:/a.png"));
        QMenu* plug = bar.addMenu(QStringLiteral("插件(&P)"));
        QAction* color = plug->addAction(QStringLiteral("调色..."));
        QAction* self = plug->addAction(QStringLiteral("命令面板..."));  // 排除自身

        QHash<QAction*, QString> ids;
        ids.insert(color, QStringLiteral("com.janus.color-adjust.dialog"));
        QSet<QMenu*> exMenus{recent};
        QSet<QAction*> exActions{self};

        const auto cmds = collectCommandsFromMenuBar(&bar, ids, exMenus, exActions);
        // 期望：打开（内置/文件）+ 调色（调整）。排除最近文件项、子菜单父项、命令面板自身。
        QCOMPARE(cmds.size(), 2);
        QStringList titles;
        for (const auto& c : cmds) titles << c.title;
        QVERIFY(titles.contains(QStringLiteral("打开")));
        QVERIFY(titles.contains(QStringLiteral("调色")));
        QVERIFY(!titles.contains(QStringLiteral("命令面板")));
        for (const auto& c : cmds) {
            if (c.title == QStringLiteral("打开")) {
                QCOMPARE(c.category, QStringLiteral("文件"));
                QCOMPARE(c.id, QStringLiteral("builtin/文件/打开"));   // 内置合成 id
                QCOMPARE(c.action, open);
            } else {
                QCOMPARE(c.category, QStringLiteral("调整"));
                QCOMPARE(c.id, QStringLiteral("com.janus.color-adjust.dialog"));
            }
        }
    }
};

QTEST_MAIN(CommandPaletteTest)
#include "CommandPaletteTest.moc"
