#include "SvgImageSource.h"

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QRectF>
#include <QSvgRenderer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(JANUS_SVG_HAS_ZLIB)
#include <zlib.h>
#endif

namespace janus::core {

namespace {

class SvgImageStream final : public IImageStream {
public:
    explicit SvgImageStream(QImage image) : m_image(std::move(image)) {}

    QSize  size() const noexcept override { return m_image.size(); }
    int    frameCount() const noexcept override { return 1; }
    QImage readFrame(int /*index*/) override { return m_image; }

private:
    QImage m_image;
};

bool svgzSupported() {
#if defined(JANUS_SVG_HAS_ZLIB)
    return true;
#else
    return false;
#endif
}

bool hasGzipMagic(const QByteArray& b) {
    return b.size() >= 2 && quint8(b[0]) == 0x1f && quint8(b[1]) == 0x8b;
}

// 渲染净化后的 SVG 到固定分辨率透明 ARGB32 画布。
QImage renderSvg(QSvgRenderer& renderer, QSize target) {
    QImage img(target, QImage::Format_ARGB32);
    if (img.isNull()) return {};
    img.fill(Qt::transparent);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(QPointF(0, 0), QSizeF(target)));
    painter.end();
    return img;
}

}  // namespace

QSize svgChooseRasterSize(QSize intrinsic) {
    double w = intrinsic.width();
    double h = intrinsic.height();
    if (w <= 0.0 || h <= 0.0) {  // defaultSize().isEmpty():真正空 SVG 才走兜底
        w = kSvgFallbackSide;
        h = kSvgFallbackSide;
    }
    const double longSide = std::max(w, h);
    if (longSide < double(kSvgTargetLongSide)) {  // 小图等比上采样
        const double s = double(kSvgTargetLongSide) / longSide;
        w *= s;
        h *= s;
    }
    if (const double m = std::max(w, h); m > double(kSvgMaxSide)) {  // 单边钳制
        const double s = double(kSvgMaxSide) / m;
        w *= s;
        h *= s;
    }
    if (w * h > double(kSvgMaxPixels)) {  // 像素总量钳制
        const double s = std::sqrt(double(kSvgMaxPixels) / (w * h));
        w *= s;
        h *= s;
    }
    return QSize(std::max(1, int(std::lround(w))), std::max(1, int(std::lround(h))));
}

QByteArray svgSanitize(const QByteArray& svgUtf8) {
    // 关命名空间处理:限定名(如 xlink:href)与 xmlns 声明按原属性直通,
    // 无需重建命名空间前缀,忠实回写。
    QXmlStreamReader reader(svgUtf8);
    reader.setNamespaceProcessing(false);

    QByteArray out;
    QXmlStreamWriter writer(&out);

    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.hasError()) return {};
        switch (reader.tokenType()) {
        case QXmlStreamReader::StartElement: {
            writer.writeStartElement(reader.qualifiedName().toString());
            for (const QXmlStreamAttribute& attr : reader.attributes()) {
                const QString qn = attr.qualifiedName().toString();
                if (qn == QLatin1String("href") || qn.endsWith(QLatin1String(":href"))) {
                    const QString v = attr.value().trimmed().toString();
                    // 仅放行内部片段(#id)与内联 data: URI,丢弃一切外部引用。
                    if (!v.startsWith(QLatin1Char('#')) &&
                        !v.startsWith(QLatin1String("data:"), Qt::CaseInsensitive)) {
                        continue;
                    }
                }
                writer.writeAttribute(qn, attr.value().toString());
            }
            break;
        }
        case QXmlStreamReader::EndElement:
            writer.writeEndElement();
            break;
        case QXmlStreamReader::Characters:
            if (reader.isCDATA())
                writer.writeCDATA(reader.text().toString());
            else
                writer.writeCharacters(reader.text().toString());
            break;
        case QXmlStreamReader::ProcessingInstruction:
            writer.writeProcessingInstruction(reader.processingInstructionTarget().toString(),
                                              reader.processingInstructionData().toString());
            break;
        case QXmlStreamReader::DTD:
            // 丢弃 DTD:去除自定义实体定义(实体膨胀/XXE 面),SVG 渲染不需要。
            break;
        default:
            // StartDocument/EndDocument/Comment/EntityReference 等:丢弃。
            // 未解析实体引用(DTD 已丢)不回写,天然阻断实体膨胀。
            break;
        }
    }
    if (reader.hasError()) return {};
    return out;
}

QByteArray svgBoundedGunzip(const QByteArray& maybeGz, qint64 maxOut) {
    if (!hasGzipMagic(maybeGz)) return maybeGz;  // 明文 SVG 直通
#if defined(JANUS_SVG_HAS_ZLIB)
    z_stream zs;
    std::memset(&zs, 0, sizeof(zs));
    // windowBits 15+32:自动识别 gzip/zlib 头。
    if (inflateInit2(&zs, 15 + 32) != Z_OK) return {};

    zs.next_in  = reinterpret_cast<Bytef*>(const_cast<char*>(maybeGz.constData()));
    zs.avail_in = uInt(maybeGz.size());  // 调用方已用 kSvgMaxInputBytes 保证 < 4GiB

    QByteArray out;
    char buf[64 * 1024];
    int ret = Z_OK;
    do {
        zs.next_out  = reinterpret_cast<Bytef*>(buf);
        zs.avail_out = sizeof(buf);
        ret = inflate(&zs, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END && ret != Z_BUF_ERROR) {
            inflateEnd(&zs);
            return {};  // 坏流
        }
        const qint64 have = qint64(sizeof(buf)) - zs.avail_out;
        if (have > 0) {
            if (qint64(out.size()) + have > maxOut) {  // 解压炸弹:中途 abort
                inflateEnd(&zs);
                return {};
            }
            out.append(buf, int(have));
        }
        if (ret == Z_BUF_ERROR && zs.avail_in == 0) break;  // 截断流:无更多输入
    } while (ret != Z_STREAM_END);

    inflateEnd(&zs);
    return ret == Z_STREAM_END ? out : QByteArray();  // 未正常结束视作坏档
#else
    return {};  // 无 zlib 构建:拒绝 gzip 输入
#endif
}

bool SvgImageSource::canHandle(const QByteArray& /*magic*/, const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext == QStringLiteral("svg")) return true;
    if (ext == QStringLiteral("svgz")) return svgzSupported();
    return false;
}

std::unique_ptr<IImageStream> SvgImageSource::open(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;
    if (f.size() > kSvgMaxInputBytes) return nullptr;         // ① 原始文件上限
    const QByteArray raw = f.readAll();
    f.close();

    const QByteArray plain = svgBoundedGunzip(raw, kSvgMaxDecompressBytes);  // ② 限界解压
    if (plain.isEmpty()) return nullptr;
    const QByteArray clean = svgSanitize(plain);              // ③ 剥离外部引用
    if (clean.isEmpty()) return nullptr;

    QSvgRenderer renderer;
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    renderer.setOptions(QtSvg::Options());  // ④ 不含 AssumeTrustedSource(不继承环境默认)
#endif
    renderer.setAnimationEnabled(false);    // ④ 关动画:静态首帧,worker 线程无 timer
    if (!renderer.load(clean)) return nullptr;
    if (!renderer.isValid()) return nullptr;  // 非 SVG → registry 回退

    QImage img = renderSvg(renderer, svgChooseRasterSize(renderer.defaultSize()));  // ⑤
    if (img.isNull()) return nullptr;
    return std::make_unique<SvgImageStream>(std::move(img));
}

QStringList SvgImageSource::supportedExtensions() const {
    if (svgzSupported())
        return {QStringLiteral("svg"), QStringLiteral("svgz")};
    return {QStringLiteral("svg")};
}

}  // namespace janus::core
