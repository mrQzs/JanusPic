#include "Lut3D.h"

#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>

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

    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const double scale = m_size - 1;

    for (int y = 0; y < out.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgb px = line[x];
            // 归一化输入坐标到格点空间。
            const double fr = qRed(px) / 255.0 * scale;
            const double fg = qGreen(px) / 255.0 * scale;
            const double fb = qBlue(px) / 255.0 * scale;
            const int r0 = int(std::floor(fr)), g0 = int(std::floor(fg)), b0 = int(std::floor(fb));
            const double dr = fr - r0, dg = fg - g0, db = fb - b0;

            // 三线性插值：8 角格点按权重混合。
            double accR = 0, accG = 0, accB = 0;
            for (int i = 0; i < 8; ++i) {
                const int oi = (i & 1), oj = (i >> 1) & 1, ok = (i >> 2) & 1;
                const double w = (oi ? dr : 1 - dr) * (oj ? dg : 1 - dg) * (ok ? db : 1 - db);
                if (w <= 0.0) continue;
                double nr, ng, nb;
                sampleNode(r0 + oi, g0 + oj, b0 + ok, nr, ng, nb);
                accR += w * nr; accG += w * ng; accB += w * nb;
            }

            auto blend = [s](double lutVal01, int orig8) {
                const double lut8 = lutVal01 * 255.0;
                const double v = orig8 * (1.0 - s) + lut8 * s;
                return std::clamp(int(std::lround(v)), 0, 255);
            };
            line[x] = qRgba(blend(accR, qRed(px)), blend(accG, qGreen(px)),
                            blend(accB, qBlue(px)), qAlpha(px));
        }
    }
    return out;
}

}  // namespace filters
