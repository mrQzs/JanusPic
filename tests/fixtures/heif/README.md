# HEIF/AVIF 测试样张来源声明

## libheif 源码包(https://github.com/strukturag/libheif `tests/data/`,LGPL-3.0)

- `rainbow-451x461.heic`(HEVC 8-bit)、`uncompressed_comp_B16R16G16.heif`
  (ISO 23001-17 uncompressed,16-bit)、`simple_osm_tile_meta.avif`
  (AV1 主项 8-bit)、`simple_osm_tile_alpha.avif`(AV1 带 alpha;F19)
  均取自 libheif 1.23.1 源码包。

## libavif 官方测试集(https://github.com/AOMediaCodec/libavif `tests/data/`;F19)

- `colors_sdr_srgb.avif`(nclx sRGB SDR,200×200 8-bit)、
  `colors-animated-8bpc.avif`(avis 动画 5 帧,150×150)、
  `paris_icc_exif_xmp.avif`(ICC profile 型,无 nclx)——libavif 自产,
  随 libavif 许可(BSD 系,见其 tests/data/README.md);
- `cosmos1650_yuv444_10bpc_p3pq.avif`(nclx P3+PQ HDR,10-bit,1024×428)
  ——CC-BY 3.0(来源声明见 libavif tests/data/README.md)。

## 自造样张(F19,无第三方授权负担;官方 avifenc = libavif release 工件)

- `sdr_p3_lossless.avif`(nclx **P3-D65 + sRGB transfer** SDR,64×64
  8-bit 四色块:左上红/右上绿/左下蓝/右下白,**identity matrix 无损**——
  像素真值可精确断言)。生成:
  `avifenc --lossless --cicp 12/13/0 -s 6 p3src.png sdr_p3_lossless.avif`;
- `sdr_p3_m6.avif`(同四色块,nclx P3+sRGB,**BT.601 matrix 有损 q85**
  ——锁「白名单判据仅 primaries+transfer 两维,matrix 任意值命中」,
  F19 设计 §5.3-7 第二正例)。生成:
  `avifenc --cicp 12/13/6 -q 85 -s 6 p3src.png sdr_p3_m6.avif`;
- `alpha_tri_lossless.avif`(64×64 RGBA 四块 alpha=0/128/255/255 无损,
  透明/半透明/不透明三档真值断言)。生成:
  `avifenc --lossless alphasrc.png alpha_tri_lossless.avif`,源 PNG 为
  PIL 生成(左上红 α0/右上绿 α128/左下蓝 α255/右下白 α255);
- `sdr_p3_midtone_lossless.avif`(**中间色**四块 (200,80,40)/(80,160,60)/
  (60,90,180)/白,nclx P3+sRGB identity 无损——Codex 实现审中2:饱和
  原色经 P3→sRGB 钳制可能回到同值,对「先转 sRGB 再贴 P3」旧缺陷无
  区分力;中间色配 QColorTransform 护卫断言补齐)。生成:
  `avifenc --lossless --cicp 12/13/0 -s 6 p3mid.png …`;
- `deep10_lossless.avif`(同中间色四块,**10-bit** 无损 CICP 2/2/0——
  扩位数值真值断言,≈v×257,白块满量程精确)。生成:
  `avifenc -d 10 --lossless --cicp 2/2/0 -s 6 p3mid.png …`。

以上仅用于本仓库自动化测试(tHeifImageSource),不进入分发产物;与产品
动态链接 heif.dll 的 LGPL 合规口径一致。

## 已知样张缺口(Codex 复核记录,待授权明确的样张补齐)

- EXIF/irot/imir 朝向样张(变换应用路径无回归网);
- 多帧 HEIC sequence(msf1 动图);
- 带 alpha 的 HEVC 样张(alpha 保真在 uncompressed 与 AVIF 路径覆盖);
- 10/12-bit HEVC HDR 样张(扩位映射由 AVIF 10-bit 样张覆盖;HEVC 侧留
  人工——先例 RAW A6);
- VUI-only 色彩信令(无 colr box)的 AVIF/HEIC(F19 设计 §3.2 规则 3
  的灰区:按「无 nclx」走默认转 sRGB,颜色正确、广色域保真损失);
- ICC 与 HDR-nclx 共存样张(F19 设计 §3.2 规则 3 防御:发生 nclx 驱动
  sRGB 转换时不贴 ICC);
- 纯 sequence(无 primary item)的 avis 样张(colors-animated-8bpc 的
  另一形态,锁 open 让位回退分支)。

## 已知限制(F19 四轮审记录)

- **旧 heif.dll(decoding options v10 之前)下 ICC 与 nclx/VUI 共存**的
  文件:版本闸禁用 passthrough(防越界写),此时 nclx 驱动的 sRGB 转换
  可能已发生而 ICC 仍按现状贴标——属受版本闸限制的兼容降级面(非本次
  新增),以避免堆越界为优先。
