#pragma once

#include <QObject>
#include <QVector>

// 双页模式（漫画/绘本阅读器）的纯逻辑层：相邻页配对成跨页、翻页、方向、进度。
// 全部无 I/O、无 widget，离线可测。方向不改配对——只影响窗口的左右摆放与键位映射。
namespace janus::ui {

enum class ReadDir { LTR, RTL };
struct Spread { int left = -1; int right = -1; };   // right==-1 → 单页（仅 left）

// 配对：coverAlone → [0],[1,2],[3,4]…；否则 [0,1],[2,3]…；尾部不足成对则单页。pageCount<=0 → 空。
// singlePage:B8-01「单页」——每页自成一个跨页(coverAlone 不再起作用)。
QVector<Spread> buildSpreads(int pageCount, bool coverAlone, bool singlePage = false);
// 含该页的跨页序号；不存在 → 0。
int spreadIndexOfPage(const QVector<Spread>& spreads, int page);

// 片4(S-DUAL 顶栏强调):标题(目录名)尾部卷号段拆分,供 .r-title b 段染 cyan。
// 识别:第N卷/话/册/集/期/部(阿拉伯或中文数字,可无前分隔)、Vol.N/vN/#N/纯数字
// (须前分隔——防「相册2024」这类整名被误拆)。拆后 main 为空则不拆;vol 空=无卷号。
struct TitleParts { QString main; QString vol; };
TitleParts splitVolumeSuffix(const QString& title);

class DualPageController : public QObject {
    Q_OBJECT
public:
    explicit DualPageController(QObject* parent = nullptr);

    void start(int pageCount, int startPage);
    void setCoverAlone(bool alone);          // 重建并定位回当前页
    void setSinglePage(bool single);         // 单页 / 双页;重建并定位回当前页
    void setDirection(ReadDir dir);          // 不改配对
    void nextSpread();
    void prevSpread();
    void goToPage(int page);
    void goHome();
    void goEnd();

    int pageCount()   const { return m_pageCount; }
    int spreadCount() const { return int(m_spreads.size()); }
    int spreadIndex() const { return m_index; }
    Spread currentSpread() const;
    Spread spreadAt(int i) const;
    Spread spreadForPage(int page) const;
    bool coverAlone() const { return m_coverAlone; }
    bool singlePage() const { return m_singlePage; }
    ReadDir direction() const { return m_dir; }
    double progress() const;                 // 当前跨页末页 /（pageCount-1），[0,1]

signals:
    void changed();

private:
    void rebuild();
    QVector<Spread> m_spreads;
    int m_pageCount = 0;
    int m_index = 0;
    int m_anchor = 0;            // 关注页：切偏移时据此重定位
    bool m_coverAlone = true;
    bool m_singlePage = false;
    ReadDir m_dir = ReadDir::LTR;
};

}  // namespace janus::ui
