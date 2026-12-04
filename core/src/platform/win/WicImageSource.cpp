#include "WicImageSource.h"

#include "FloatNormalize.h"
#include "WicRuntime.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"
#include "janus/core/ImageAttributes.h"

#include <QColorSpace>
#include <QFileInfo>
#include <QImage>

#include <wincodec.h>
#include <wrl/client.h>

#include <atomic>
#include <limits>
#include <vector>

namespace janus::core {

namespace {

using Microsoft::WRL::ComPtr;

constexpr qint64 kMaxWicPixels = kHardMaxDecodePixels;

std::atomic<qint64> s_maxPixels{kMaxWicPixels};

qint64 maxPixels() { return s_maxPixels.load(std::memory_order_relaxed); }

// ---- 像素格式分类(GUID 白名单;WIC 无「数值表示」查询 API,bpp/通道
// 推断无法区分 half 与 uint16,只能枚举)----

bool isFloatFormat(const WICPixelFormatGUID& f) {
    return f == GUID_WICPixelFormat16bppGrayHalf ||
           f == GUID_WICPixelFormat32bppGrayFloat ||
           f == GUID_WICPixelFormat48bppRGBHalf ||
           f == GUID_WICPixelFormat64bppRGBHalf ||
           f == GUID_WICPixelFormat64bppRGBAHalf ||
           f == GUID_WICPixelFormat64bppPRGBAHalf ||   // T6.2 复核:premul half 勿漏
           f == GUID_WICPixelFormat96bppRGBFloat ||
           f == GUID_WICPixelFormat128bppRGBFloat ||
           f == GUID_WICPixelFormat128bppRGBAFloat ||
           f == GUID_WICPixelFormat128bppPRGBAFloat ||
           f == GUID_WICPixelFormat32bppRGBE;   // radiance HDR 共享指数
}

bool floatHasAlpha(const WICPixelFormatGUID& f) {
    return f == GUID_WICPixelFormat64bppRGBAHalf ||
           f == GUID_WICPixelFormat64bppPRGBAHalf ||
           f == GUID_WICPixelFormat128bppRGBAFloat ||
           f == GUID_WICPixelFormat128bppPRGBAFloat;
}

bool isDeep16Format(const WICPixelFormatGUID& f) {
    return f == GUID_WICPixelFormat16bppGray ||
           f == GUID_WICPixelFormat48bppRGB ||
           f == GUID_WICPixelFormat48bppBGR ||
           f == GUID_WICPixelFormat64bppRGB ||
           f == GUID_WICPixelFormat64bppRGBA ||
           f == GUID_WICPixelFormat64bppBGRA ||
           f == GUID_WICPixelFormat64bppPRGBA ||
           f == GUID_WICPixelFormat64bppPBGRA;
}

bool deep16HasAlpha(const WICPixelFormatGUID& f) {
    return f == GUID_WICPixelFormat64bppRGBA ||
           f == GUID_WICPixelFormat64bppBGRA ||
           f == GUID_WICPixelFormat64bppPRGBA ||
           f == GUID_WICPixelFormat64bppPBGRA;
}

// 读头即弃:每次调用重建 decoder,句柄不驻留跨调用(设计 §2.2,A5 句柄
// 占用同型坑)。
ComPtr<IWICBitmapDecoder> createDecoder(IWICImagingFactory* factory,
                                        const QString&      filePath) {
    if (!factory) return {};
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(
            reinterpret_cast<LPCWSTR>(filePath.utf16()), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &decoder)))
        return {};
    return decoder;
}

bool frameSizeOk(UINT w, UINT h) {
    if (w == 0 || h == 0) return false;
    if (w > UINT(std::numeric_limits<int>::max()) ||
        h > UINT(std::numeric_limits<int>::max()))
        return false;
    return qint64(w) * qint64(h) <= maxPixels();   // 64 位乘防回绕
}

// readFrameScaled 三分支契约(设计 §2.2):空/不小于原图 → 空 QSize
// (=不缩);缩小 → 保比例 bounding(WIC Scaler 与 setScaledSize 同样
// 不保比例,不得直喂)。
QSize boundedTarget(const QSize& full, const QSize& target) {
    if (target.isEmpty()) return {};
    if (target.width() >= full.width() && target.height() >= full.height())
        return {};
    QSize b = full.scaled(target, Qt::KeepAspectRatio).boundedTo(full);
    if (b.width() < 1) b.setWidth(1);
    if (b.height() < 1) b.setHeight(1);
    return b;
}

// float 系:FormatConverter 统一转 128bppRGBAFloat(前置实证 float→float
// 保值不 clamp)→ 两遍归一(统计仅颜色通道,§2.4)。缩放不走 WIC Scaler
// (Fant 对 float 源的位深保真无契约),归一出 8bit 后 QImage::scaled。
QImage decodeFloatFrame(IWICImagingFactory* factory, IWICBitmapSource* frame,
                        UINT w, UINT h, bool hasAlpha, const QSize& target) {
    // 128bpp float 中间缓冲(16Bpp) + 最终 QImage(至多 4Bpp)。
    if (!fitsDecodeWorkingSet(QSize(int(w), int(h)), 20)) return {};

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(factory->CreateFormatConverter(&conv))) return {};
    if (FAILED(conv->Initialize(frame, GUID_WICPixelFormat128bppRGBAFloat,
                                WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeCustom)))
        return {};

    std::vector<float> buf;
    buf.resize(size_t(w) * h * 4);
    const UINT stride = w * 16;
    if (FAILED(conv->CopyPixels(nullptr, stride,
                                UINT(buf.size() * sizeof(float)),
                                reinterpret_cast<BYTE*>(buf.data()))))
        return {};

    floatnorm::Accumulator acc;
    acc.addRgbaPixels(buf.data(), size_t(w) * h);
    const floatnorm::NormParams params = floatnorm::paramsFor(acc);

    QImage out(int(w), int(h),
               hasAlpha ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
    if (out.isNull()) return {};
    for (UINT y = 0; y < h; ++y) {
        const float* src = buf.data() + size_t(y) * w * 4;
        uchar*       dst = out.scanLine(int(y));
        for (UINT x = 0; x < w; ++x) {
            const float* px = src + size_t(x) * 4;
            *dst++ = floatnorm::mapColor(px[0], params);
            *dst++ = floatnorm::mapColor(px[1], params);
            *dst++ = floatnorm::mapColor(px[2], params);
            if (hasAlpha) *dst++ = floatnorm::mapAlpha(px[3]);
        }
    }
    const QSize b = boundedTarget(out.size(), target);
    if (!b.isEmpty())
        out = out.scaled(b, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return out;
}

// T7.2:遍历 ColorContexts 取**首个 Profile 型**如实提取到帧元数据
// (转换单点在 DocumentSession worker,设计 T7 §2.2)。复核修正(中1):
// 只取第一个 context 会在「Exif 色域枚举在前、ICC Profile 在后」的常见
// 相机产物上漏提取。context 数钳 8、长度钳 16MB 防异常声明;失败一律
// 静默(WIC 兜底流量低,尽力语义)。
void applyWicColorContext(IWICImagingFactory* factory,
                          IWICBitmapFrameDecode* frame, QImage& img) {
    UINT count = 0;
    if (FAILED(frame->GetColorContexts(0, nullptr, &count)) || count == 0)
        return;
    constexpr UINT kMaxContexts = 8;
    count = std::min(count, kMaxContexts);
    std::vector<ComPtr<IWICColorContext>> owners(count);
    std::vector<IWICColorContext*>        raw(count);
    for (UINT i = 0; i < count; ++i) {
        if (FAILED(factory->CreateColorContext(&owners[i]))) return;
        raw[i] = owners[i].Get();
    }
    UINT got = 0;
    if (FAILED(frame->GetColorContexts(count, raw.data(), &got)) || got == 0)
        return;
    constexpr UINT kMaxIccBytes = 16u * 1024 * 1024;
    for (UINT i = 0; i < got; ++i) {
        WICColorContextType type{};
        if (FAILED(raw[i]->GetType(&type)) || type != WICColorContextProfile)
            continue;
        UINT len = 0;
        if (FAILED(raw[i]->GetProfileBytes(0, nullptr, &len)) || len == 0 ||
            len > kMaxIccBytes)
            continue;
        QByteArray buf(int(len), Qt::Uninitialized);
        UINT written = 0;
        if (FAILED(raw[i]->GetProfileBytes(
                len, reinterpret_cast<BYTE*>(buf.data()), &written)) ||
            written == 0)
            continue;
        const QColorSpace cs = QColorSpace::fromIccProfile(buf);
        if (cs.isValid()) {
            img.setColorSpace(cs);
            return;
        }
    }
}

QImage decodeFrame(const QString& filePath, int index, const QSize& target) {
    // 调用级 COM 守卫(T6.1 复核修正):栈上配对,零 TLS/loader lock。
    wic::ComCallGuard com;
    if (!com.usable()) return {};
    auto factoryPtr = wic::createFactory();
    auto* factory   = factoryPtr.Get();
    if (!factory) return {};
    auto decoder = createDecoder(factory, filePath);
    if (!decoder) return {};

    UINT frameCount = 0;
    if (FAILED(decoder->GetFrameCount(&frameCount)) || index < 0 ||
        UINT(index) >= frameCount)
        return {};
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(UINT(index), &frame))) return {};

    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h))) return {};
    if (!frameSizeOk(w, h)) return {};   // 多帧尺寸可逐帧异构,逐帧再验

    WICPixelFormatGUID fmt{};
    if (FAILED(frame->GetPixelFormat(&fmt))) return {};

    if (isFloatFormat(fmt))
        return decodeFloatFrame(factory, frame.Get(), w, h, floatHasAlpha(fmt),
                                target);

    // WIC converter/decoder 中间面与输出图可重叠；16-bit 路径按
    // 16Bpp，普通路径按 12Bpp 保守收口。
    if (!fitsDecodeWorkingSet(QSize(int(w), int(h)),
                              isDeep16Format(fmt) ? 16 : 12))
        return {};

    IWICBitmapSource*        src = frame.Get();
    ComPtr<IWICBitmapScaler> scaler;
    QSize                    outSize{int(w), int(h)};
    if (const QSize b = boundedTarget(outSize, target); !b.isEmpty()) {
        if (FAILED(factory->CreateBitmapScaler(&scaler))) return {};
        if (FAILED(scaler->Initialize(frame.Get(), UINT(b.width()),
                                      UINT(b.height()),
                                      WICBitmapInterpolationModeFant)))
            return {};
        src     = scaler.Get();
        outSize = b;
    }

    // 16bpc 直通 64bppRGBA(A1 高位深惯例;无 alpha 源转换器补满量程,
    // 恰合 RGBX64 约定);其余统一 straight BGRA → ARGB32(内存布局同
    // BGRA 小端,缓存真值格式,设计 §2.3 有意弃 PBGRA)。
    const bool deep = isDeep16Format(fmt);
    const WICPixelFormatGUID dstFmt =
        deep ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppBGRA;
    const QImage::Format qtFmt =
        deep ? (deep16HasAlpha(fmt) ? QImage::Format_RGBA64
                                    : QImage::Format_RGBX64)
             : QImage::Format_ARGB32;

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(factory->CreateFormatConverter(&conv))) return {};
    if (FAILED(conv->Initialize(src, dstFmt, WICBitmapDitherTypeNone, nullptr,
                                0.0, WICBitmapPaletteTypeCustom)))
        return {};

    QImage out(outSize, qtFmt);
    if (out.isNull()) return {};
    if (FAILED(conv->CopyPixels(nullptr, UINT(out.bytesPerLine()),
                                UINT(out.sizeInBytes()), out.bits())))
        return {};
    applyWicColorContext(factory, frame.Get(), out);   // T7.2(float 路径豁免)
    return out;
}

class WicImageStream final : public IImageStream {
public:
    WicImageStream(QString filePath, QSize size, int frameCount)
        : m_filePath(std::move(filePath)), m_size(size),
          m_frameCount(frameCount) {}

    QSize  size() const noexcept override { return m_size; }
    int    frameCount() const noexcept override { return m_frameCount; }
    QImage readFrame(int index) override {
        janus::base::HeavyWorkPermit permit;
        return decodeFrame(m_filePath, index, {});
    }
    QImage readFrameScaled(int index, const QSize& targetSize) override {
        janus::base::HeavyWorkPermit permit;
        return decodeFrame(m_filePath, index, targetSize);
    }

private:
    QString m_filePath;
    QSize   m_size;
    int     m_frameCount = 1;
};

bool hasIsoBmffImageBrand(const QByteArray& magic) {
    // ISO-BMFF:偏移 4 为 'ftyp',偏移 8 为品牌。只认 HEIF/AVIF 图像家族
    // (mp4/mov 等视频品牌不认领——认了也打不开,徒增无谓 decoder 尝试)。
    if (magic.size() < 12 || magic.mid(4, 4) != "ftyp") return false;
    static const QList<QByteArray> kBrands{
        "heic", "heix", "hevc", "hevx", "heim", "heis", "hevm", "hevs",
        "mif1", "msf1", "avif", "avis",
    };
    return kBrands.contains(magic.mid(8, 4));
}

}  // namespace

void WicImageSource::setMaxPixelsForTest(qint64 px) {
    s_maxPixels.store(px > 0 ? px : kMaxWicPixels, std::memory_order_relaxed);
}

bool WicImageSource::canHandle(const QByteArray& magic,
                               const QString&    filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (supportedExtensions().contains(ext)) return true;

    // 常见容器魔数(Qt 读头失败后的二次机会,原 OpenCV 兜底职责)+ WIC
    // 特有(JXR/DDS/HEIF 家族)。认领后解不出 → open null → 回退闭环。
    static const QList<QByteArray> kMagics{
        QByteArray("\x89PNG", 4),
        QByteArray("\xFF\xD8\xFF", 3),           // JPEG
        QByteArray("GIF8", 4),
        QByteArray("BM", 2),
        QByteArray("RIFF", 4),                   // WebP 容器
        QByteArray::fromHex("4949BC"),           // JXR(II\xBC,前置实证)
        QByteArray("DDS ", 4),
    };
    for (const auto& m : kMagics)
        if (magic.startsWith(m)) return true;
    if (!isRawExtension(ext)) {
        static const QList<QByteArray> kTiffMagics{
            QByteArray::fromHex("49492A00"),     // TIFF LE
            QByteArray::fromHex("4D4D002A"),     // TIFF BE
        };
        for (const auto& m : kTiffMagics)
            if (magic.startsWith(m)) return true;
    }
    return hasIsoBmffImageBrand(magic);
}

std::unique_ptr<IImageStream> WicImageSource::open(const QString& filePath) {
    wic::ComCallGuard com;
    if (!com.usable()) return nullptr;
    auto factory = wic::createFactory();
    auto decoder = createDecoder(factory.Get(), filePath);
    if (!decoder) return nullptr;

    UINT frameCount = 0;
    if (FAILED(decoder->GetFrameCount(&frameCount)) || frameCount == 0)
        return nullptr;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return nullptr;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h))) return nullptr;
    if (!frameSizeOk(w, h)) return nullptr;   // 分配前拒绝(门禁根治点)

    return std::make_unique<WicImageStream>(
        filePath, QSize(int(w), int(h)),
        int(qMin<UINT>(frameCount, UINT(std::numeric_limits<int>::max()))));
    // decoder/frame 随作用域释放:open 仅读头,句柄零驻留。
}

QStringList WicImageSource::supportedExtensions() const {
    // 只报 WIC 内建且 Qt/专用源没有的(jxr 三别名 + dds);不报 avif/heic
    // ——系统扩展装了才能解,报了是「对话框可选但打不开」的假可用
    // (设计 §2.6;heic 由 HeifImageSource 权威上报)。
    return {
        QStringLiteral("jxr"),
        QStringLiteral("wdp"),
        QStringLiteral("hdp"),
        QStringLiteral("dds"),
    };
}

}  // namespace janus::core
