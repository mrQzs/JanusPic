#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

class QHBoxLayout;
class QToolButton;

namespace janus::ui {

// 面包屑路径栏：把当前目录拆成可点击的路径段，点击某段发出 navigate(累计路径)。
// F21 浏览器片2:归档感知——setArchiveContext 渲染「磁盘段…›压缩包段›虚拟段」,
// 压缩包段带 i-archive 图标+accent 着色(janusCrumbArc),点击磁盘段仍发
// navigate(=退出归档语义,窗口层解释),压缩包/虚拟段发 archiveNavigate(rel)。
class BreadcrumbBar : public QWidget {
    Q_OBJECT
public:
    explicit BreadcrumbBar(QWidget* parent = nullptr);

    void    setPath(const QString& dir);
    QString path() const { return m_path; }

    // 归档态:diskDir=压缩包所在目录;innerRel=压缩包内相对路径(""=根,'/'
    // 分隔)。path() 归档态返回 diskDir。
    void setArchiveContext(const QString& diskDir, const QString& archiveName,
                           const QString& innerRel);
    void setArchiveAccent(const QColor& c);   // 归档段图标/着色源(归档态即时重染)

protected:
    void changeEvent(QEvent* e) override;   // 片2复核:字号缩放重算槽高

signals:
    void navigate(const QString& dir);
    void archiveNavigate(const QString& innerRel);   // ""=归档根

private:
    void applyMetrics();
    void clearSegments();
    QToolButton* addSegment(const QString& text, bool current);
    void addSeparator();
    int  buildDiskSegments(const QString& absDir, bool markLastCurrent);

    QHBoxLayout* m_layout = nullptr;
    QString      m_path;
    QColor       m_accent;                  // 无效则退 palette().highlight()
    // 片2 复核低2:归档上下文存参——FontChange/换 accent 时重建,图标尺寸/
    // 颜色随动(非归档态三者皆空)。
    bool         m_archiveMode = false;
    QString      m_arcName;
    QString      m_arcInner;
};

}  // namespace janus::ui
