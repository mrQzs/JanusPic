#pragma once

// F21 浏览器片2:归档模式条(设计 #arcbar/#loadbar 双形态)。纯控件不接
// model:窗口层喂数据。加载态=「正在读取压缩包…」+ shimmer 条 +「已抽取
// n 张图片」;就绪态=图标+名称+格式徽标+统计 meta+「只读」+「关闭压缩包」。
// 样式:objectName fbArcBar + 子件 janusArc* 属性,QSS 全局段命中(仓例);
// shimmer 为轻量自绘(QSS 不可达)。fontMetrics 布局,FontChange 重算。

#include <QColor>
#include <QString>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QToolButton;

namespace janus::ui {

class ShimmerStrip;   // 内部自绘 shimmer 条(cpp 内定义)

class ArchiveModeBar : public QWidget {
    Q_OBJECT
public:
    explicit ArchiveModeBar(QWidget* parent = nullptr);

    // 加载态:显示读取文案与 shimmer;count<=0 时只显示「正在读取压缩包…」。
    void setLoading(const QString& archiveName, int imagesSoFar);
    // 就绪态:formatBadge 如 "CBZ";unpackedBytes=Σ解压大小;fileBytes=压缩包
    // 自身大小(两者都>0 才显示压缩率,整包口径,设计 §3.4)。
    void setReady(const QString& archiveName, const QString& formatBadge,
                  int imageCount, quint64 unpackedBytes, quint64 fileBytes);
    // 错误终态(片4 复核中1):停 shimmer、显错误文案、**关闭按钮可用**
    //(加载形态藏关闭钮,错误档必须能从模式条退出)。
    void setError(const QString& archiveName, const QString& why);

    bool isLoadingForTest() const { return m_loading; }
    QString metaTextForTest() const;

signals:
    void closeRequested();   // 「关闭压缩包」;读取中的「取消」也走这里(关闭即取消抽取)

protected:
    void changeEvent(QEvent* e) override;   // FontChange 重算几何(护栏清单)

private:
    void applyMetrics();
    void relayoutState();

    bool          m_loading = false;
    QLabel*       m_icon    = nullptr;   // i-archive(muted 着色)
    QLabel*       m_name    = nullptr;   // 名称(加粗)
    QLabel*       m_badge   = nullptr;   // 格式徽标(janusArcBadge)
    QLabel*       m_meta    = nullptr;   // 统计 / 加载计数
    QLabel*       m_ro      = nullptr;   // 「只读」徽标(janusArcRo)
    ShimmerStrip* m_shim    = nullptr;   // 加载态 shimmer
    QToolButton*  m_close   = nullptr;   // 关闭压缩包
    QToolButton* m_cancel = nullptr;   // B5-03 读取中「取消」
    QHBoxLayout*  m_layout  = nullptr;
};

}  // namespace janus::ui
