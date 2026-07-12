// F20(规划P36)片1 · JXL 测试样张生成器(设计 §5.4「生成器通道」)。
// cjxl 命令行无法表达的形态在此显式构造:混合位深(RGB8+A16)、
// linear-gray+alpha(直α/预乘)、两帧动画、ICC 透传、P3 enum 有损。
// 用法:jxl_fixture_gen <输出目录> <p3.icc 路径>
// 构建:对 libjxl v0.12.0 tools 构建树静态链接(命令见
// docs/2026-07-12-libjxl-构建说明.md),产物 .jxl 入仓即 fixture,
// 本程序不进产品构建面。
#include <jxl/encode.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#define REQ(cond, msg)                                        \
    do {                                                      \
        if (!(cond)) {                                        \
            std::printf("FAIL: %s\n", msg);                   \
            return false;                                     \
        }                                                     \
    } while (0)

namespace {

std::vector<uint8_t> readAll(const char* p) {
    std::vector<uint8_t> v;
    FILE* f = std::fopen(p, "rb");
    if (!f) return v;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    v.resize(static_cast<size_t>(n));
    if (std::fread(v.data(), 1, v.size(), f) != v.size()) v.clear();
    std::fclose(f);
    return v;
}

bool writeAll(const std::string& p, const std::vector<uint8_t>& v) {
    FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(v.data(), 1, v.size(), f) == v.size();
    std::fclose(f);
    return ok;
}

// 编码器包装:所有 fixture 共用「配置回调 + 帧回调」骨架,输出到文件。
struct Encoder {
    JxlEncoder* enc = nullptr;
    JxlEncoderFrameSettings* fs = nullptr;

    ~Encoder() {
        if (enc) JxlEncoderDestroy(enc);
    }
    bool init() {
        enc = JxlEncoderCreate(nullptr);
        REQ(enc, "encoder create");
        fs = JxlEncoderFrameSettingsCreate(enc, nullptr);
        REQ(fs, "frame settings");
        return true;
    }
    bool lossless() {
        REQ(JxlEncoderSetFrameDistance(fs, 0.0f) == JXL_ENC_SUCCESS, "distance 0");
        REQ(JxlEncoderSetFrameLossless(fs, JXL_TRUE) == JXL_ENC_SUCCESS, "lossless");
        return true;
    }
    bool drainTo(const std::string& path) {
        JxlEncoderCloseInput(enc);  // void:标记输入完结,ProcessOutput 才会收尾
        std::vector<uint8_t> out(64 * 1024);
        uint8_t* next = out.data();
        size_t avail = out.size();
        for (;;) {
            const JxlEncoderStatus st = JxlEncoderProcessOutput(enc, &next, &avail);
            if (st == JXL_ENC_SUCCESS) break;
            REQ(st == JXL_ENC_NEED_MORE_OUTPUT, "process output");
            const size_t used = out.size() - avail;
            out.resize(out.size() * 2);
            next = out.data() + used;
            avail = out.size() - used;
        }
        out.resize(out.size() - avail);
        REQ(writeAll(path, out), "write file");
        std::printf("wrote %s (%zu bytes)\n", path.c_str(), out.size());
        return true;
    }
};

JxlBasicInfo baseInfo(uint32_t w, uint32_t h, uint32_t colorBits,
                      uint32_t colorCh, uint32_t alphaBits, bool premul) {
    JxlBasicInfo info;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = w;
    info.ysize = h;
    info.bits_per_sample = colorBits;
    info.exponent_bits_per_sample = 0;
    info.num_color_channels = colorCh;
    info.alpha_bits = alphaBits;
    info.alpha_exponent_bits = 0;
    info.alpha_premultiplied = premul ? JXL_TRUE : JXL_FALSE;
    info.num_extra_channels = alphaBits > 0 ? 1 : 0;
    info.uses_original_profile = JXL_TRUE;  // 无损透传;有损张单独覆写
    return info;
}

JxlColorEncoding srgbEncoding(bool gray) {
    JxlColorEncoding c;
    JxlColorEncodingSetToSRGB(&c, gray ? JXL_TRUE : JXL_FALSE);
    return c;
}

JxlColorEncoding linearGrayEncoding() {
    JxlColorEncoding c;
    JxlColorEncodingSetToLinearSRGB(&c, JXL_TRUE);
    return c;
}

// 1) RGB8 + A16:色 8bit 三通道 AddImageFrame,α 16bit 走独立
//    extra channel buffer(cjxl 对 RGBA16 输入只能得 RGB16+A16,
//    四轮审中级项的根因,此处显式分设位深)。
bool genRgb8A16(const std::string& out) {
    Encoder e;
    if (!e.init() || !e.lossless()) return false;
    JxlBasicInfo info = baseInfo(3, 1, 8, 3, 16, false);
    REQ(JxlEncoderSetBasicInfo(e.enc, &info) == JXL_ENC_SUCCESS, "basic info");
    JxlExtraChannelInfo alpha;
    JxlEncoderInitExtraChannelInfo(JXL_CHANNEL_ALPHA, &alpha);
    alpha.bits_per_sample = 16;
    alpha.exponent_bits_per_sample = 0;
    REQ(JxlEncoderSetExtraChannelInfo(e.enc, 0, &alpha) == JXL_ENC_SUCCESS,
        "alpha info");
    const JxlColorEncoding color = srgbEncoding(false);
    REQ(JxlEncoderSetColorEncoding(e.enc, &color) == JXL_ENC_SUCCESS, "color");

    const uint8_t rgb[9] = {255, 0, 0, 0, 255, 0, 0, 0, 255};
    const JxlPixelFormat fmtRgb{3, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    REQ(JxlEncoderAddImageFrame(e.fs, &fmtRgb, rgb, sizeof rgb) ==
            JXL_ENC_SUCCESS,
        "add frame");
    const uint16_t a16[3] = {0, 32768, 65535};
    const JxlPixelFormat fmtA{1, JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};
    REQ(JxlEncoderSetExtraChannelBuffer(e.fs, &fmtA, a16, sizeof a16, 0) ==
            JXL_ENC_SUCCESS,
        "alpha buffer");
    return e.drainTo(out);
}

// 2/3) linear-gray + α(直α / 预乘):灰 8bit+α 8bit 交错双通道;
//     预乘张灰值已按 α 预乘(α=0 → 灰=0),供 §5.2 预乘矩阵行取真值。
bool genLinearGrayAlpha(const std::string& out, bool premul) {
    Encoder e;
    if (!e.init() || !e.lossless()) return false;
    JxlBasicInfo info = baseInfo(3, 1, 8, 1, 8, premul);
    REQ(JxlEncoderSetBasicInfo(e.enc, &info) == JXL_ENC_SUCCESS, "basic info");
    const JxlColorEncoding color = linearGrayEncoding();
    REQ(JxlEncoderSetColorEncoding(e.enc, &color) == JXL_ENC_SUCCESS, "color");
    // 直α:灰 64/128/192,α 0/128/255;预乘:灰 0/64/192(=直α灰×α)。
    const uint8_t straight[6] = {64, 0, 128, 128, 192, 255};
    const uint8_t premuled[6] = {0, 0, 64, 128, 192, 255};
    const JxlPixelFormat fmt{2, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    REQ(JxlEncoderAddImageFrame(e.fs, &fmt, premul ? premuled : straight, 6) ==
            JXL_ENC_SUCCESS,
        "add frame");
    return e.drainTo(out);
}

// 4) 两帧动画(红→蓝,各 5/10s):§5.2 animatedJxlFirstFrame 断言
//    首帧红、frameCount()==1(静态语义)。
bool genAnim2(const std::string& out) {
    Encoder e;
    if (!e.init() || !e.lossless()) return false;
    JxlBasicInfo info = baseInfo(2, 2, 8, 3, 0, false);
    info.have_animation = JXL_TRUE;
    info.animation.tps_numerator = 10;
    info.animation.tps_denominator = 1;
    info.animation.num_loops = 0;
    REQ(JxlEncoderSetBasicInfo(e.enc, &info) == JXL_ENC_SUCCESS, "basic info");
    const JxlColorEncoding color = srgbEncoding(false);
    REQ(JxlEncoderSetColorEncoding(e.enc, &color) == JXL_ENC_SUCCESS, "color");
    const JxlPixelFormat fmt{3, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    uint8_t red[12], blue[12];
    for (int i = 0; i < 12; i += 3) {
        red[i] = 255; red[i + 1] = 0; red[i + 2] = 0;
        blue[i] = 0; blue[i + 1] = 0; blue[i + 2] = 255;
    }
    JxlFrameHeader hdr;
    JxlEncoderInitFrameHeader(&hdr);
    hdr.duration = 5;
    REQ(JxlEncoderSetFrameHeader(e.fs, &hdr) == JXL_ENC_SUCCESS, "hdr1");
    REQ(JxlEncoderAddImageFrame(e.fs, &fmt, red, sizeof red) == JXL_ENC_SUCCESS,
        "frame1");
    JxlEncoderFrameSettings* fs2 = JxlEncoderFrameSettingsCreate(e.enc, e.fs);
    REQ(fs2, "fs2");
    REQ(JxlEncoderSetFrameHeader(fs2, &hdr) == JXL_ENC_SUCCESS, "hdr2");
    REQ(JxlEncoderAddImageFrame(fs2, &fmt, blue, sizeof blue) ==
            JXL_ENC_SUCCESS,
        "frame2");
    return e.drainTo(out);
}

// 5) ICC 透传无损张(四色块 + 外部 P3 ICC,来源:F19 paris fixture 抽取,
//    许可见 fixtures README):§5.2「P3-ICC 无损」行,数据不转换。
bool genIccLossless(const std::string& out, const std::vector<uint8_t>& icc) {
    Encoder e;
    if (!e.init() || !e.lossless()) return false;
    JxlBasicInfo info = baseInfo(2, 2, 8, 3, 0, false);
    REQ(JxlEncoderSetBasicInfo(e.enc, &info) == JXL_ENC_SUCCESS, "basic info");
    REQ(JxlEncoderSetICCProfile(e.enc, icc.data(), icc.size()) ==
            JXL_ENC_SUCCESS,
        "icc");
    const uint8_t px[12] = {255, 0, 0, 0, 255, 0, 0, 0, 255, 128, 128, 128};
    const JxlPixelFormat fmt{3, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    REQ(JxlEncoderAddImageFrame(e.fs, &fmt, px, sizeof px) == JXL_ENC_SUCCESS,
        "add frame");
    return e.drainTo(out);
}

// 6) P3 enum 有损(XYB)张:§5.2「P3 有损」行——TARGET_DATA 合成 ICC。
bool genP3Lossy(const std::string& out) {
    Encoder e;
    if (!e.init()) return false;
    REQ(JxlEncoderSetFrameDistance(e.fs, 1.0f) == JXL_ENC_SUCCESS, "distance");
    JxlBasicInfo info = baseInfo(8, 8, 8, 3, 0, false);
    info.uses_original_profile = JXL_FALSE;  // XYB 有损
    REQ(JxlEncoderSetBasicInfo(e.enc, &info) == JXL_ENC_SUCCESS, "basic info");
    JxlColorEncoding c;
    memset(&c, 0, sizeof c);
    c.color_space = JXL_COLOR_SPACE_RGB;
    c.white_point = JXL_WHITE_POINT_D65;
    c.primaries = JXL_PRIMARIES_P3;
    c.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
    c.rendering_intent = JXL_RENDERING_INTENT_RELATIVE;
    REQ(JxlEncoderSetColorEncoding(e.enc, &c) == JXL_ENC_SUCCESS, "color");
    uint8_t px[8 * 8 * 3];
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            uint8_t* p = px + (y * 8 + x) * 3;
            p[0] = static_cast<uint8_t>(x * 36);
            p[1] = static_cast<uint8_t>(y * 36);
            p[2] = static_cast<uint8_t>(255 - x * 36);
        }
    const JxlPixelFormat fmt{3, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    REQ(JxlEncoderAddImageFrame(e.fs, &fmt, px, sizeof px) == JXL_ENC_SUCCESS,
        "add frame");
    return e.drainTo(out);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::printf("usage: jxl_fixture_gen <outdir> <p3.icc>\n");
        return 2;
    }
    const std::string dir = std::string(argv[1]) + "/";
    const std::vector<uint8_t> icc = readAll(argv[2]);
    if (icc.size() < 128) {
        std::printf("FAIL: icc read (%zu bytes)\n", icc.size());
        return 1;
    }
    bool ok = true;
    ok = genRgb8A16(dir + "rgb8_a16_tri_lossless.jxl") && ok;
    ok = genLinearGrayAlpha(dir + "lineargray_alpha_straight.jxl", false) && ok;
    ok = genLinearGrayAlpha(dir + "lineargray_alpha_premul.jxl", true) && ok;
    ok = genAnim2(dir + "anim2_rgb8_lossless.jxl") && ok;
    ok = genIccLossless(dir + "icc_passthrough_lossless.jxl", icc) && ok;
    ok = genP3Lossy(dir + "p3_enum_lossy.jxl") && ok;
    std::puts(ok ? "GEN_OK" : "GEN_FAIL");
    return ok ? 0 : 1;
}
