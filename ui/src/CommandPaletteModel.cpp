#include "CommandPaletteModel.h"

#include <QAction>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QRegularExpression>

#include <algorithm>

namespace janus::ui {

int fuzzyScore(const QString& query, const QString& title) {
    const QString q = query.trimmed().toLower();
    if (q.isEmpty()) return 0;
    const QString t = title.toLower();
    if (t.startsWith(q)) return 1000;
    const int idx = t.indexOf(q);
    if (idx >= 0) return 800 - idx;
    int qi = 0;
    for (int i = 0; i < t.size() && qi < q.size(); ++i)
        if (t.at(i) == q.at(qi)) ++qi;
    return qi == q.size() ? 200 : -1;
}

QList<PaletteCommand> rankCommands(const QString& query, const QList<PaletteCommand>& all) {
    QList<QPair<int, PaletteCommand>> scored;
    scored.reserve(all.size());
    for (const auto& c : all) {
        const int s = fuzzyScore(query, c.title);
        if (s >= 0) scored.append({s, c});
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    QList<PaletteCommand> out;
    out.reserve(scored.size());
    for (const auto& p : scored) out.append(p.second);
    return out;
}

QString mapCategory(const QString& id, const QString& fallbackMenuTitle) {
    struct Rule { const char* prefix; const char* cat; };
    static const Rule kRules[] = {
        {"com.janus.geometry",     "几何变换"},
        {"com.janus.color-adjust", "调整"},
        {"com.janus.resize",       "调整"},
        {"com.janus.filters",      "调整"},
        {"com.janus.auto-enhance", "调整"},
        {"com.janus.mosaic",       "标注 · 修饰"},
        {"com.janus.watermark",    "标注 · 修饰"},
        {"com.janus.frame",        "标注 · 修饰"},
        {"com.janus.annotation",   "标注 · 修饰"},
        {"com.janus.redeye",       "标注 · 修饰"},
        {"com.janus.favorites",    "工具"},
        {"com.janus.keybindings",  "工具"},
        {"com.janus.magnifier",    "工具"},
        {"com.janus.sorting",      "工具"},
    };
    for (const auto& r : kRules)
        if (id.startsWith(QLatin1String(r.prefix)))
            return QString::fromUtf8(r.cat);
    return fallbackMenuTitle;
}

QStringList pushRecent(QStringList mru, const QString& id, int cap) {
    if (id.isEmpty()) return mru;
    mru.removeAll(id);
    mru.prepend(id);
    while (mru.size() > cap) mru.removeLast();
    return mru;
}

QString cleanCommandTitle(const QString& raw) {
    QString s = raw;
    // 去 CJK 风格助记符整组 "(&O)"（中文 Qt 应用惯例：标题(&X)）。
    static const QRegularExpression kCjkMnemonic(QStringLiteral("\\(&.\\)"));
    s.remove(kCjkMnemonic);
    // 去 latin 内联助记符的单个 &（保留 "&&" 字面量）。
    QString out;
    out.reserve(s.size());
    for (int i = 0; i < s.size(); ++i) {
        if (s.at(i) == QLatin1Char('&')) {
            if (i + 1 < s.size() && s.at(i + 1) == QLatin1Char('&')) { out += QLatin1Char('&'); ++i; }
            continue;
        }
        out += s.at(i);
    }
    out = out.trimmed();
    while (out.endsWith(QStringLiteral("..."))) out.chop(3);
    while (out.endsWith(QChar(0x2026))) out.chop(1);   // …
    return out.trimmed();
}

namespace {
void collectFromMenu(QMenu* menu, const QString& topTitle, bool ancestorEnabled,
                     const QHash<QAction*, QString>& idByAction,
                     const QSet<QMenu*>& excludeMenus,
                     const QSet<QAction*>& excludeActions,
                     QList<PaletteCommand>& out) {
    const auto actions = menu->actions();
    for (QAction* a : actions) {
        if (a->isSeparator()) continue;
        if (excludeActions.contains(a)) continue;
        if (QMenu* sub = a->menu()) {
            if (excludeMenus.contains(sub)) continue;
            // 子菜单禁用态传播给后代：菜单 action 与 QMenu widget 任一禁用即视为禁用
            // （MainWindow 用 QMenu::setEnabled，如未开图时的「快速另存为」）。
            const bool subEnabled = ancestorEnabled && a->isEnabled() && sub->isEnabled();
            collectFromMenu(sub, topTitle, subEnabled, idByAction, excludeMenus, excludeActions, out);
            continue;   // 子菜单父项本身不作命令
        }
        PaletteCommand c;
        c.title = cleanCommandTitle(a->text());
        if (c.title.isEmpty()) continue;
        const auto it = idByAction.constFind(a);
        c.id = (it != idByAction.constEnd())
                   ? it.value()
                   : QStringLiteral("builtin/%1/%2").arg(topTitle, c.title);
        c.category = mapCategory(c.id, topTitle);
        c.shortcut = a->shortcut().toString(QKeySequence::NativeText);
        c.enabled  = ancestorEnabled && a->isEnabled();
        c.action   = a;
        out.append(c);
    }
}
}  // namespace

QList<PaletteCommand> collectCommandsFromMenuBar(
    QMenuBar* bar,
    const QHash<QAction*, QString>& idByAction,
    const QSet<QMenu*>& excludeMenus,
    const QSet<QAction*>& excludeActions) {
    QList<PaletteCommand> out;
    if (!bar) return out;
    const auto tops = bar->actions();
    for (QAction* topAct : tops) {
        QMenu* top = topAct->menu();
        if (!top || excludeMenus.contains(top)) continue;
        const QString topTitle = cleanCommandTitle(topAct->text());
        collectFromMenu(top, topTitle, topAct->isEnabled() && top->isEnabled(),
                        idByAction, excludeMenus, excludeActions, out);
    }
    return out;
}

}  // namespace janus::ui
