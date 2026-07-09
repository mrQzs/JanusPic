#include "HeifImageSource.h"

#include <libheif/heif.h>
#include <libheif/heif_items.h>

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSet>

#include <cstring>
#include <memory>

namespace janus::core {

namespace {

// RAII:libheif C 句柄的独占包装(异常/早退路径不泄漏)。
struct CtxDeleter    { void operator()(heif_context* p) const { heif_context_free(p); } };
struct HandleDeleter { void operator()(heif_image_handle* p) const { heif_image_handle_release(p); } };
struct ImageDeleter  { void operator()(heif_image* p) const { heif_image_release(p); } };
using CtxPtr    = std::unique_ptr<heif_context, CtxDeleter>;
using HandlePtr = std::unique_ptr<heif_image_handle, HandleDeleter>;
using ImagePtr  = std::unique_ptr<heif_image, ImageDeleter>;

// Codex 复核(中):mif1/msf1 是 MIAF 通用 brand,AVIF 也可能用——brand
// 只做粗分流,「主项编码是否可解」由 open() 的 primaryDecodable 钉死,
// 不可解则返回 nullptr 让 registry 回退,避免本源吃死文件。
constexpr uint32_t fourcc(const char (&s)[5]) {
    return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16) |
           (uint32_t(uint8_t(s[2])) << 8) | uint32_t(uint8_t(s[3]));
}

// 主图像项的编码是否为当前构建可解:
// - hvc1(HEVC)/unci(ISO 23001-17 无压缩)按编入的解码器查询;
// - grid/iden/iovl 派生项放行(iPhone 大图即 grid 拼 HEVC tile,tile 编码
//   在子项,逐项深查得不偿失——若真是 AVIF-grid,readFrame 失败为可接受
//   灰区,注释声明);
// - av01 及其他未知编码(jpeg/j2k1/vvc1…)一律判不可解 → open 返回空。
bool primaryDecodable(heif_context* ctx, heif_image_handle* handle) {
    const uint32_t type =
        heif_item_get_item_type(ctx, heif_image_handle_get_item_id(handle));
    if (type == fourcc("grid") || type == fourcc("iden") || type == fourcc("iovl"))
        return true;
    heif_compression_format fmt = heif_compression_undefined;
    if (type == fourcc("hvc1"))
        fmt = heif_compression_HEVC;
    else if (type == fourcc("unci"))
        fmt = heif_compression_uncompressed;
    else if (type == fourcc("av01"))
        fmt = heif_compression_AV1;
    if (fmt == heif_compression_undefined) return false;
    return heif_have_decoder_for_format(fmt) != 0;
}

// ftyp 主/兼容 brand 判定:HEIF 容器前 12 字节为 [size][ftyp][brand]。
// 只认 HEVC 系与 MIAF 通用 brand(avif 交给将来 AVIF 后端,当前构建
// 未编入 AV1 解码器,认了也解不开)。
bool hasHeifMagic(const QByteArray& magic) {
    if (magic.size() < 12) return false;
    if (std::memcmp(magic.constData() + 4, "ftyp", 4) != 0) return false;
    static const QSet<QByteArray> kBrands{
        "heic", "heix", "hevc", "hevx", "heim", "heis", "mif1", "msf1"};
    return kBrands.contains(QByteArray(magic.constData() + 8, 4));
}

// 解码一帧:>8bit 源直通 RGBA64(A1 高位深管线),8bit 走 ARGB32 现状。
// bpp∈(8,16):libheif 输出值域为 0..(2^bpp-1) 存于 16bit 槽,乘法映射
// 扩到满量程(v*65535/maxIn,10/12bit HDR HEIC 无样张,扩位语义留人工
// ——先例 RAW A6);bpp==16(无压缩 HEIF)已满量程,恒等映射直拷。
// T7.2:色彩 profile 如实提取到帧元数据(转换单点在 DocumentSession
// worker,设计 T7 §2.2)。ICC 型(prof/rICC)经 fromIccProfile 解析,
// 长度钳 16MB;nclx 白名单仅 Display-P3(sRGB 不设——本就是默认消费
// 语义);HDR(BT.2020/PQ/HLG)与未识别组合不设不转(设计 §1 非目标,
// 无 tone-map 的强转错得更离谱)。失败一律静默(维持现状)。
void applyHeifColorProfile(heif_image_handle* handle, QImage& img) {
    const heif_color_profile_type type =
        heif_image_handle_get_color_profile_type(handle);
    if (type == heif_color_profile_type_prof ||
        type == heif_color_profile_type_rICC) {
        const size_t len = heif_image_handle_get_raw_color_profile_size(handle);
        constexpr size_t kMaxIccBytes = 16u * 1024 * 1024;
        if (len == 0 || len > kMaxIccBytes) return;
        QByteArray buf(int(len), Qt::Uninitialized);
        if (heif_image_handle_get_raw_color_profile(handle, buf.data()).code !=
            heif_error_Ok)
            return;
        const QColorSpace cs = QColorSpace::fromIccProfile(buf);
        if (cs.isValid()) img.setColorSpace(cs);
        return;
    }
    if (type == heif_color_profile_type_nclx) {
        heif_color_profile_nclx* nclx = nullptr;
        if (heif_image_handle_get_nclx_color_profile(handle, &nclx).code !=
                heif_error_Ok ||
            !nclx)
            return;
        if (nclx->color_primaries == heif_color_primaries_SMPTE_EG_432_1 &&
            nclx->transfer_characteristics ==
                heif_transfer_characteristic_IEC_61966_2_1)
            img.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        heif_nclx_color_profile_free(nclx);
    }
}

QImage decodePrimary(heif_image_handle* handle) {
    // R1/T4.2:大分配点(heif_decode_image)之前按容器声明尺寸拦超限——
    // 纯函数边界由 tHeifImageSource::pixelLimitBoundary 钉死。
    if (!heifWithinPixelLimit(heif_image_handle_get_width(handle),
                              heif_image_handle_get_height(handle)))
        return {};

    const int  bpp      = heif_image_handle_get_luma_bits_per_pixel(handle);
    const bool deep     = bpp > 8;
    const bool hasAlpha = heif_image_handle_has_alpha_channel(handle) != 0;

    heif_image* rawImg = nullptr;
    const heif_error err = heif_decode_image(
        handle, &rawImg, heif_colorspace_RGB,
        deep ? heif_chroma_interleaved_RRGGBBAA_LE : heif_chroma_interleaved_RGBA,
        nullptr);
    if (err.code != heif_error_Ok || !rawImg) return {};
    ImagePtr img(rawImg);

    const int w = heif_image_get_primary_width(img.get());
    const int h = heif_image_get_primary_height(img.get());
    if (w <= 0 || h <= 0) return {};
    size_t stride = 0;
    const uint8_t* src = heif_image_get_plane_readonly2(
        img.get(), heif_channel_interleaved, &stride);
    if (!src) return {};

    if (deep) {
        QImage out(w, h, hasAlpha ? QImage::Format_RGBA64 : QImage::Format_RGBX64);
        if (out.isNull()) return {};
        const quint32 maxIn = (bpp >= 16) ? 65535u : ((1u << bpp) - 1u);
        for (int y = 0; y < h; ++y) {
            const auto* in = reinterpret_cast<const quint16*>(src + size_t(y) * stride);
            auto* dst = reinterpret_cast<quint16*>(out.scanLine(y));
            if (maxIn == 65535u) {
                std::memcpy(dst, in, size_t(w) * 8);
            } else {
                for (int i = 0; i < w * 4; ++i)
                    dst[i] = quint16((quint32(in[i]) * 65535u + maxIn / 2) / maxIn);
            }
            if (!hasAlpha) {   // RGBX64 约定 X=65535(16f 先例)
                for (int x = 0; x < w; ++x) dst[size_t(x) * 4 + 3] = 65535;
            }
        }
        applyHeifColorProfile(handle, out);   // T7.2
        return out;
    }

    QImage out(w, h, QImage::Format_RGBA8888);
    if (out.isNull()) return {};
    for (int y = 0; y < h; ++y)
        std::memcpy(out.scanLine(y), src + size_t(y) * stride, size_t(w) * 4);
    QImage converted = out.convertToFormat(hasAlpha ? QImage::Format_ARGB32
                                                    : QImage::Format_RGB32);
    applyHeifColorProfile(handle, converted);   // T7.2
    return converted;
}

// 流:open 时仅解析容器(轻),readFrame 才解码;文件字节须存活到解码完
// (read_from_memory_without_copy 引用外部缓冲),由本流持有。
class HeifStream final : public IImageStream {
public:
    HeifStream(QByteArray bytes, CtxPtr ctx, HandlePtr handle, QSize size)
        : m_bytes(std::move(bytes)), m_ctx(std::move(ctx)),
          m_handle(std::move(handle)), m_size(size) {}

    QSize  size() const noexcept override { return m_size; }
    QImage readFrame(int index) override {
        if (index != 0 || !m_handle) return {};
        return decodePrimary(m_handle.get());
    }

private:
    QByteArray m_bytes;
    CtxPtr     m_ctx;
    HandlePtr  m_handle;
    QSize      m_size;
};

}  // namespace

bool HeifImageSource::canHandle(const QByteArray& magic, const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext == QStringLiteral("heic") || ext == QStringLiteral("heif") ||
        ext == QStringLiteral("hif"))
        return true;
    return hasHeifMagic(magic);
}

std::unique_ptr<IImageStream> HeifImageSource::open(const QString& filePath) {
    // 经 QFile 全量读入内存再解析:libheif 的 read_from_file 走 ANSI fopen,
    // Windows 中文路径不安全;HEIC 文件量级为 MB,内存读代价可忽略。
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;
    // R1/T4.2 Codex 复核(中):readAll 前文件级上限——像素门禁在解码入口,
    // 管不住超大伪 HEIF 文件本身的整读分配(与 OpenCV 源同口径 512MB)。
    if (f.size() > 512LL * 1024 * 1024) return nullptr;
    QByteArray bytes = f.readAll();
    f.close();
    if (bytes.size() < 12) return nullptr;

    CtxPtr ctx(heif_context_alloc());
    if (!ctx) return nullptr;
    const heif_error rerr = heif_context_read_from_memory_without_copy(
        ctx.get(), bytes.constData(), size_t(bytes.size()), nullptr);
    if (rerr.code != heif_error_Ok) return nullptr;

    heif_image_handle* rawHandle = nullptr;
    if (heif_context_get_primary_image_handle(ctx.get(), &rawHandle).code !=
            heif_error_Ok || !rawHandle)
        return nullptr;
    HandlePtr handle(rawHandle);

    // 主项编码不可解(如 mif1 容器装 AVIF 而本构建无 AV1)→ 让位 registry
    // 回退,不吃死文件(Codex 复核中级项)。
    if (!primaryDecodable(ctx.get(), handle.get())) return nullptr;

    // handle 尺寸为 ispe/irot/imir 变换后的显示尺寸(libheif 默认应用变换)。
    const QSize size(heif_image_handle_get_width(handle.get()),
                     heif_image_handle_get_height(handle.get()));
    if (size.isEmpty()) return nullptr;

    // R1/T6.3 Codex 复核(中):open 阶段即拒超限——此前像素门仅在
    // readFrame 的 decodePrimary,超限 HEIF 被本流吃住(读头成功解码失败
    // 不回退),设计「专用源拒绝→兜底接管(同口径护栏)」在 HEIF 上
    // 不可达。open null 让位回退链:WIC ftyp 认领→读头同口径拒→错误态,
    // 「回退不绕护栏」真实成立。decodePrimary 的门保留(防绕 open 的
    // 调用面);无超限样张,调用点按 pixelLimitBoundary 先例审查信任。
    if (!heifWithinPixelLimit(size.width(), size.height())) return nullptr;

    return std::make_unique<HeifStream>(std::move(bytes), std::move(ctx),
                                        std::move(handle), size);
}

QStringList HeifImageSource::supportedExtensions() const {
    return {QStringLiteral("heic"), QStringLiteral("heif"), QStringLiteral("hif")};
}

}  // namespace janus::core
