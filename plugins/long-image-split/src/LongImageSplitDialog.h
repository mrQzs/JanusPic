#pragma once

#include "SliceEngine.h"

#include <QDialog>
#include <QImage>
#include <QPixmap>
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QSlider;

namespace janus::uikit {
class EditFooter;
class EditSegment;
}

namespace janus::longsplit {

// B9-08 分割预览:左边原图缩成一条细长缩略并在切点画红线、标像素位置,右边逐片缩略
// (序号 · 文件名 · 尺寸)。原图只按控件高度缩一次存起来,各片缩略从这张缩略里切。
class SplitPreview final : public QWidget {
public:
    explicit SplitPreview(QWidget* parent = nullptr);
    void setContent(const QImage& img, const QVector<SliceRange>& ranges, const QStringList& names);

    QSize sizeHint() const override;

    // 保比贴合 area 的目标矩形:浮点缩放(避免 QSize 整数缩放把极端瘦高图算成 0 宽)、
    // 可见维度钳到 ≥1、居中。img 或 area 为空 → 空矩形(调用方跳过绘制)。静态,供单测。
    static QRect fittedTarget(const QSize& img, const QRect& area);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QImage              m_img;
    QVector<SliceRange> m_ranges;
    QStringList         m_names;
    QPixmap             m_scaled;        // 原图按当前高度 / DPR 缩好的缩略
    QSize               m_scaledFor;
    QPixmap             m_pieceScaled;   // 原图按各片缩放比缩好的整图(各片从这里切)
    QSize               m_pieceFor;
};

// B9-08 长图分割(T3 工具:中间预览 · 右参数 · 底栏):等分份数 / 按高度上限,实时看切点与各片,
// 选格式后把各片导出到一个文件夹(复用 core QuickSaver 默认参数与命名让位);导出完成在预览顶部提示。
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
    void reconfigureParamForStrategy();   // 切策略:重设滑杆量程 / 默认值
    void recompute();                     // 据策略+参数算切点 → 刷新预览与提示
    void onExport();                      // 选目录 → exportTo → 结果提示
    void showDone(int count, const QString& dir);
    QString currentSuffix() const;
    QString baseName() const;
    QString sliceName(int index, int count) const;   // 不含后缀

    QImage              m_source;
    QString             m_baseName;
    QVector<SliceRange> m_ranges;
    QString             m_lastDir;
    QString             m_exportedSignature;   // 上次导出时的格式 + 各片高度

    SplitPreview*          m_preview  = nullptr;
    janus::uikit::EditSegment* m_strategy = nullptr;
    QLabel*                m_paramLabel = nullptr;
    QSlider*               m_param    = nullptr;
    QLabel*                m_paramValue = nullptr;
    janus::uikit::EditSegment* m_format   = nullptr;
    QStringList            m_formats;
    QLabel*                m_names    = nullptr;
    QLabel*                m_info     = nullptr;
    QPushButton*           m_export   = nullptr;
    QWidget*               m_done     = nullptr;
    QLabel*                m_doneText = nullptr;
    janus::uikit::EditFooter* m_footer   = nullptr;
};

}  // namespace janus::longsplit
