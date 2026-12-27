#pragma once

#include <QPixmap>
#include <QWidget>

namespace janus::ui {

// 品牌标志位图(设计稿 B1-02:金属版直接用文件,不重绘、不改色、不加效果)。
// - Metal:金属版 :/janus/brand/logo-metal.png,≥ 64px 品牌场景(欢迎页、关于、首次启动)。
// - Flat: 扁平版 :/janus/brand/logo.png,小尺寸与系统位置。
// 透明底,随所在底色。母版 512px,按设备像素平滑缩放一次后缓存,DPR 变化时重建。
class BrandLogo final : public QWidget {
public:
    enum class Variant { Metal, Flat };

    BrandLogo(Variant variant, int side, QWidget* parent = nullptr);

    Variant variant() const { return m_variant; }
    bool hasSource() const;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void ensureSource() const;

    Variant m_variant;
    mutable QPixmap m_source;
    mutable bool m_sourceLoaded = false;
    QPixmap m_cache;
    QSize   m_cacheSize;
    qreal   m_cacheDpr = 0.0;
};

}  // namespace janus::ui
