#pragma once

#include "PaletteEngine.h"

#include <QDialog>
#include <QImage>
#include <QVector>

class QGridLayout;
class QLabel;
class QWidget;

namespace janus::uikit { class EditSegment; }

// 片G2(F05/P29) 调色板提取(B6-10 · T4 非模态工具面板):主色数分段 5 / 8 / 12、
// 按占比排开的色带、主色清单(色块 + HEX + RGB · 占比),点色块复制 HEX(该格转为
// 「已复制 ✓」,底部状态行回报),复制全部、导出色卡 PNG。关闭面板不影响主窗口。
class PaletteDialog final : public QDialog {
    Q_OBJECT
public:
    explicit PaletteDialog(const QImage& source, QWidget* parent = nullptr,
                           const QString& fileName = {});

    // 测试观察:当前主色数、提取到的主色。
    int swatchCount() const { return int(m_swatches.size()); }
    QVector<palette::Swatch> swatches() const { return m_swatches; }

private:
    void rebuild();                  // 按当前 k 重新提取 + 重铺色块
    void copyAll();                  // 全部 HEX(每行一个)入剪贴板
    void exportCard();               // 导出色卡 PNG(QFileDialog)
    void showStatus(const QString& text, bool success);
    static QString hexOf(const QColor& c);

    QImage                   m_source;
    QVector<palette::Swatch> m_swatches;
    janus::uikit::EditSegment*  m_k = nullptr;
    QWidget*                 m_strip = nullptr;
    QWidget*                 m_swatchHost = nullptr;
    QGridLayout*             m_swatchLayout = nullptr;
    QLabel*                  m_status = nullptr;
};
