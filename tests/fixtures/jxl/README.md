# JXL 测试样张来源声明(F20,规划 P36)

全部样张自造,无第三方媒体授权负担;工具为本机源码构建的 libjxl
v0.12.0 官方 cjxl/djxl 与仓内生成器(`gen/jxl_fixture_gen.cc`),
构建与复现命令见 `docs/2026-07-12-libjxl-构建说明.md`。

## cjxl 通道(输入为脚本生成的 PPM/PGM/PAM,命令逐张记录)

真值输入生成脚本(Python/printf,字节级确定):见构建说明文档
「样张制备」节;下列命令均为 `cjxl <in> <out> -d 0`(无损)另注参数。

- `rgb8_blocks_lossless.jxl`:2×2 四像素 红(255,0,0)/绿(0,255,0)/
  蓝(0,0,255)/白(255,255,255),sRGB enum。像素可精确断言;
- `alpha_tri_lossless.jxl`:3×1 RGBA,红α0/绿α128/蓝α255
  (透明/半透明/不透明三档真值,防「仅 hasAlphaChannel」假绿);
- `rgb16_grad_lossless.jxl`:4×1 16-bit 彩色梯度
  R=0/21845/43690/65535,G=65535−R,B=R/2(RGBA64 扩位真值);
- `gray16_grad_lossless.jxl`:5×1 16-bit 灰阶 0/16384/32768/49152/65535
  (Grayscale16 真值);
- `gray8_lossless.jxl`:3×1 8-bit 灰 0/128/255(Grayscale8 真值);
- `graya8_lossless.jxl`:3×1 sRGB 灰+α (64,α0)/(128,α128)/(192,α255)
  (灰+α 扩 RGBA 路);
- `lineargray8_lossless.jxl`:同 gray8 输入,加
  `-x color_space=Gra_D65_Rel_Lin`(**linear-gray 硬门张**,设计
  §5.2 色彩矩阵:标签 Gray 模型 + Linear 传递函数,TARGET_DATA ICC
  实测 328 字节)。

## 生成器通道(`gen/jxl_fixture_gen.cc`,JxlEncoder API 直构)

cjxl 命令行无法表达的形态(设计 §5.4;cjxl 对 RGBA16 输入只能得
RGB16+A16):

- `rgb8_a16_tri_lossless.jxl`:3×1,色 8-bit 红/绿/蓝 + **alpha
  16-bit** 0/32768/65535(混合位深 deep 判据的 E2E 面,容器头实测
  bits=8/alpha=16);
- `lineargray_alpha_straight.jxl`:3×1 linear-gray 8-bit + 直 α
  (64,α0)/(128,α128)/(192,α255);
- `lineargray_alpha_premul.jxl`:同上但 alpha_premultiplied=1,灰值
  已预乘 0/64/192(「去预乘→转换→重预乘」顺序断言真值,含 α=0 像素);
- `anim2_rgb8_lossless.jxl`:2×2 两帧动画(帧1 全红、帧2 全蓝,
  各 0.5s)——`animatedJxlFirstFrame` 静态语义断言(首帧红、
  frameCount()==1);
- `icc_passthrough_lossless.jxl`:2×2 红/绿/蓝/中灰 + 嵌入
  `gen/p3_paris.icc`(**ICC 透传形态**,TARGET_DATA 实测 596 字节与
  源 ICC 逐字节一致);
- `p3_enum_lossy.jxl`:8×8 渐变,enum P3(primaries P3/D65/sRGB
  transfer)有损 XYB distance 1.0(TARGET_DATA 合成 ICC 实测 516
  字节)。

`gen/p3_paris.icc`(596 字节)抽取自本仓 F19 样张
`tests/fixtures/heif/paris_icc_exif_xmp.avif` 的 colr(prof) box
(libavif 官方测试集,BSD 系许可,见 `tests/fixtures/heif/README.md`);
抽取命令见构建说明文档。

## 已知缺口(README 声明,非自动化门)

- f16/f32 浮点样本与 HDR(PQ/HLG)JXL:自造与许可干净来源均缺,浮点
  路径由输出计划纯函数矩阵锁(设计 §5.2-3),解码行为「钳位能看」灰区
  留人工(先例 RAW A6 / F19 HDR);
- 截断/超限样张不落盘:截断在测试内对完整样张截字节;128MP 超限由
  纯函数边界用例锁(设计 §5.2-2)。
