#include "CommandPaletteModel.h"
#include "CommandPalette.h"

#include "janus/core/CoreContext.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QAction>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QDir>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
class FakeTheme : public janus::plugin::IThemeService {
public:
    janus::plugin::ThemeMode   mode()   const override { return janus::plugin::ThemeMode::Light; }
    janus::plugin::ThemeAccent accent() const override { return janus::plugin::ThemeAccent::Viewer; }
    void setMode(janus::plugin::ThemeMode) override {}
    void setAccent(janus::plugin::ThemeAccent) override {}
    QColor color(janus::plugin::ThemeToken) const override { return QColor(0x40, 0x40, 0x40); }
};
PaletteCommand mk(const QString& id, const QString& title, const QString& cat, bool en = true) {
    PaletteCommand c; c.id = id; c.title = title; c.category = cat; c.enabled = en; return c;
}
}  // namespace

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
        const auto make = [](const char* id, const QString& title) {
            PaletteCommand c;
            c.id = QString::fromLatin1(id);
            c.title = title;
            return c;
        };
        all.append(make("a", QStringLiteral("调色")));
        all.append(make("b", QStringLiteral("色调曲线")));
        all.append(make("c", QStringLiteral("裁剪")));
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

    // Codex P2 回归：父子菜单被禁用时，叶子命令应继承禁用态（不暴露为可执行）。
    void collect_disabledSubmenuPropagates() {
        QMenuBar bar;
        QMenu* file = bar.addMenu(QStringLiteral("文件(&F)"));
        QMenu* quick = file->addMenu(QStringLiteral("快速另存为(&Q)"));
        quick->setEnabled(false);                       // 子菜单禁用（QMenu widget 路径）
        QAction* png = quick->addAction(QStringLiteral("PNG"));   // 子项自身仍 enabled
        QAction* open = file->addAction(QStringLiteral("打开(&O)..."));

        const auto cmds = collectCommandsFromMenuBar(&bar, {}, {}, {});
        QCOMPARE(cmds.size(), 2);
        bool sawPng = false, sawOpen = false;
        for (const auto& c : cmds) {
            if (c.action == png)  { sawPng = true;  QVERIFY(!c.enabled); }   // 继承父菜单禁用
            if (c.action == open) { sawOpen = true; QVERIFY(c.enabled); }    // 兄弟项不受影响
        }
        QVERIFY(sawPng && sawOpen);
    }

    void appendActions_unifiesMenuAndToolbarWithStableIds() {
        QMenuBar bar;
        auto* view = bar.addMenu(QStringLiteral("视图"));
        auto* fit = view->addAction(QStringLiteral("适应窗口"));
        fit->setShortcut(QKeySequence(QStringLiteral("Ctrl+0")));
        // 同一动作出现在两个菜单，统一检索只保留一次。
        bar.addMenu(QStringLiteral("工具"))->addAction(fit);
        QAction fullscreen(QStringLiteral("全屏"));
        auto commands = collectCommandsFromMenuBar(&bar, {}, {}, {});
        QCOMPARE(commands.size(), 1);
        appendPaletteActions(commands, {
            {QStringLiteral("builtin/fit"), fit, QStringLiteral("视图"),
             QStringLiteral("适应窗口 fit window")},
            {QStringLiteral("builtin/fullscreen"), &fullscreen, QStringLiteral("视图"),
             QStringLiteral("全屏 fullscreen")},
        });
        QCOMPARE(commands.size(), 2);
        QCOMPARE(commands.first().id, QStringLiteral("builtin/fit"));
        QCOMPARE(commands.first().action, fit);
        QCOMPARE(commands.first().shortcut, fit->shortcut().toString(QKeySequence::NativeText));
        QCOMPARE(rankCommands(QStringLiteral("fit window"), commands).first().action, fit);
        QCOMPARE(rankCommands(QStringLiteral("全屏"), commands).first().action, &fullscreen);
    }

    void appendActions_keepsAncestorDisabledAndPluginCommands() {
        QMenuBar bar;
        auto* file = bar.addMenu(QStringLiteral("文件"));
        auto* output = file->addMenu(QStringLiteral("输出"));
        auto* save = output->addAction(QStringLiteral("另存为副本"));
        output->setEnabled(false);
        auto* plugin = bar.addMenu(QStringLiteral("插件"));
        auto* crop = plugin->addAction(QStringLiteral("裁剪 / 旋转工作台"));
        auto commands = collectCommandsFromMenuBar(&bar,
            {{crop, QStringLiteral("com.janus.geometry.dialog")}}, {}, {});
        appendPaletteActions(commands, {
            {QStringLiteral("builtin/saveCopy"), save, QStringLiteral("文件"),
             QStringLiteral("save copy")},
        });
        QCOMPARE(commands.size(), 2);
        QVERIFY(!commands.first().enabled);
        const auto crops = rankCommands(QStringLiteral("crop"), commands);
        QCOMPARE(crops.size(), 1);
        QCOMPARE(crops.first().action, crop);
        QCOMPARE(crops.first().id, QStringLiteral("com.janus.geometry.dialog"));
        CommandPalette pal(nullptr);
        pal.setCommands(commands);
        pal.popup();
        pal.setQueryForTest(QStringLiteral("save copy"));
        QCOMPARE(pal.commandRowCountForTest(), 0);
        output->setEnabled(true);
        QCOMPARE(pal.commandRowCountForTest(), 1);
        refreshCommandActionState(commands.first());
        QVERIFY(commands.first().enabled);
    }

    void view_tracksOriginalActionStateAndDestroyedAction() {
        CommandPalette pal(nullptr);
        auto* action = new QAction(QStringLiteral("适应窗口"));
        QList<PaletteCommand> commands;
        appendPaletteActions(commands, {
            {QStringLiteral("builtin/fit"), action, QStringLiteral("视图"),
             QStringLiteral("fit window")},
        });
        pal.setCommands(commands);
        pal.popup();
        QSignalSpy executions(&pal, &CommandPalette::commandExecuted);
        QCOMPARE(pal.commandRowCountForTest(), 1);
        action->setEnabled(false);
        QCOMPARE(pal.commandRowCountForTest(), 0);
        QVERIFY(!pal.activateCurrentForTest());
        QCOMPARE(executions.count(), 0);
        action->setEnabled(true);
        QCOMPARE(pal.commandRowCountForTest(), 1);
        action->setText(QStringLiteral("Fit Window"));
        action->setShortcut(QKeySequence(QStringLiteral("Ctrl+9")));
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("Fit Window"));
        refreshCommandActionState(commands.first());
        QCOMPARE(commands.first().shortcut, action->shortcut().toString(QKeySequence::NativeText));
        delete action;
        QVERIFY(commands.first().action.isNull());
        QCOMPARE(pal.commandRowCountForTest(), 0);
        QVERIFY(!pal.activateCurrentForTest());
        QCOMPARE(executions.count(), 0);
    }

    void view_tracksAvailabilityGuardWithoutMutatingCommand() {
        QAction original(QStringLiteral("Crop availability"));
        auto* availability = new QAction;
        availability->setEnabled(false);
        QList<PaletteCommand> commands;
        appendPaletteActions(commands, {{QStringLiteral("crop"), &original, {}, {}}});
        commands.first().enabledActions.append(availability);
        CommandPalette palette(nullptr);
        palette.setCommands(commands);
        palette.popup();
        QCOMPARE(palette.commandRowCountForTest(), 0);
        QVERIFY(original.isEnabled());
        QVERIFY(!palette.activateCurrentForTest());
        availability->setEnabled(true);
        QCOMPARE(palette.commandRowCountForTest(), 1);
        QSignalSpy originalTriggered(&original, &QAction::triggered);
        QSignalSpy guardTriggered(availability, &QAction::triggered);
        QVERIFY(palette.activateCurrentForTest());
        QCOMPARE(originalTriggered.count(), 1);
        QCOMPARE(guardTriggered.count(), 0);
        palette.popup();
        availability->setEnabled(false);
        QCOMPARE(palette.commandRowCountForTest(), 0);
        QVERIFY(!palette.activateCurrentForTest());
        QCOMPARE(originalTriggered.count(), 1);
        availability->setEnabled(true);
        QCOMPARE(palette.commandRowCountForTest(), 1);
        delete availability;
        QCOMPARE(palette.commandRowCountForTest(), 0);
        QVERIFY(original.isEnabled());
        QVERIFY(!palette.activateCurrentForTest());
        QCOMPARE(originalTriggered.count(), 1);
    }

    void view_triggersSharedCheckableActionOnce() {
        QAction fullscreen(QStringLiteral("全屏"));
        fullscreen.setCheckable(true);
        QSignalSpy triggered(&fullscreen, &QAction::triggered);
        QList<PaletteCommand> commands;
        appendPaletteActions(commands, {
            {QStringLiteral("builtin/fullscreen"), &fullscreen, QStringLiteral("视图"),
             QStringLiteral("fullscreen")},
        });
        CommandPalette pal(nullptr);
        pal.setCommands(commands);
        pal.popup();
        pal.setQueryForTest(QStringLiteral("fullscreen"));
        QVERIFY(pal.activateCurrentForTest());
        QCOMPARE(triggered.count(), 1);
        QVERIFY(fullscreen.isChecked());
    }

    // S-CMD 片1(设计 .pal-search):搜索行=20px 放大镜+「命令」accent
    // pill+Esc kbd chip;搜索框 20px 字号缩放派生;Esc 关闭语义不变。
    void view_searchRowMatchesDesign() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("PaletteRow"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme;
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
        CommandPalette pal(&ctx);
        pal.setCommands({mk("builtin/文件/打开", QStringLiteral("打开"),
                            QStringLiteral("文件"))});
        pal.popup();

        auto* icon = pal.findChild<QLabel*>(QStringLiteral("cmdPaletteSearchIcon"));
        QVERIFY(icon);
        QVERIFY(!icon->pixmap().isNull());
        QVERIFY(icon->pixmap().deviceIndependentSize().width() >= 19);
        auto* pill = pal.findChild<QLabel*>(QStringLiteral("cmdPaletteModePill"));
        QVERIFY(pill);
        QCOMPARE(pill->text(), QStringLiteral("命令"));
        auto* esc = pal.findChild<QLabel*>(QStringLiteral("cmdPaletteEscChip"));
        QVERIFY(esc);
        QCOMPARE(esc->text(), QStringLiteral("Esc"));
        auto* panel = pal.findChild<QFrame*>(QStringLiteral("cmdPalettePanel"));
        QVERIFY(panel);
        const QString ss = panel->styleSheet();
        QVERIFY(ss.contains(QStringLiteral("#cmdPaletteSearchRow{")));
        QVERIFY(ss.contains(QStringLiteral("font-size:20px")));   // 100% 缩放
        QVERIFY(ss.contains(QStringLiteral("#cmdPaletteModePill{")));
        QVERIFY(ss.contains(QStringLiteral("#cmdPaletteEscChip{")));
        // Esc 关闭语义不变(红线)。
        QTest::keyClick(pal.findChild<QLineEdit*>(
                            QStringLiteral("cmdPaletteSearch")),
                        Qt::Key_Escape);
        QVERIFY(!pal.isVisible());
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    // S-CMD 片2(设计 .pal-foot):页脚=hint kbd chips(↑↓ 导航/↵ 执行
    // /Ctrl K 唤出)+右侧计数分离;计数口径:列表态「N 条命令」,搜索
    // 无结果「0 条结果」。
    void view_footerHintChipsAndCount() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("PaletteFoot"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme;
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
        CommandPalette pal(&ctx);
        pal.setCommands({
            mk("builtin/文件/打开", QStringLiteral("打开"), QStringLiteral("文件")),
            mk("builtin/视图/放大", QStringLiteral("放大"), QStringLiteral("视图")),
            mk("builtin/视图/缩小", QStringLiteral("缩小"), QStringLiteral("视图")),
        });
        pal.popup();

        const auto chips =
            pal.findChildren<QLabel*>(QStringLiteral("cmdPaletteKeyChip"));
        QStringList t;
        for (QLabel* c : chips) t << c->text();
        for (const char* k : {"↑", "↓", "↵", "Ctrl", "K"})
            QVERIFY2(t.contains(QString::fromUtf8(k)), k);
        auto* count = pal.findChild<QLabel*>(QStringLiteral("cmdPaletteCount"));
        QVERIFY(count);
        QCOMPARE(count->text(), QStringLiteral("3 条命令"));
        pal.setQueryForTest(QStringLiteral("zzzz不可能匹配"));
        QCOMPARE(count->text(), QStringLiteral("0 条结果"));
        auto* panel = pal.findChild<QFrame*>(QStringLiteral("cmdPalettePanel"));
        const QString ss = panel->styleSheet();
        QVERIFY(ss.contains(QStringLiteral("#cmdPaletteFoot{")));
        QVERIFY(ss.contains(QStringLiteral("#cmdPaletteKeyChip{")));
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    // S-CMD 片3(设计 .pal-group/.pal-empty):分组头带 13px 分类图标;
    // 搜索无结果=34px search 大图标+居中文案的空态块(非一行小字)。
    void view_groupHeaderIconsAndEmptyState() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("PaletteGroup"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme;
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
        CommandPalette pal(&ctx);
        pal.setCommands({
            mk("builtin/文件/打开", QStringLiteral("打开"), QStringLiteral("文件")),
            mk("com.janus.color-adjust.dialog", QStringLiteral("调色"),
               QStringLiteral("调整")),
        });
        pal.popup();

        auto* list = pal.findChild<QListWidget*>(QStringLiteral("cmdPaletteList"));
        QVERIFY(list);
        int headersWithIcon = 0;
        for (int i = 0; i < list->count(); ++i) {
            QListWidgetItem* it = list->item(i);
            if ((it->flags() & Qt::ItemIsSelectable) || it->text().isEmpty())
                continue;
            if (!qvariant_cast<QPixmap>(it->data(Qt::DecorationRole)).isNull())
                ++headersWithIcon;
        }
        QVERIFY2(headersWithIcon >= 2, "分组头未携分类图标");

        pal.setQueryForTest(QStringLiteral("zzz不可能匹配"));
        QCOMPARE(pal.commandRowCountForTest(), 0);
        bool bigEmptyIcon = false, hasCopy = false;
        for (int i = 0; i < list->count(); ++i) {
            QListWidgetItem* it = list->item(i);
            if (it->flags() & Qt::ItemIsSelectable) continue;
            const QPixmap pm =
                qvariant_cast<QPixmap>(it->data(Qt::DecorationRole));
            if (!pm.isNull() && pm.deviceIndependentSize().width() >= 30)
                bigEmptyIcon = true;
            if (it->text().contains(QStringLiteral("没有匹配"))) hasCopy = true;
        }
        QVERIFY2(bigEmptyIcon, "空态未渲 34px search 大图标");
        QVERIFY(hasCopy);
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    // S-CMD 片4:快捷键 NativeText 逐键拆分(设计 kbd per-key chip)。
    void splitShortcutKeys_cases() {
        QCOMPARE(splitShortcutKeys(QStringLiteral("Ctrl+Shift+O")),
                 (QStringList{QStringLiteral("Ctrl"), QStringLiteral("Shift"),
                              QStringLiteral("O")}));
        QCOMPARE(splitShortcutKeys(QStringLiteral("Ctrl++")),
                 (QStringList{QStringLiteral("Ctrl"), QStringLiteral("+")}));
        QCOMPARE(splitShortcutKeys(QStringLiteral("+")),
                 QStringList{QStringLiteral("+")});
        QCOMPARE(splitShortcutKeys(QStringLiteral("F11")),
                 QStringList{QStringLiteral("F11")});
        QVERIFY(splitShortcutKeys(QString()).isEmpty());
        // 复核中2:本地化键名含尾部 '+'(小键盘加号)与多段 chord 序列。
        QCOMPARE(splitShortcutKeys(QStringLiteral("Ctrl+Num +")),
                 (QStringList{QStringLiteral("Ctrl"), QStringLiteral("Num +")}));
        // 确认轮低2:chord 之间带「, 」分隔标记(delegate 画纯文本逗号)。
        QCOMPARE(splitShortcutKeys(QStringLiteral("Ctrl+K, Ctrl+C")),
                 (QStringList{QStringLiteral("Ctrl"), QStringLiteral("K"),
                              QStringLiteral(", "), QStringLiteral("Ctrl"),
                              QStringLiteral("C")}));
    }

    // S-CMD 片4:行高 fontMetrics 派生(大字体不裁切)+ hover 即选中
    // (设计单态模型;换选不滚动,键盘导航滚动语义不变)。
    void view_rowMetricsFollowFontAndHoverSelects() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("PaletteRowFm"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme;
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
        CommandPalette pal(&ctx);
        auto c1 = mk("builtin/文件/打开", QStringLiteral("打开"),
                     QStringLiteral("文件"));
        c1.shortcut = QStringLiteral("Ctrl+Shift+O");
        auto c2 = mk("builtin/视图/放大", QStringLiteral("放大"),
                     QStringLiteral("视图"));
        pal.setCommands({c1, c2});
        pal.resize(800, 600);
        pal.popup();
        auto* list = pal.findChild<QListWidget*>(QStringLiteral("cmdPaletteList"));
        QVERIFY(list);
        const auto firstCmdRow = [list]() -> QListWidgetItem* {
            for (int i = 0; i < list->count(); ++i)
                if (list->item(i)->flags() & Qt::ItemIsSelectable)
                    return list->item(i);
            return nullptr;
        };
        QListWidgetItem* row = firstCmdRow();
        QVERIFY(row);
        const int h0 = list->visualItemRect(row).height();
        QVERIFY(h0 >= 44);
        // 字体放大 1.8× 后重建:行高须随度量长。
        QFont big = list->font();
        big.setPointSizeF(big.pointSizeF() * 1.8);
        list->setFont(big);
        pal.setQueryForTest(QStringLiteral("打"));
        row = firstCmdRow();
        QVERIFY(row);
        QVERIFY2(list->visualItemRect(row).height() > h0, "行高未随字体度量长");

        // hover 即选中:回空查询,悬停第二可选行 → 选中且不滚动。
        pal.setQueryForTest(QString());
        QList<QListWidgetItem*> rows;
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->flags() & Qt::ItemIsSelectable)
                rows << list->item(i);
        QVERIFY(rows.size() >= 2);
        QCOMPARE(list->currentItem(), rows.at(0));
        // B10-01 功能组卡片让列表变高,首行选中时可能已滚动一点;契约是悬停换选不再滚。
        const int scrollBefore = list->verticalScrollBar()->value();
        const QPoint pt = list->visualItemRect(rows.at(1)).center();
        QMouseEvent mv(QEvent::MouseMove, QPointF(pt), QPointF(pt),
                       list->viewport()->mapToGlobal(pt), Qt::NoButton,
                       Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(list->viewport(), &mv);
        QCOMPARE(list->currentItem(), rows.at(1));
        QCOMPARE(list->verticalScrollBar()->value(), scrollBefore);   // 换选不滚动
        // 复核低1:hover 换选保存并恢复原 autoScroll(不改写复用态)。
        list->setAutoScroll(false);
        const QPoint pt0 = list->visualItemRect(rows.at(0)).center();
        QMouseEvent mv0(QEvent::MouseMove, QPointF(pt0), QPointF(pt0),
                        list->viewport()->mapToGlobal(pt0), Qt::NoButton,
                        Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(list->viewport(), &mv0);
        QCOMPARE(list->currentItem(), rows.at(0));
        QVERIFY(!list->hasAutoScroll());
        list->setAutoScroll(true);

        // 复核中4:窄面板页脚按序折叠 hint(计数恒在,「唤出」先隐)。
        const auto hints =
            pal.findChildren<QWidget*>(QStringLiteral("cmdPaletteHint"));
        QCOMPARE(hints.size(), 3);
        pal.resize(320, 600);
        QCoreApplication::processEvents();
        QVERIFY(!hints.last()->isVisible());   // 唤出被折叠
        auto* count = pal.findChild<QLabel*>(QStringLiteral("cmdPaletteCount"));
        QVERIFY(count->isVisible());           // 计数恒在
        pal.resize(1000, 600);
        QCoreApplication::processEvents();
        for (QWidget* h : hints) QVERIFY(h->isVisible());   // 宽面板全回
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    // S-CMD 收口:三态门控快照(JANUS_SNAP_DIR)——真主题色+真全局 QSS。
    void paletteSnapshot() {
        const QByteArray snap = qgetenv("JANUS_SNAP_DIR");
        if (snap.isEmpty()) QSKIP("设 JANUS_SNAP_DIR 输出快照");
        class RealTheme : public FakeTheme {
        public:
            QColor color(janus::plugin::ThemeToken t) const override {
                return janus::uikit::tokenColor(t,
                                               janus::plugin::ThemeMode::Light);
            }
        };
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("PaletteSnap"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        RealTheme real;
        ctx.services()->registerService<janus::plugin::IThemeService>(&real);
        const QString prevQss = qApp->styleSheet();
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(
            janus::plugin::ThemeMode::Light,
            janus::plugin::ThemeAccent::Viewer, 100));
        const auto restore = qScopeGuard([&ctx, prevQss] {
            qApp->setStyleSheet(prevQss);
            ctx.services()->unregisterService<janus::plugin::IThemeService>();
        });

        CommandPalette pal(&ctx);
        auto c1 = mk("builtin/文件/打开", QStringLiteral("打开"),
                     QStringLiteral("文件"));
        c1.shortcut = QStringLiteral("Ctrl+O");
        auto c2 = mk("builtin/视图/适应窗口", QStringLiteral("适应窗口"),
                     QStringLiteral("视图"));
        c2.shortcut = QStringLiteral("Ctrl+0");
        auto c3 = mk("com.janus.color-adjust.dialog", QStringLiteral("调色"),
                     QStringLiteral("调整"));
        c3.pluginCode = QStringLiteral("P11");
        auto c4 = mk("com.janus.crop.dialog", QStringLiteral("裁剪 / 旋转"),
                     QStringLiteral("几何变换"));
        c4.pluginCode = QStringLiteral("P13");
        c4.shortcut = QStringLiteral("Ctrl+Shift+X");
        pal.setCommands({c1, c2, c3, c4});
        pal.setRecentIds({QStringLiteral("com.janus.color-adjust.dialog")});
        pal.resize(920, 640);
        pal.popup();

        const QString dir = QString::fromLocal8Bit(snap);
        QVERIFY2(QDir().mkpath(dir), qPrintable(dir));
        QVERIFY(pal.grab().save(dir + QStringLiteral("/s_cmd_groups.png")));
        pal.setQueryForTest(QStringLiteral("调"));
        QVERIFY(pal.grab().save(dir + QStringLiteral("/s_cmd_query.png")));
        pal.setQueryForTest(QStringLiteral("zzz无匹配"));
        QVERIFY(pal.grab().save(dir + QStringLiteral("/s_cmd_empty.png")));
    }

    void view_emptyQueryGroupsAndRecent() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Palette"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme;
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);

        CommandPalette pal(&ctx);
        QList<PaletteCommand> cmds{
            mk("builtin/文件/打开", QStringLiteral("打开"), QStringLiteral("文件")),
            mk("com.janus.color-adjust.dialog", QStringLiteral("调色"), QStringLiteral("调整")),
            mk("com.janus.geometry.rotate90", QStringLiteral("向右旋转"), QStringLiteral("几何变换")),
        };
        pal.setCommands(cmds);
        pal.setRecentIds({QStringLiteral("com.janus.color-adjust.dialog")});
        pal.popup();

        QCOMPARE(pal.commandRowCountForTest(), 4);   // 最近(1) + 文件(1)+几何(1)+调整(1)
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("调色"));  // 最近置顶 → 首个可选
        QVERIFY(pal.rowCountForTest() > 4);          // 含分组头
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    void view_queryFiltersAndHighlights() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Palette"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme; ctx.services()->registerService<janus::plugin::IThemeService>(&theme);

        CommandPalette pal(&ctx);
        pal.setCommands({
            mk("a", QStringLiteral("调色"), QStringLiteral("调整")),
            mk("b", QStringLiteral("裁剪"), QStringLiteral("几何变换")),
        });
        pal.popup();
        pal.setQueryForTest(QStringLiteral("调"));
        QCOMPARE(pal.commandRowCountForTest(), 1);
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("调色"));
        pal.setQueryForTest(QStringLiteral("zzz"));
        QCOMPARE(pal.commandRowCountForTest(), 0);   // 空态
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    void view_disabledSkippedAndExecuteFires() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Palette"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme; ctx.services()->registerService<janus::plugin::IThemeService>(&theme);

        QAction act(QStringLiteral("调色"));
        int fired = 0;
        QObject::connect(&act, &QAction::triggered, [&fired] { ++fired; });

        PaletteCommand enabled = mk("a", QStringLiteral("调色"), QStringLiteral("调整"), true);
        enabled.action = &act;
        PaletteCommand disabled = mk("b", QStringLiteral("属性"), QStringLiteral("文件"), false);

        CommandPalette pal(&ctx);
        pal.setCommands({disabled, enabled});   // disabled 在前，验证首选跳到 enabled
        pal.popup();
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("调色"));   // 禁用项被跳过

        QSignalSpy spy(&pal, &CommandPalette::commandExecuted);
        QVERIFY(pal.activateCurrentForTest());
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().first().toString(), QStringLiteral("a"));
        QCOMPARE(fired, 1);                       // 底层 QAction 被 trigger
        QVERIFY(!pal.isVisible());                // 执行后关闭
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    // Codex P2 回归：点击分组头/非命令行不得误触发当前选中命令。
    void view_clickHeaderDoesNotExecute() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Palette"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme; ctx.services()->registerService<janus::plugin::IThemeService>(&theme);

        QAction act(QStringLiteral("调色"));
        PaletteCommand enabled = mk("a", QStringLiteral("调色"), QStringLiteral("调整"), true);
        enabled.action = &act;

        CommandPalette pal(&ctx);
        pal.setCommands({enabled});
        pal.popup();
        // 空查询：row 0 是分组头「调整」，row 1 是命令「调色」（当前选中）。
        QVERIFY(pal.currentTitleForTest() == QStringLiteral("调色"));

        QSignalSpy spy(&pal, &CommandPalette::commandExecuted);
        pal.activateRowForTest(0);                // 点分组头
        QCOMPARE(spy.count(), 0);                 // 不执行
        QVERIFY(pal.isVisible());                 // 不关闭

        pal.activateRowForTest(1);                // 点命令行
        QCOMPARE(spy.count(), 1);                 // 执行被点项
        QVERIFY(!pal.isVisible());
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    // P22 检索增强:拼音/英文/插件码经 keywords 命中(palette.js 语义)。
    void keywordsAndPluginCodeSearchable() {
        using janus::ui::fuzzyScore;
        // 三参:hay = title + ' ' + kw。
        QVERIFY(fuzzyScore(QStringLiteral("tiaose"), QStringLiteral("调色"),
                           QStringLiteral("color adjust tiaose curves")) > 0);
        QVERIFY(fuzzyScore(QStringLiteral("crop"), QStringLiteral("裁剪旋转"),
                           QStringLiteral("crop rotate caijian")) > 0);
        QVERIFY(fuzzyScore(QStringLiteral("shuiyin"), QStringLiteral("添加水印"),
                           QStringLiteral("watermark shuiyin P16")) > 0);
        QVERIFY(fuzzyScore(QStringLiteral("P16"), QStringLiteral("添加水印"),
                           QStringLiteral("watermark shuiyin P16")) > 0);
        // 无关键词回退纯标题(三参与双参严格等价)。
        QCOMPARE(fuzzyScore(QStringLiteral("调"), QStringLiteral("调色"),
                            QString()),
                 fuzzyScore(QStringLiteral("调"), QStringLiteral("调色")));
        QVERIFY(fuzzyScore(QStringLiteral("xyz"), QStringLiteral("调色"),
                           QString()) < 0);
        // palette.js 权重:title 命中恒压过 kw 命中。
        const int byTitle = fuzzyScore(QStringLiteral("调色"),
                                       QStringLiteral("调色"),
                                       QStringLiteral("kw"));
        QCOMPARE(byTitle, 1000);                          // title 前缀
        const int byKw = fuzzyScore(QStringLiteral("tiaose"),
                                    QStringLiteral("调色"),
                                    QStringLiteral("color tiaose"));
        // hay="调色 color tiaose",idx("tiaose")=9 → 500-9=491(<800 档)。
        QCOMPARE(byKw, 491);
        // hay 子序列 → 200("cl" 在 "color" 中非连续)。
        QCOMPARE(fuzzyScore(QStringLiteral("cl"), QStringLiteral("调色"),
                            QStringLiteral("color")),
                 200);
    }
    void designMetaTableResolves() {
        QString kw, code;
        janus::ui::designMetaFor(QStringLiteral("调色"), &kw, &code);
        QCOMPARE(code, QStringLiteral("P13"));
        QVERIFY(kw.contains(QStringLiteral("tiaose")));
        janus::ui::designMetaFor(QStringLiteral("添加水印"), &kw, &code);
        QCOMPARE(code, QStringLiteral("P16"));
        janus::ui::designMetaFor(QStringLiteral("抠图 / 移除背景"), &kw, &code);
        QCOMPARE(code, QStringLiteral("P82"));
        QVERIFY(kw.contains(QStringLiteral("koutu")));
        janus::ui::designMetaFor(QStringLiteral("不存在的命令"), &kw, &code);
        QVERIFY(kw.isEmpty());
        QVERIFY(code.isEmpty());
    }
    void rankUsesKeywords() {
        using janus::ui::PaletteCommand;
        PaletteCommand tint;
        tint.id = QStringLiteral("com.janus.color-adjust.dialog");
        tint.title = QStringLiteral("调色");
        tint.keywords = QStringLiteral("color adjust tiaose curves");
        tint.pluginCode = QStringLiteral("P13");
        PaletteCommand other;
        other.id = QStringLiteral("builtin/x/y");
        other.title = QStringLiteral("打开");
        const auto ranked = janus::ui::rankCommands(
            QStringLiteral("tiaose"), {other, tint});
        QCOMPARE(ranked.size(), 1);
        QCOMPARE(ranked.first().title, QStringLiteral("调色"));
        // 插件码也可搜,且命中项正确。
        const auto byCode = janus::ui::rankCommands(
            QStringLiteral("P13"), {other, tint});
        QCOMPARE(byCode.size(), 1);
        QCOMPARE(byCode.first().title, QStringLiteral("调色"));
    }
    void designMetaMatchesRealCleanedTitles() {
        // 真实清洗标题样本(Codex review:表 key 与实际命令对齐)。
        QString kw, code;
        janus::ui::designMetaFor(QStringLiteral("标注：矩形（框选）"), &kw, &code);
        QCOMPARE(code, QStringLiteral("P17"));
        janus::ui::designMetaFor(QStringLiteral("裁剪 / 旋转工作台"), &kw, &code);
        QCOMPARE(code, QStringLiteral("P11"));
        janus::ui::designMetaFor(QStringLiteral("幻灯片放映"), &kw, &code);
        QVERIFY(kw.contains(QStringLiteral("slideshow")));
        janus::ui::designMetaFor(
            QStringLiteral("放大镜（按住左键，M 开关）"), &kw, &code);
        QCOMPARE(code, QStringLiteral("P21"));
    }

    void multiInstanceThemesAreIsolated() {
        class ParamTheme final : public janus::plugin::IThemeService {
        public:
            ParamTheme(janus::plugin::ThemeMode m, QColor c) : m_mode(m), m_color(c) {}
            janus::plugin::ThemeMode mode() const override { return m_mode; }
            janus::plugin::ThemeAccent accent() const override { return janus::plugin::ThemeAccent::Viewer; }
            void setMode(janus::plugin::ThemeMode) override {}
            void setAccent(janus::plugin::ThemeAccent) override {}
            QColor color(janus::plugin::ThemeToken) const override { return m_color; }
        private:
            janus::plugin::ThemeMode m_mode;
            QColor m_color;
        };

        janus::base::ConfigStore cfgA(QStringLiteral("JanusPicTest"), QStringLiteral("PalIsoA"));
        janus::base::ConfigStore cfgB(QStringLiteral("JanusPicTest"), QStringLiteral("PalIsoB"));
        janus::core::CoreContext ctxA(&janus::base::Logger::instance(), &cfgA);
        janus::core::CoreContext ctxB(&janus::base::Logger::instance(), &cfgB);
        ParamTheme darkTheme(janus::plugin::ThemeMode::Dark, QColor(0x11, 0x22, 0x33));
        ParamTheme lightTheme(janus::plugin::ThemeMode::Light, QColor(0xdd, 0xee, 0xff));
        ctxA.services()->registerService<janus::plugin::IThemeService>(&darkTheme);
        ctxB.services()->registerService<janus::plugin::IThemeService>(&lightTheme);

        QWidget hostA; hostA.resize(900, 600);
        QWidget hostB; hostB.resize(900, 600);
        CommandPalette palA(&ctxA, &hostA);
        CommandPalette palB(&ctxB, &hostB);

        const QList<PaletteCommand> cmds = {
            mk(QStringLiteral("a.one"), QStringLiteral("Alpha Command"), QStringLiteral("Files")),
            mk(QStringLiteral("a.two"), QStringLiteral("Beta Command"), QStringLiteral("View")),
        };
        palA.setCommands(cmds);
        palB.setCommands(cmds);

        palA.popup();
        const QColor darkAccent = palA.colorsForTest().accent;
        const QColor darkText = palA.colorsForTest().text;

        palB.popup();
        const QColor lightAccent = palB.colorsForTest().accent;
        const QColor lightText = palB.colorsForTest().text;

        // Second instance applying Light theme must NOT mutate first instance's m_colors.
        QCOMPARE(palA.colorsForTest().accent, darkAccent);
        QCOMPARE(palA.colorsForTest().text, darkText);
        QCOMPARE(palA.colorsForTest().text, QColor(0x11, 0x22, 0x33));
        QCOMPARE(palB.colorsForTest().text, QColor(0xdd, 0xee, 0xff));
        QVERIFY(darkText != lightText);
        QVERIFY(darkAccent != lightAccent);

        ctxA.services()->unregisterService<janus::plugin::IThemeService>();
        ctxB.services()->unregisterService<janus::plugin::IThemeService>();
    }

    void largeListAndIndexRankingScale() {
        QList<PaletteCommand> cmds;
        cmds.reserve(2000);
        QStringList recents;
        for (int i = 0; i < 2000; ++i) {
            PaletteCommand c;
            c.id = QStringLiteral("cmd.%1").arg(i);
            c.title = QStringLiteral("Command Item %1").arg(i);
            c.category = (i % 2 == 0) ? QStringLiteral("Files") : QStringLiteral("View");
            c.keywords = QStringLiteral("kw_%1 batch_entry").arg(i);
            cmds.append(c);
            if (i < 30) recents.append(c.id);
        }

        const QList<int> rankedIdx = janus::ui::rankCommandIndices(QStringLiteral("Item 1999"), cmds);
        const QList<PaletteCommand> rankedCmds = janus::ui::rankCommands(QStringLiteral("Item 1999"), cmds);
        QCOMPARE(rankedIdx.size(), rankedCmds.size());
        QVERIFY(!rankedIdx.isEmpty());
        QCOMPARE(cmds.at(rankedIdx.first()).id, rankedCmds.first().id);
        QCOMPARE(rankedCmds.first().id, QStringLiteral("cmd.1999"));

        const QList<int> nearIdx = janus::ui::nearCommandIndices(QStringLiteral("Comand Item 42"), cmds, 6);
        const QList<PaletteCommand> nearCmds = janus::ui::nearCommands(QStringLiteral("Comand Item 42"), cmds, 6);
        QCOMPARE(nearIdx.size(), nearCmds.size());
        for (int k = 0; k < nearIdx.size(); ++k)
            QCOMPARE(cmds.at(nearIdx.at(k)).id, nearCmds.at(k).id);

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PalScale"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        QWidget host;
        host.resize(1000, 700);
        CommandPalette pal(&ctx, &host);
        pal.setCommands(cmds);
        pal.setRecentIds(recents);
        pal.popup();
        QVERIFY(pal.commandRowCountForTest() >= 2000);

        pal.setQueryForTest(QStringLiteral("Item 1999"));
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("Command Item 1999"));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(CommandPalette, CommandPaletteTest)
#include "CommandPaletteTest.moc"
