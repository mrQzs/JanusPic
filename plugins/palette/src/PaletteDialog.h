#pragma once

#include "PaletteEngine.h"

#include <QDialog>
#include <QImage>
#include <QVector>

class QComboBox;
class QVBoxLayout;
class QWidget;

// 片G2(F05/P29) 调色板对话框:展示从当前图提取的主色(色块 + HEX + 占比),
// 支持点击色块复制 HEX、复制全部、导出色卡 PNG。k(主色数)可选 5/8/12。
class PaletteDialog final : public QDialog {
    Q_OBJECT
public:
    explicit PaletteDialog(const QImage& source, QWidget* parent = nullptr);

    // 测试观察:当前主色数、提取到的主色。
    int swatchCount() const { return int(m_swatches.size()); }
    QVector<palette::Swatch> swatches() const { return m_swatches; }

private:
    void rebuild();                  // 按当前 k 重新提取 + 重铺色块
    void copyAll();                  // 全部 HEX(每行一个)入剪贴板
    void exportCard();               // 导出色卡 PNG(QFileDialog)
    static QString hexOf(const QColor& c);

    QImage                   m_source;
    QVector<palette::Swatch> m_swatches;
    QComboBox*               m_kCombo   = nullptr;
    QWidget*                 m_swatchHost = nullptr;
    QVBoxLayout*             m_swatchLayout = nullptr;
};
