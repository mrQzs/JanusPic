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
// F19:av01 在 dav1d 编入构建下判可解,AVIF 走通;旧构建照旧拒收回退。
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

}  // namespace

// F19:能力查询——构建期 ENABLE_PLUGIN_LOADING=OFF,解码器集合恒定,
// 无缓存必要;dav1d 静态编入时恒真,旧 3rdparty(无 AV1 后端)恒假。
bool heifHasAv1Decoder() noexcept {
    return heif_have_decoder_for_format(heif_compression_AV1) != 0;
}

// F19 §3.1:认领口径纯函数——HEVC 系恒认;avif 随能力(假可用防线,
// 旧构建下 avif 留给 WIC 兜底链,省一次注定失败的 open)。
bool heifAcceptsExtension(const QString& ext, bool hasAv1) {
    if (ext == QStringLiteral("heic") || ext == QStringLiteral("heif") ||
        ext == QStringLiteral("hif"))
        return true;
    return hasAv1 && ext == QStringLiteral("avif");
}

// ftyp 主/兼容 brand 判定:HEIF 容器前 12 字节为 [size][ftyp][brand]。
// HEVC 系与 MIAF 通用 brand(mif1/msf1)恒认——通用 brand 装 av01 时
// 由 open 的 primaryDecodable 兜底;avif/avis 随 AV1 能力(F19)。
// mif3(低开销 mini box)暂不认:WIC 兜底同样不认,口径一致;带 avif
// 扩展名的 mif3 仍由扩展名分流进本源(样张 simple_osm 系即此形态)。
bool heifAcceptsMagic(const QByteArray& magic, bool hasAv1) {
    if (magic.size() < 12) return false;
    if (std::memcmp(magic.constData() + 4, "ftyp", 4) != 0) return false;
    const QByteArray brand(magic.constData() + 8, 4);
    static const QSet<QByteArray> kHevcBrands{
        "heic", "heix", "hevc", "hevx", "heim", "heis", "mif1", "msf1"};
    if (kHevcBrands.contains(brand)) return true;
    static const QSet<QByteArray> kAv1Brands{"avif", "avis"};
    return hasAv1 && kAv1Brands.contains(brand);
}

QStringList heifSupportedExtensions(bool hasAv1) {
    QStringList out{QStringLiteral("heic"), QStringLiteral("heif"),
                    QStringLiteral("hif")};
    if (hasAv1) out << QStringLiteral("avif");
    return out;
}

namespace {

// F19 §3.2:nclx passthrough 白名单——判据仅 primaries+transfer 两维
// (matrix/range 是 YCbCr 解释维度,由 libheif 依信令处理,与 RGB 侧
// QColorSpace 贴标正交;四轮审定案)。初版仅 Display-P3(P3-D65 +
// sRGB transfer,浏览器导出 P3 AVIF/HEIC 的标准组合);扩项须同步扩
// 贴标映射与用例矩阵(设计 §5.3-7)。
bool nclxInPassthroughWhitelist(const heif_color_profile_nclx* nclx) {
    return nclx &&
           nclx->color_primaries == heif_color_primaries_SMPTE_EG_432_1 &&
           nclx->transfer_characteristics ==
               heif_transfer_characteristic_IEC_61966_2_1;
}

// F19 §3.2 规则2:passthrough 开启决策(版本闸已过为前提)——
// ICC 存在(prof/rICC;共存时该 getter 优先返回 ICC)即开:nclx 驱动的
// primaries/transfer 转换从根上不发生,贴 ICC 恒自洽(三轮审高级项:
// 「handle 无 nclx ⇒ 未转换」在 ICC+VUI-only 下不成立,本判据不依赖它);
// 否则 nclx tuple 精确命中白名单才开。其余组合(缺失/unspecified/sRGB/
// HDR/其他 SDR)走 libheif 默认「转 sRGB」(heif_decoding.h v10 注释)。
bool shouldEnablePassthrough(heif_image_handle* handle) {
    const heif_color_profile_type type =
        heif_image_handle_get_color_profile_type(handle);
    if (type == heif_color_profile_type_prof ||
        type == heif_color_profile_type_rICC)
        return true;
    if (type != heif_color_profile_type_nclx) return false;
    heif_color_profile_nclx* nclx = nullptr;
    if (heif_image_handle_get_nclx_color_profile(handle, &nclx).code !=
            heif_error_Ok ||
        !nclx)
        return false;
    const bool hit = nclxInPassthroughWhitelist(nclx);
    heif_nclx_color_profile_free(nclx);
    return hit;
}

// T7.2/F19 §3.2 规则3:色彩 profile 如实提取到帧元数据(转换单点在
// DocumentSession worker,设计 T7 §2.2)。
// - ICC(prof/rICC,handle 侧读 raw):经 fromIccProfile 解析,长度钳
//   16MB。passthroughActive 时像素未被 nclx 转换,贴标自洽;闸未过
//   (旧 heif.dll)维持现状贴标——ICC+nclx/VUI 共存的错配是受版本闸
//   限制的兼容降级面(fixtures README「已知限制」,四轮审可接受项);
// - nclx:仅 passthrough 生效时才可能贴(否则像素已被 libheif 转 sRGB,
//   贴源标签即二次解释——首轮审高级项的根修);从**解码后 image** 读
//   (handle getter 只返回 colr box,不含码流 VUI;image 反映实际输出
//   语义)→ 白名单映射 DisplayP3;sRGB/其余不贴=默认消费语义。
// 失败一律静默(维持现状)。
void applyHeifColorProfile(heif_image_handle* handle, const heif_image* img,
                           bool passthroughActive, QImage& out) {
    const heif_color_profile_type handleType =
        heif_image_handle_get_color_profile_type(handle);
    if (handleType == heif_color_profile_type_prof ||
        handleType == heif_color_profile_type_rICC) {
        const size_t len = heif_image_handle_get_raw_color_profile_size(handle);
        constexpr size_t kMaxIccBytes = 16u * 1024 * 1024;
        if (len == 0 || len > kMaxIccBytes) return;
        QByteArray buf(int(len), Qt::Uninitialized);
        if (heif_image_handle_get_raw_color_profile(handle, buf.data()).code !=
            heif_error_Ok)
            return;
        const QColorSpace cs = QColorSpace::fromIccProfile(buf);
        if (cs.isValid()) out.setColorSpace(cs);
        return;
    }
    if (!passthroughActive) return;
    // 优先读解码后 image(输出语义权威);实测 1.23.1 passthrough 下输出
    // image 不携带 nclx(err=10 profile 不存在)→ 回退 handle colr——
    // passthrough 由白名单**主动开启**,已保证 primaries/transfer 转换
    // 未发生,此时 handle colr 即输出语义(VUI-only 无 colr 的文件在
    // shouldEnablePassthrough 即拒,进不了本分支,不依赖「无 colr ⇒
    // 未转换」推断;若将来 libheif 开始填充输出 profile,image 侧优先
    // 自动生效)。
    heif_color_profile_nclx* nclx = nullptr;
    if (heif_image_get_nclx_color_profile(img, &nclx).code != heif_error_Ok ||
        !nclx) {
        nclx = nullptr;
        if (heif_image_handle_get_nclx_color_profile(handle, &nclx).code !=
                heif_error_Ok ||
            !nclx)
            return;
    }
    if (nclxInPassthroughWhitelist(nclx))
        out.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    heif_nclx_color_profile_free(nclx);
}

// RAII:decoding options(F19——此前空 options,libheif 默认把输出转
// sRGB,而贴标读原始 handle,P3 像素被二次解释;设计 §3.2)。
struct OptionsDeleter {
    void operator()(heif_decoding_options* p) const { heif_decoding_options_free(p); }
};
using OptionsPtr = std::unique_ptr<heif_decoding_options, OptionsDeleter>;

QImage decodePrimary(heif_image_handle* handle) {
    // R1/T4.2:大分配点(heif_decode_image)之前按容器声明尺寸拦超限——
    // 纯函数边界由 tHeifImageSource::pixelLimitBoundary 钉死。
    if (!heifWithinPixelLimit(heif_image_handle_get_width(handle),
                              heif_image_handle_get_height(handle)))
        return {};

    const int  bpp      = heif_image_handle_get_luma_bits_per_pixel(handle);
    const bool deep     = bpp > 8;
    const bool hasAlpha = heif_image_handle_has_alpha_channel(handle) != 0;

    // F19 §3.2 规则1/2:版本闸过了才触碰 v10 passthrough 字段(旧
    // heif.dll 的 options 更小,写之即堆越界);闸不过 → nullptr options
    // 走现状路径且 applyHeifColorProfile 跳过 nclx 贴标。
    OptionsPtr opts(heif_decoding_options_alloc());
    const bool gateOk =
        heifOptionsAllowPassthrough(opts != nullptr, opts ? opts->version : 0);
    bool passthrough = false;
    if (gateOk && shouldEnablePassthrough(handle)) {
        opts->output_image_nclx_profile_passthrough = 1;
        passthrough = true;
    }

    heif_image* rawImg = nullptr;
    const heif_error err = heif_decode_image(
        handle, &rawImg, heif_colorspace_RGB,
        deep ? heif_chroma_interleaved_RRGGBBAA_LE : heif_chroma_interleaved_RGBA,
        gateOk ? opts.get() : nullptr);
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
        // F19 §3.2 规则4:扩位按**解码后** plane 实际位深(handle 声明
        // 与输出理论可不一致,解码后口径是真值;首轮审中级项)。
        int outBpp = heif_image_get_bits_per_pixel_range(img.get(),
                                                         heif_channel_interleaved);
        if (outBpp <= 0 || outBpp > 16) outBpp = bpp;   // 防御:异常回退声明值
        const quint32 maxIn = (outBpp >= 16) ? 65535u : ((1u << outBpp) - 1u);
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
        applyHeifColorProfile(handle, img.get(), passthrough, out);   // T7.2/F19
        return out;
    }

    QImage out(w, h, QImage::Format_RGBA8888);
    if (out.isNull()) return {};
    for (int y = 0; y < h; ++y)
        std::memcpy(out.scanLine(y), src + size_t(y) * stride, size_t(w) * 4);
    QImage converted = out.convertToFormat(hasAlpha ? QImage::Format_ARGB32
                                                    : QImage::Format_RGB32);
    applyHeifColorProfile(handle, img.get(), passthrough, converted);   // T7.2/F19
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
    // F19:薄壳——认领口径在纯函数(双分支恒测),此处只注入真实能力。
    const bool hasAv1 = heifHasAv1Decoder();
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (heifAcceptsExtension(ext, hasAv1)) return true;
    return heifAcceptsMagic(magic, hasAv1);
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
    return heifSupportedExtensions(heifHasAv1Decoder());
}

}  // namespace janus::core
