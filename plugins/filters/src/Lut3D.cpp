#include "Lut3D.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ImageFilterSimd.h"
#include "janus/core/Precision.h"

#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>

namespace filters {

bool Lut3D::loadFromCubeText(const QString& text) {
    m_size = 0;
    m_nodesRgba.clear();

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
            if (declaredSize >= 2 && declaredSize <= 256) {
                data.reserve(qsizetype(declaredSize) * declaredSize * declaredSize * 4);
            }
            continue;
        }
        if (line.startsWith(QLatin1String("LUT_1D_SIZE")) ||
            line.startsWith(QLatin1String("TITLE")) ||
            line.startsWith(QLatin1String("DOMAIN_MIN")) ||
            line.startsWith(QLatin1String("DOMAIN_MAX"))) {
            continue;
        }
        const QStringList t = line.split(ws, Qt::SkipEmptyParts);
        if (t.size() != 3) continue;
        bool okR = false, okG = false, okB = false;
        const float r = t[0].toFloat(&okR);
        const float g = t[1].toFloat(&okG);
        const float b = t[2].toFloat(&okB);
        if (!okR || !okG || !okB) return false;
        data << r << g << b << 0.0f;
    }

    constexpr int kMaxSize = 256;
    if (declaredSize < 2 || declaredSize > kMaxSize) return false;
    const qint64 expected = qint64(declaredSize) * declaredSize * declaredSize * 4;
    if (qint64(data.size()) != expected) return false;

    m_size = declaredSize;
    m_nodesRgba = std::move(data);
    return true;
}

bool Lut3D::loadFromCubeFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    return loadFromCubeText(QString::fromUtf8(f.readAll()));
}

QImage Lut3D::apply(const QImage& src, double strength) const {
    if (src.isNull() || !isValid()) return src;
    const double s = std::clamp(strength, 0.0, 1.0);
    if (s <= 0.0) return src;

    QImage out = janus::core::isDeepColor(src)
        ? janus::core::toWorkingFormat(src)
        : src.convertToFormat(QImage::Format_ARGB32);
    if (out.isNull()) return out;

    const int w = out.width();
    const int h = out.height();
    const QImage::Format outFmt = out.format();
    uchar* outBase = out.bits();  // Pre-detach before launching worker threads
    const qsizetype outBpl = out.bytesPerLine();
    const float* nodesPtr = m_nodesRgba.constData();
    const int lutSize = m_size;
    const float strengthF = static_cast<float>(s);

    const int hw = std::clamp(janus::base::nestedWorkerLimit(), 1, 64);
    const int chunks = (hw <= 1 || qint64(w) * h < (qint64(1) << 15))
        ? 1 : std::clamp(std::min(hw, h / 16), 1, hw);

    auto workerFn = [outBase, outBpl, outFmt, w, nodesPtr, lutSize, strengthF](int y0, int y1) {
        std::vector<float> rowBuf(std::size_t(w) * 4u);
        for (int y = y0; y < y1; ++y) {
            QImage rowView(outBase + qsizetype(y) * outBpl, w, 1, outBpl, outFmt);
            janus::core::readNormalizedRow(rowView, 0, rowBuf.data());
            janus::core::applyTrilinearLut3DRow(nodesPtr, lutSize, strengthF, rowBuf.data(), w);
            janus::core::writeNormalizedRow(rowView, 0, rowBuf.data());
        }
    };

    if (chunks <= 1) {
        workerFn(0, h);
    } else {
        std::vector<std::thread> pool;
        pool.reserve(std::size_t(chunks - 1));
        struct Joiner {
            std::vector<std::thread>& threads;
            ~Joiner() {
                for (auto& th : threads) {
                    if (th.joinable()) th.join();
                }
            }
        } joiner{pool};
        const int base = h / chunks;
        const int rem  = h % chunks;
        int pos = 0;
        for (int i = 0; i < chunks - 1; ++i) {
            const int len = base + (i < rem ? 1 : 0);
            pool.emplace_back(workerFn, pos, pos + len);
            pos += len;
        }
        workerFn(pos, h);
    }
    return out;
}

}  // namespace filters
