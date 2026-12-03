#include "DualPageController.h"

#include <QRegularExpression>
#include <QtGlobal>

namespace janus::ui {

QVector<Spread> buildSpreads(int pageCount, bool coverAlone, bool singlePage) {
    QVector<Spread> out;
    if (pageCount <= 0) return out;
    if (singlePage) {
        for (int i = 0; i < pageCount; ++i) out.push_back({i, -1});
        return out;
    }
    int i = 0;
    if (coverAlone) { out.push_back({0, -1}); i = 1; }
    for (; i < pageCount; i += 2)
        out.push_back({i, i + 1 < pageCount ? i + 1 : -1});
    return out;
}

int spreadIndexOfPage(const QVector<Spread>& spreads, int page) {
    for (int i = 0; i < spreads.size(); ++i)
        if (spreads[i].left == page || spreads[i].right == page) return i;
    return 0;
}

TitleParts splitVolumeSuffix(const QString& title) {
    // 「第N卷」族:数字可阿拉伯/中文,前分隔可省(「蔚蓝列车第十二卷」)。
    // This is parsing data, not UI text.  Keep the explicit UTF-8 conversion
    // so the translation audit can reject every CJK QStringLiteral.
    static const QRegularExpression reCn(QString::fromUtf8(
        "[\\s\\x{00b7}\\-_\\x{2014}]*(第\\s*[0-9一二三四五六七八九十百千零两]+\\s*[卷话册集期部])\\s*$"));
    // 西式卷号分两支(确认轮修正 Codex 低:曾一刀切只认 [\s·],把显式前缀的
    // -_— 分隔一并禁掉——Book-Vol.2 / Book_v2 / Book—#3 不再拆,「Book - Vol.2」
    // 还把尾杠留在主段渲成「Book - · Vol.2」):
    // ① Vol.N / vN / #N 显式前缀是强信号:分隔许空白/·/-/_/—,整段连同消费;
    static const QRegularExpression reEnMark(QStringLiteral(
        "[\\s\\x{00b7}\\-_\\x{2014}]+((?:[Vv](?:[Oo][Ll])?\\.?\\s*|#)[0-9]{1,4})\\s*$"));
    // ② 裸数字须前导零(03)才视为卷号,且仅认空白/·分隔——Blade Runner 2049 /
    //    Windows 11 / Catch-22 类书名固有数字不拆(复核修正 Codex 中,维持)。
    static const QRegularExpression reEnBare(QStringLiteral(
        "[\\s\\x{00b7}]+(0[0-9]{1,3})\\s*$"));
    for (const QRegularExpression& re : {reCn, reEnMark, reEnBare}) {
        const QRegularExpressionMatch m = re.match(title);
        if (!m.hasMatch()) continue;
        const QString main = title.left(m.capturedStart(0)).trimmed();
        if (main.isEmpty()) break;         // 整名即卷号:不拆
        return {main, m.captured(1)};
    }
    return {title, QString()};
}

namespace {
int lastPageOf(const Spread& sp) { return sp.right >= 0 ? sp.right : sp.left; }
}  // namespace

DualPageController::DualPageController(QObject* parent) : QObject(parent) {}

void DualPageController::rebuild() {
    m_spreads = buildSpreads(m_pageCount, m_coverAlone, m_singlePage);
}

void DualPageController::start(int pageCount, int startPage) {
    m_pageCount = qMax(0, pageCount);
    rebuild();
    m_anchor = qBound(0, startPage, qMax(0, m_pageCount - 1));
    m_index = m_spreads.isEmpty() ? 0 : spreadIndexOfPage(m_spreads, m_anchor);
    emit changed();
}

void DualPageController::setCoverAlone(bool alone) {
    if (alone == m_coverAlone) return;
    m_coverAlone = alone;
    rebuild();
    m_index = m_spreads.isEmpty() ? 0 : spreadIndexOfPage(m_spreads, m_anchor);   // 据锚页定位
    emit changed();
}

void DualPageController::setSinglePage(bool single) {
    if (single == m_singlePage) return;
    m_singlePage = single;
    rebuild();
    m_index = m_spreads.isEmpty() ? 0 : spreadIndexOfPage(m_spreads, m_anchor);
    emit changed();
}

void DualPageController::setDirection(ReadDir dir) {
    if (dir == m_dir) return;
    m_dir = dir;                 // 不改配对，只影响显示
    emit changed();
}

void DualPageController::nextSpread() {
    if (m_spreads.isEmpty()) return;
    const int n = qBound(0, m_index + 1, spreadCount() - 1);
    if (n != m_index) { m_index = n; m_anchor = m_spreads[m_index].left; emit changed(); }
}

void DualPageController::prevSpread() {
    if (m_spreads.isEmpty()) return;
    const int n = qBound(0, m_index - 1, spreadCount() - 1);
    if (n != m_index) { m_index = n; m_anchor = m_spreads[m_index].left; emit changed(); }
}

void DualPageController::goToPage(int page) {
    if (m_spreads.isEmpty()) return;
    m_anchor = qBound(0, page, m_pageCount - 1);
    m_index = spreadIndexOfPage(m_spreads, m_anchor);
    emit changed();
}

void DualPageController::goHome() {
    if (m_index != 0 || m_anchor != 0) {
        m_index = 0;
        m_anchor = m_spreads.isEmpty() ? 0 : m_spreads[0].left;
        emit changed();
    }
}

void DualPageController::goEnd() {
    const int last = qMax(0, spreadCount() - 1);
    if (m_index != last) {
        m_index = last;
        m_anchor = m_spreads.isEmpty() ? 0 : m_spreads[last].left;
        emit changed();
    }
}

Spread DualPageController::currentSpread() const {
    return m_spreads.isEmpty() ? Spread{} : m_spreads[m_index];
}

Spread DualPageController::spreadAt(int i) const {
    return (i >= 0 && i < m_spreads.size()) ? m_spreads[i] : Spread{};
}

Spread DualPageController::spreadForPage(int page) const {
    if (m_spreads.isEmpty() || page < 0 || page >= m_pageCount) return {};
    return spreadAt(spreadIndexOfPage(m_spreads, page));
}

double DualPageController::progress() const {
    if (m_spreads.isEmpty()) return 0.0;
    if (m_pageCount <= 1) return 1.0;
    return double(lastPageOf(m_spreads[m_index])) / (m_pageCount - 1);
}

}  // namespace janus::ui
