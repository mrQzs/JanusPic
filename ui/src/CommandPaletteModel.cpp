#include "CommandPaletteModel.h"
#include <QCoreApplication>
#include <QAction>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <iterator>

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


namespace {

// palette.js CMDS 转录：清洗标题 → {关键词, 插件码}。
struct DesignMeta { const char* titleId; const char* kw; const char* code; };
const DesignMeta kDesignMeta[] = {
    {QT_TRID_NOOP("打开"), "open file dakai", ""},
    {QT_TRID_NOOP("打开文件夹"), "open folder wenjianjia", ""},
    {QT_TRID_NOOP("浏览历史"), "history lishi recent", ""},
    {QT_TRID_NOOP("属性"), "properties exif shuxing", ""},
    {QT_TRID_NOOP("安全另存为"), "save export anquan lingcun", ""},
    {QT_TRID_NOOP("快速另存为 PNG"), "save png kuaisu", ""},
    {QT_TRID_NOOP("快速另存为 JPG"), "save jpg kuaisu", ""},
    {QT_TRID_NOOP("适应窗口"), "fit shiying", ""},
    {QT_TRID_NOOP("实际大小"), "actual shiji 100", ""},
    {QT_TRID_NOOP("放大"), "zoom in fangda", ""},
    {QT_TRID_NOOP("缩小"), "zoom out suoxiao", ""},
    {QT_TRID_NOOP("向右旋转 90°"), "rotate right xuanzhuan", ""},
    {QT_TRID_NOOP("向左旋转 90°"), "rotate left xuanzhuan", ""},
    {QT_TRID_NOOP("水平翻转"), "flip horizontal fanzhuan", ""},
    {QT_TRID_NOOP("垂直翻转"), "flip vertical fanzhuan", ""},
    {QT_TRID_NOOP("上一张"), "previous shangyizhang", ""},
    {QT_TRID_NOOP("下一张"), "next xiayizhang", ""},
    {QT_TRID_NOOP("缩略图栏"), "thumbnails suolvetu", ""},
    {QT_TRID_NOOP("图像信息 HUD"), "hud info tuxiang xinxi", ""},
    {QT_TRID_NOOP("颜色拾取"), "color picker quse", ""},
    {QT_TRID_NOOP("鸟瞰图"), "aerial navigator niaokan", ""},
    {QT_TRID_NOOP("全屏"), "fullscreen quanping", ""},
    {QT_TRID_NOOP("查找文件名"), "find search chazhao", ""},
    {QT_TRID_NOOP("旋转 180°"), "rotate 180", "P11"},
    {QT_TRID_NOOP("任意角度旋转"), "rotate angle renyi", "P11"},
    {QT_TRID_NOOP("裁剪旋转"), "crop rotate caijian", "P11"},
    {QT_TRID_NOOP("无损旋转 JPEG"), "lossless rotate wusun jpeg", "P11"},
    {QT_TRID_NOOP("调色"), "color adjust tiaose curves", "P13"},
    {QT_TRID_NOOP("调整尺寸"), "resize scale suofang tiaozheng chicun", "P12"},
    {QT_TRID_NOOP("滤镜库"), "filter lut lvjing cube", "P19"},
    {QT_TRID_NOOP("自动白平衡（灰世界）"), "auto white balance baipingheng", "P14"},
    {QT_TRID_NOOP("自动增强"), "auto enhance zengqiang retinex clahe", "P14"},
    {QT_TRID_NOOP("抠图 / 移除背景"),
     "cutout remove background matting koutu qubeijing", "P82"},
    {QT_TRID_NOOP("马赛克工作台"), "mosaic masaike", "P15"},
    {QT_TRID_NOOP("添加水印"), "watermark shuiyin", "P16"},
    {QT_TRID_NOOP("加边框"), "border frame biankuang", "P18"},
    {QT_TRID_NOOP("标注工作台"), "annotate biaozhu", "P17"},
    {QT_TRID_NOOP("标注：矩形"), "annotate rect biaozhu", "P17"},
    {QT_TRID_NOOP("标注：箭头"), "annotate arrow biaozhu", "P17"},
    {QT_TRID_NOOP("标注：文字（框选定位）"), "annotate text biaozhu", "P17"},
    {QT_TRID_NOOP("红眼消除"), "red eye hongyan", "P20"},
    {QT_TRID_NOOP("收藏 / 取消收藏"), "favorite star shoucang", "P02"},
    {QT_TRID_NOOP("收藏夹"), "favorites shoucangjia", "P02"},
    {QT_TRID_NOOP("快捷键管理器"), "shortcut keymap kuaijiejian", "P08"},
    {QT_TRID_NOOP("全屏放大镜"), "magnifier loupe fangdajing", "P21"},
    {QT_TRID_NOOP("格式转换 / RAW 冲洗"), "convert raw geshi zhuanhuan", "P22"},
    {QT_TRID_NOOP("批量处理"), "batch pipeline piliang chuli", "P20"},
    {QT_TRID_NOOP("设置"), "settings shezhi preferences", ""},
    {QT_TRID_NOOP("插件中心"), "plugin manager chajian", ""},
    {QT_TRID_NOOP("关于 JanusPic"), "about guanyu", ""},
    // —— 真实菜单/插件标题别名(cleanCommandTitle 后精确匹配) ——
    {QT_TRID_NOOP("插件管理"), "plugin manager chajian", ""},
    {QT_TRID_NOOP("浏览"), "browse liulan folder", ""},
    {QT_TRID_NOOP("快速另存为 WebP"), "save webp kuaisu", ""},
    {QT_TRID_NOOP("快速另存为 TIFF"), "save tiff kuaisu", ""},
    {QT_TRID_NOOP("打印"), "print dayin", ""},
    {QT_TRID_NOOP("退出"), "quit exit tuichu", ""},
    {QT_TRID_NOOP("第一张"), "first diyizhang", ""},
    {QT_TRID_NOOP("最后一张"), "last zuihouyizhang", ""},
    {QT_TRID_NOOP("悬浮工具栏"), "float toolbar xuanfu", ""},
    {QT_TRID_NOOP("图像信息"), "hud info tuxiang xinxi", ""},
    {QT_TRID_NOOP("信息浮层"), "hud info overlay tuxiang xinxi fuceng", ""},
    {QT_TRID_NOOP("幻灯片放映"), "slideshow huandengpian", ""},
    {QT_TRID_NOOP("对比选片"), "compare cull duibi xuanpian", ""},
    {QT_TRID_NOOP("双页阅读"), "dual page shuangye yuedu", ""},
    {QT_TRID_NOOP("关于"), "about guanyu", ""},
    {QT_TRID_NOOP("标注：矩形（框选）"), "annotate rect biaozhu", "P17"},
    {QT_TRID_NOOP("标注：椭圆（框选）"), "annotate ellipse biaozhu", "P17"},
    {QT_TRID_NOOP("标注：箭头（框选）"), "annotate arrow biaozhu", "P17"},
    {QT_TRID_NOOP("标注：直线（框选）"), "annotate line biaozhu", "P17"},
    {QT_TRID_NOOP("撤销/重做标注"), "undo redo annotate biaozhu", "P17"},
    {QT_TRID_NOOP("裁剪 / 旋转工作台"), "crop rotate caijian xuanzhuan", "P11"},
    {QT_TRID_NOOP("撤销/重做变换"), "undo redo transform bianhuan", "P11"},
    {QT_TRID_NOOP("无损旋转 JPEG：右转 90°（文件）"), "lossless rotate wusun jpeg", "P11"},
    {QT_TRID_NOOP("无损旋转 JPEG：左转 90°（文件）"), "lossless rotate wusun jpeg", "P11"},
    {QT_TRID_NOOP("无损旋转 JPEG：180°（文件）"), "lossless rotate wusun jpeg", "P11"},
    {QT_TRID_NOOP("放大镜（按住左键，M 开关）"), "magnifier loupe fangdajing", "P21"},
    {QT_TRID_NOOP("马赛克：像素块（框选）"), "mosaic pixel masaike", "P15"},
    {QT_TRID_NOOP("马赛克：高斯模糊（框选）"), "mosaic blur gaussian masaike", "P15"},
    {QT_TRID_NOOP("马赛克：黑块（框选）"), "mosaic black masaike", "P15"},
    {QT_TRID_NOOP("撤销/重做马赛克"), "undo redo mosaic masaike", "P15"},
    {QT_TRID_NOOP("红眼消除（框选眼睛）"), "red eye hongyan", "P20"},
    {QT_TRID_NOOP("撤销/重做红眼消除"), "undo redo red eye hongyan", "P20"},
    {QT_TRID_NOOP("提取文字（OCR）…"), "ocr extract text tiqu wenzi", ""},
    {QT_TRID_NOOP("撤销"), "undo chexiao", ""},
    {QT_TRID_NOOP("重做"), "redo chongzuo", ""},
    {QT_TRID_NOOP("复制图像"), "copy image fuzhi tuxiang", ""},
    {QT_TRID_NOOP("复制文件"), "copy file fuzhi wenjian", ""},
    {QT_TRID_NOOP("粘贴"), "paste niantie clipboard", ""},
    {QT_TRID_NOOP("删除"), "delete trash recycle shanchu", ""},
    {QT_TRID_NOOP("重命名"), "rename chongmingming", ""},
    {QT_TRID_NOOP("动图播放/暂停"), "animation gif play pause dongtu", ""},
    {QT_TRID_NOOP("动图上一帧"), "animation previous frame shangyizhen", ""},
    {QT_TRID_NOOP("动图下一帧"), "animation next frame xiayizhen", ""},
};

}  // namespace

void designMetaFor(const QString& cleanTitle, QString* keywords,
                   QString* pluginCode) {
    if (keywords) keywords->clear();
    if (pluginCode) pluginCode->clear();
    for (const DesignMeta& m : kDesignMeta) {
        if (cleanTitle == cleanCommandTitle(qtTrId(m.titleId))
            || cleanTitle == cleanCommandTitle(QString::fromUtf8(m.titleId))) {
            // 中文别名在切到英文界面后仍可搜索。
            if (keywords) *keywords = QString::fromUtf8(m.kw)
                + QLatin1Char(' ') + cleanCommandTitle(QString::fromUtf8(m.titleId));
            if (pluginCode) *pluginCode = QString::fromUtf8(m.code);
            return;
        }
    }
}

int fuzzyScore(const QString& query, const QString& title,
               const QString& keywords) {
    // palette.js 权重：title 前缀(1000)/子串(800-idx) 优先；关键词命中
    // 降档：hay 子串(500-idx)、hay 子序列(200)。保证标题命中恒压过
    // keyword/插件码命中(Codex review 高级项)。
    if (query.isEmpty()) return 0;
    const int byTitle = fuzzyScore(query, title);
    if (byTitle > 200) return byTitle;          // title 前缀/子串
    if (keywords.isEmpty()) return byTitle;     // 无 kw:与双参严格等价
    const QString hay = (title + QLatin1Char(' ') + keywords).toLower();
    const QString q = query.toLower();
    const qsizetype idx = hay.indexOf(q);
    if (idx >= 0) return 500 - int(idx);        // hay 子串
    qsizetype i = 0;
    for (QChar ch : hay) {
        if (i < q.size() && ch == q.at(i)) ++i;
    }
    if (i == q.size()) return 200;              // hay 子序列
    return byTitle;                             // title 子序列(200) 或 -1
}

QList<int> rankCommandIndices(const QString& query, const QList<PaletteCommand>& all) {
    QList<QPair<int, int>> scored;
    scored.reserve(all.size());
    for (int i = 0; i < all.size(); ++i) {
        const auto& c = all.at(i);
        const int s = fuzzyScore(
            query, c.title,
            c.keywords + QLatin1Char(' ') + c.pluginCode);
        if (s >= 0) scored.append({s, i});
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    QList<int> out;
    out.reserve(scored.size());
    for (const auto& p : scored) out.append(p.second);
    return out;
}

QList<PaletteCommand> rankCommands(const QString& query, const QList<PaletteCommand>& all) {
    const QList<int> indices = rankCommandIndices(query, all);
    QList<PaletteCommand> out;
    out.reserve(indices.size());
    for (int idx : indices) out.append(all.at(idx));
    return out;
}

QString mapCategory(const QString& id, const QString& fallbackMenuTitle) {
    struct Rule { const char* prefix; const char* categoryId; };
    static const Rule kRules[] = {
        {"com.janus.geometry",     QT_TRID_NOOP("几何变换")},
        {"com.janus.color-adjust", QT_TRID_NOOP("调整")},
        {"com.janus.resize",       QT_TRID_NOOP("调整")},
        {"com.janus.filters",      QT_TRID_NOOP("调整")},
        {"com.janus.auto-enhance", QT_TRID_NOOP("调整")},
        {"com.janus.ai-matting",   QT_TRID_NOOP("调整")},
        {"com.janus.ai-upscale",   QT_TRID_NOOP("调整")},
        {"com.janus.ai-inpaint",   QT_TRID_NOOP("调整")},
        {"com.janus.mosaic",       QT_TRID_NOOP("标注 · 修饰")},
        {"com.janus.watermark",    QT_TRID_NOOP("标注 · 修饰")},
        {"com.janus.frame",        QT_TRID_NOOP("标注 · 修饰")},
        {"com.janus.annotation",   QT_TRID_NOOP("标注 · 修饰")},
        {"com.janus.redeye",       QT_TRID_NOOP("标注 · 修饰")},
        {"com.janus.favorites",    QT_TRID_NOOP("工具")},
        {"com.janus.keybindings",  QT_TRID_NOOP("工具")},
        {"com.janus.magnifier",    QT_TRID_NOOP("工具")},
        {"com.janus.sorting",      QT_TRID_NOOP("工具")},
        {"com.janus.image-to-pdf", QT_TRID_NOOP("工具")},
    };
    for (const auto& r : kRules)
        if (id.startsWith(QLatin1String(r.prefix)))
            return qtTrId(r.categoryId);
    return fallbackMenuTitle;
}

QStringList pushRecent(QStringList mru, const QString& id, int cap) {
    if (id.isEmpty()) return mru;
    mru.removeAll(id);
    mru.prepend(id);
    while (mru.size() > cap) mru.removeLast();
    return mru;
}

QStringList splitShortcutKeys(const QString& nativeText) {
    if (nativeText.isEmpty()) return {};
    QStringList out;
    // 多段 chord(QKeySequence 以「, 」分隔,如「Ctrl+K, Ctrl+C」)逐段
    // 拆平。段内 '+' 仅在「前有内容且非末字符」时才是分隔符——由此
    // 「Ctrl++」的第二个 '+'、「Ctrl+Num +」的尾部 '+' 都归属键名本身
    // (复核中2:对展示串直拆曾丢键/错拆)。
    const QStringList chords =
        nativeText.split(QStringLiteral(", "), Qt::SkipEmptyParts);
    for (const QString& chord : chords) {
        // 确认轮低2:chord 之间插入「, 」分隔标记(键名不可能含此串,
        // delegate 画成纯文本逗号),免序列被误读为同时按键。
        if (!out.isEmpty()) out << QStringLiteral(", ");
        QString cur;
        const int n = chord.size();
        for (int i = 0; i < n; ++i) {
            const QChar ch = chord.at(i);
            if (ch == QLatin1Char('+') && i != n - 1 && !cur.isEmpty()) {
                out << cur;
                cur.clear();
                continue;
            }
            cur += ch;
        }
        if (!cur.isEmpty()) out << cur;
    }
    if (out.isEmpty()) out << nativeText;
    return out;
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
                     QList<QPointer<QMenu>> ancestors,
                     const QHash<QAction*, QString>& idByAction,
                     const QSet<QMenu*>& excludeMenus,
                     const QSet<QAction*>& excludeActions,
                     QList<PaletteCommand>& out) {
    ancestors.append(menu);
    const auto actions = menu->actions();
    for (QAction* a : actions) {
        if (a->isSeparator()) continue;
        if (excludeActions.contains(a)) continue;
        if (QMenu* sub = a->menu()) {
            if (excludeMenus.contains(sub)) continue;
            // 子菜单禁用态传播给后代：菜单 action 与 QMenu widget 任一禁用即视为禁用
            // （MainWindow 用 QMenu::setEnabled，如未开图时的「快速另存为」）。
            const bool subEnabled = ancestorEnabled && a->isEnabled() && sub->isEnabled();
            collectFromMenu(sub, topTitle, subEnabled, ancestors,
                            idByAction, excludeMenus, excludeActions, out);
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
        // 设计关键词表(拼音/英文/插件码可搜);id 段兜底为英文别名。
        designMetaFor(c.title, &c.keywords, &c.pluginCode);
        if (c.keywords.isEmpty() && c.id.startsWith(QStringLiteral("com.janus.")))
            c.keywords = c.id.section(QLatin1Char('.'), 2, 2);
        c.shortcut = a->shortcut().toString(QKeySequence::NativeText);
        c.enabled  = ancestorEnabled && a->isEnabled();
        c.action   = a;
        c.followsActionState = true;
        c.enabledMenus = ancestors;
        // 同一个 QAction 可能同时挂在多个菜单里，只展示一次。
        if (std::any_of(out.cbegin(), out.cend(), [a](const auto& existing) {
                return existing.action == a;
            })) continue;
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
        collectFromMenu(top, topTitle, topAct->isEnabled() && top->isEnabled(), {},
                        idByAction, excludeMenus, excludeActions, out);
    }
    return out;
}

void refreshCommandActionState(PaletteCommand& c) {
    if (!c.followsActionState) return;
    c.enabled = c.action && c.action->isEnabled();
    for (const auto& menu : c.enabledMenus)
        c.enabled = c.enabled && menu && menu->isEnabled()
                    && menu->menuAction()->isEnabled();
    for (const auto& guard : c.enabledActions)
        c.enabled = c.enabled && guard && guard->isEnabled();
    if (!c.action) return;
    c.title = cleanCommandTitle(c.action->text());
    c.shortcut = c.action->shortcut().toString(QKeySequence::NativeText);
}

QString unavailableReasonFor(const PaletteCommand& c) {
    if (!c.unavailableReason.isEmpty()) return c.unavailableReason;
    if (c.enabled) return {};
    for (const auto& guard : c.enabledActions)
        if (guard && !guard->isEnabled()) {
            const QString reason = guard->property("janusUnavailableReason").toString();
            if (!reason.isEmpty()) return reason;
        }
    return {};
}

namespace {
bool isCjk(QChar ch) { return ch.unicode() >= 0x2E80; }

int editDistance(const QString& a, const QString& b) {
    QVector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (int j = 0; j <= b.size(); ++j) prev[j] = j;
    for (int i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (int j = 1; j <= b.size(); ++j)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1,
                               prev[j - 1] + (a.at(i - 1) == b.at(j - 1) ? 0 : 1)});
        std::swap(prev, cur);
    }
    return prev[b.size()];
}
}  // namespace

QList<int> nearCommandIndices(const QString& query, const QList<PaletteCommand>& all,
                              int limit) {
    const QString q = query.trimmed().toCaseFolded();
    if (q.isEmpty() || limit <= 0) return {};
    static const QRegularExpression kSplit(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QSet<QChar> chars;
    for (const QChar ch : q)
        if (isCjk(ch)) chars.insert(ch);
    QStringList words;
    for (const QString& w : q.split(kSplit, Qt::SkipEmptyParts)) {
        QString latin;
        for (const QChar ch : w)
            if (!isCjk(ch)) latin += ch;
        if (latin.size() >= 3) words << latin;
    }
    if (chars.isEmpty() && words.isEmpty()) return {};
    struct Hit { int score; int index; };
    QVector<Hit> hits;
    for (int i = 0; i < all.size(); ++i) {
        const PaletteCommand& c = all.at(i);
        if (!c.enabled || !c.action) continue;
        const QString hay = (c.title + QLatin1Char(' ') + c.keywords).toCaseFolded();
        int charHits = 0;
        for (const QChar ch : std::as_const(chars))
            if (hay.contains(ch)) ++charHits;
        if (!chars.isEmpty() && charHits * 2 < chars.size()) charHits = 0;
        int wordHits = 0;
        if (!words.isEmpty()) {
            const QStringList tokens = hay.split(kSplit, Qt::SkipEmptyParts);
            for (const QString& w : std::as_const(words)) {
                const int allowed = w.size() >= 6 ? 2 : 1;
                for (const QString& t : tokens)
                    if (!isCjk(t.at(0)) && qAbs(t.size() - w.size()) <= allowed
                        && editDistance(w, t) <= allowed) { ++wordHits; break; }
            }
        }
        const int score = charHits * 2 + wordHits * 3;
        if (score > 0) hits.push_back({score, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [&all](const Hit& a, const Hit& b) {
        if (a.score != b.score) return a.score > b.score;
        return all.at(a.index).title.size() < all.at(b.index).title.size();
    });
    QList<int> out;
    out.reserve(qMin(limit, hits.size()));
    for (const Hit& h : std::as_const(hits)) {
        out.append(h.index);
        if (out.size() >= limit) break;
    }
    return out;
}

QList<PaletteCommand> nearCommands(const QString& query, const QList<PaletteCommand>& all,
                                   int limit) {
    const QList<int> indices = nearCommandIndices(query, all, limit);
    QList<PaletteCommand> out;
    out.reserve(indices.size());
    for (int idx : indices) out.append(all.at(idx));
    return out;
}

void appendPaletteActions(QList<PaletteCommand>& commands,
                          const QList<PaletteAction>& actions) {
    for (const PaletteAction& binding : actions) {
        if (!binding.action || binding.action->isSeparator()
            || binding.action->menu()) continue;
        auto it = std::find_if(commands.begin(), commands.end(),
            [&binding](const auto& c) { return c.action == binding.action; });
        if (it == commands.end()) {
            PaletteCommand c;
            c.action = binding.action;
            c.title = cleanCommandTitle(binding.action->text());
            if (c.title.isEmpty() || binding.id.isEmpty()) continue;
            designMetaFor(c.title, &c.keywords, &c.pluginCode);
            commands.append(c);
            it = std::prev(commands.end());
        }
        if (!binding.id.isEmpty()) it->id = binding.id;
        if (!binding.category.isEmpty()) it->category = binding.category;
        if (!binding.keywords.isEmpty())
            it->keywords += QLatin1Char(' ') + binding.keywords;
        it->followsActionState = true;
        refreshCommandActionState(*it);
    }
}

}  // namespace janus::ui
