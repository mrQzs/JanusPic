#include "Lut3D.h"

#include "janus/core/Precision.h"   // 16g:行级归一化读写统一 8/16 位深

#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <vector>

namespace filters {

bool Lut3D::loadFromCubeText(const QString& text) {
    m_size = 0;
    m_data.clear();

    int declaredSize = 0;
    QVector<float> data;
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\r\n]")),
                                         Qt::SkipEmptyParts);
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (line.startsWith(QLatin1String("LUT_3D_SIZE"))) {
            const QStringList t = line.split(ws, Qt::SkipEmptyParts);
            if (t.size() >= 2) declaredSize = t[1].toInt();
            continue;
        }
        if (line.startsWith(QLatin1String("LUT_1D_SIZE")) ||
            line.startsWith(QLatin1String("TITLE")) ||
            line.startsWith(QLatin1String("DOMAIN_MIN")) ||
            line.startsWith(QLatin1String("DOMAIN_MAX"))) {
            continue;   // 接受但忽略
        }
        // 数据行：三个浮点。
        const QStringList t = line.split(ws, Qt::SkipEmptyParts);
        if (t.size() != 3) continue;
        bool okR = false, okG = false, okB = false;
        const float r = t[0].toFloat(&okR);
        const float g = t[1].toFloat(&okG);
        const float b = t[2].toFloat(&okB);
        if (!okR || !okG || !okB) return false;   // 非法数据
        data << r << g << b;
    }

    // 合理上限：真实 LUT 通常 17/33/64/65，256 已远超实用；上限同时杜绝
    // size^3*3 在 int 下溢出（Codex review P2）。
    constexpr int kMaxSize = 256;
    if (declaredSize < 2 || declaredSize > kMaxSize) return false;
    const qint64 expected = qint64(declaredSize) * declaredSize * declaredSize * 3;
    if (qint64(data.size()) != expected) return false;

    m_size = declaredSize;
    m_data = std::move(data);
    return true;
}

bool Lut3D::loadFromCubeFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    return loadFromCubeText(QString::fromUtf8(f.readAll()));
}

void Lut3D::sampleNode(int r, int g, int b, double& outR, double& outG, double& outB) const {
    r = std::clamp(r, 0, m_size - 1);
    g = std::clamp(g, 0, m_size - 1);
    b = std::clamp(b, 0, m_size - 1);
    const int idx = (((b * m_size) + g) * m_size + r) * 3;   // 行优先：R 变化最快
    outR = m_data[idx];
    outG = m_data[idx + 1];
    outB = m_data[idx + 2];
}

QImage Lut3D::apply(const QImage& src, double strength) const {
    if (src.isNull() || !isValid()) return src;
    const double s = std::clamp(strength, 0.0, 1.0);
    if (s <= 0.0) return src;   // 强度 0 = 无操作，原样返回（含原格式，避免上层误判编辑）

    // 16g:行级归一化读写统一 8/16 位深(设计 D3)——三线性插值与强度
    // 混合本就是 0..1 浮点,高位深帧全程 16-bit 域,消 8-bit 台阶。
    QImage out = janus::core::isDeepColor(src)
        ? janus::core::toWorkingFormat(src)
        : src.convertToFormat(QImage::Format_ARGB32);
    const double scale = m_size - 1;
    const int w = out.width(), h = out.height();
    std::vector<float> rowBuf(size_t(w) * 4);

    for (int y = 0; y < h; ++y) {
        janus::core::readNormalizedRow(out, y, rowBuf.data());
        for (int x = 0; x < w; ++x) {
            float* px = rowBuf.data() + size_t(x) * 4;   // RGBA;alpha 原样回写
            // 归一化输入坐标到格点空间。
            const double fr = px[0] * scale;
            const double fg = px[1] * scale;
            const double fb = px[2] * scale;
            // 16g 复核:输入恰落格点时,float/double 精度差可使 floor 取到
            // 相邻 base index——但两种取法权重互补(dr≈0 ↔ dr≈1),三线性
            // 插值在格点处连续,输出差为浮点误差级,无需防御(Codex 审核
            // 中断前发现,数学论证闭环)。
            const int r0 = int(std::floor(fr)), g0 = int(std::floor(fg)), b0 = int(std::floor(fb));
            const double dr = fr - r0, dg = fg - g0, db = fb - b0;

            // 三线性插值：8 角格点按权重混合。
            double accR = 0, accG = 0, accB = 0;
            for (int i = 0; i < 8; ++i) {
                const int oi = (i & 1), oj = (i >> 1) & 1, ok = (i >> 2) & 1;
                const double w8 = (oi ? dr : 1 - dr) * (oj ? dg : 1 - dg) * (ok ? db : 1 - db);
                if (w8 <= 0.0) continue;
                double nr, ng, nb;
                sampleNode(r0 + oi, g0 + oj, b0 + ok, nr, ng, nb);
                accR += w8 * nr; accG += w8 * ng; accB += w8 * nb;
            }

            px[0] = float(px[0] * (1.0 - s) + accR * s);   // 写入端钳制+量化
            px[1] = float(px[1] * (1.0 - s) + accG * s);
            px[2] = float(px[2] * (1.0 - s) + accB * s);
        }
        janus::core::writeNormalizedRow(out, y, rowBuf.data());
    }
    return out;
}

}  // namespace filters
