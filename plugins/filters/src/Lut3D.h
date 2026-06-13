#pragma once

#include <QImage>
#include <QString>
#include <QVector>

// P19 滤镜库核心：3D LUT（.cube）解析 + 三线性插值应用 + 强度混合。
// 纯实现（无外部依赖），供滤镜插件与批处理复用。
namespace filters {

class Lut3D {
public:
    // 解析 .cube 文本（LUT_3D_SIZE N + N^3 行 RGB，0..1，行优先 R 变化最快）。
    // 成功置 valid；失败保持 invalid。注释行（#）与空行忽略，DOMAIN_* 接受但忽略。
    bool loadFromCubeText(const QString& text);
    bool loadFromCubeFile(const QString& path);

    bool isValid() const noexcept { return m_size > 0; }
    int  size() const noexcept { return m_size; }

    // 对 src 应用 LUT（三线性插值），再按 strength∈[0,1] 与原图线性混合
    // （0=原图，1=全滤镜）。无效 LUT 或空图返回 src 拷贝；alpha 保持。
    QImage apply(const QImage& src, double strength) const;

private:
    // 取格点 (r,g,b)（各 0..size-1）的输出色，分量 0..1。
    void sampleNode(int r, int g, int b, double& outR, double& outG, double& outB) const;

    int            m_size = 0;            // LUT_3D_SIZE
    QVector<float> m_data;                // size^3 * 3，行优先：idx = ((b*size)+g)*size+r
};

}  // namespace filters
