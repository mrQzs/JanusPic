#pragma once

#include "SliceEngine.h"

#include <QDialog>
#include <QImage>
#include <QString>
#include <QVector>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace janus::longsplit {

// 片H2(F09/P26) 分割预览控件:把长图整幅缩放贴合本控件、在切点处画横向分割线。
// 只读绘制,不拦交互;无 Q_OBJECT(仅重写 paintEvent)。
class SplitPreview final : public QWidget {
public:
    explicit SplitPreview(QWidget* parent = nullptr);
    void setContent(const QImage& img, const QVector<SliceRange>& ranges);

    QSize sizeHint() const override;

    // 保比贴合 area 的目标矩形:浮点缩放(避免 QSize 整数缩放把极端瘦高图算成 0 宽)、
    // 可见维度钳到 ≥1、居中。img 或 area 为空 → 空矩形(调用方跳过绘制)。静态,供单测。
    static QRect fittedTarget(const QSize& img, const QRect& area);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QImage              m_img;
    QVector<SliceRange> m_ranges;
};

// 片H2 长图分割对话框:选策略(等分份数 / 按高度上限 px)+ 实时预览分割线 + 选格式(PNG/JPG),
// 一键把长图批量切片导出到某目录(复用 core QuickSaver 默认参数与命名让位)。
class LongImageSplitDialog final : public QDialog {
    Q_OBJECT
public:
    // source:待切长图;baseName:导出文件主名(通常取自当前文件名,空则用「长图」)。
    explicit LongImageSplitDialog(const QImage& source, const QString& baseName,
                                  QWidget* parent = nullptr);

    // 测试观察:当前切片数、切点范围。
    int sliceCountForTest() const { return int(m_ranges.size()); }
    QVector<SliceRange> rangesForTest() const { return m_ranges; }

    // 测试/导出核心:把各切片写入 dir(绕过 QFileDialog),返回实际写盘的绝对路径。
    // 源图为空或目录不存在返回空表;单片编码失败跳过该片(不中断其余)。
    QStringList exportTo(const QString& dir);

private:
    enum Strategy { Equal = 0, MaxHeight = 1 };
    void reconfigureParamForStrategy();   // 切策略:重设 spin 量程/后缀/默认值
    void recompute();                     // 据策略+参数算切点 → 刷新预览与提示
    void onExport();                      // 选目录 → exportTo → 结果提示
    QString currentSuffix() const;        // 格式 combo → "png"/"jpg"

    QImage              m_source;
    QString             m_baseName;
    QVector<SliceRange> m_ranges;

    SplitPreview* m_preview  = nullptr;
    QComboBox*    m_strategy = nullptr;
    QLabel*       m_paramLabel = nullptr;
    QSpinBox*     m_param    = nullptr;
    QComboBox*    m_format   = nullptr;
    QLabel*       m_info     = nullptr;
    QPushButton*  m_export   = nullptr;
};

}  // namespace janus::longsplit
