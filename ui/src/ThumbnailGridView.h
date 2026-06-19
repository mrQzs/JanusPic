#pragma once

#include <QAbstractScrollArea>
#include <QHash>
#include <QPixmap>
#include <QString>
#include <QVector>

namespace janus::ui {

class BrowseModel;
class ThumbnailLoader;

// 虚拟化分组缩略图网格：从 BrowseModel 计算几何，仅绘制可视行，仅为可视单元请求缩略图。
class ThumbnailGridView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit ThumbnailGridView(QWidget* parent = nullptr);

    void setModel(BrowseModel* model);
    void setLoader(ThumbnailLoader* loader);
    void setCellSize(int px);            // 120..248（自动 clamp）

    int  contentHeight() const { return m_contentH; }
    int  columnsForTest() const { return m_cols; }
    int  cachedThumbnailCountForTest() const { return m_cache.size(); }

    QString focusPath() const { return m_focusPath; }

    QString entryPathAt(const QPoint& viewportPos) const;   // 命中测试；无命中返回 {}
    void    selectByPath(const QString& path);              // 程序化选中 + 发 focusEntryChanged
    void    activateFocused();                              // 发 activated(focusPath)

signals:
    void focusEntryChanged(const QString& path);
    void activated(const QString& path);
    void selectionChanged(const QStringList& paths);

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void relayout();
    void rebuildFromModel();
    // 垂直行步进(单一来源):缩略图高 + 名称区高 + 间距。定义于 .cpp(依赖匿名命名空间常量)。
    int rowPitch() const;

    BrowseModel*     m_model = nullptr;
    ThumbnailLoader* m_loader = nullptr;
    int   m_cellSize = 168;
    int   m_cols = 1;
    int   m_contentH = 0;
    QString m_focusPath;

    QHash<QString, QPixmap> m_cache;
};

}  // namespace janus::ui
