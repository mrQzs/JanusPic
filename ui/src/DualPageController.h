#pragma once

#include <QObject>
#include <QVector>

// 双页模式（漫画/绘本阅读器）的纯逻辑层：相邻页配对成跨页、翻页、方向、进度。
// 全部无 I/O、无 widget，离线可测。方向不改配对——只影响窗口的左右摆放与键位映射。
namespace janus::ui {

enum class ReadDir { LTR, RTL };
struct Spread { int left = -1; int right = -1; };   // right==-1 → 单页（仅 left）

// 配对：coverAlone → [0],[1,2],[3,4]…；否则 [0,1],[2,3]…；尾部不足成对则单页。pageCount<=0 → 空。
QVector<Spread> buildSpreads(int pageCount, bool coverAlone);
// 含该页的跨页序号；不存在 → 0。
int spreadIndexOfPage(const QVector<Spread>& spreads, int page);

class DualPageController : public QObject {
    Q_OBJECT
public:
    explicit DualPageController(QObject* parent = nullptr);

    void start(int pageCount, int startPage);
    void setCoverAlone(bool alone);          // 重建并定位回当前页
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
    bool coverAlone() const { return m_coverAlone; }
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
    ReadDir m_dir = ReadDir::LTR;
};

}  // namespace janus::ui
