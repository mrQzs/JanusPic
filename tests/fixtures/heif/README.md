# HEIF 测试样张来源声明

- `rainbow-451x461.heic`(HEVC 8-bit)、`uncompressed_comp_B16R16G16.heif`
  (ISO 23001-17 uncompressed,16-bit)与 `simple_osm_tile_meta.avif`
  (AV1 主项,供「无 AV1 解码器时 open 拒收回退」用例)均取自 libheif
  1.23.1 源码包 `tests/data/`(https://github.com/strukturag/libheif,
  LGPL-3.0)。
- 仅用于本仓库自动化测试(tHeifImageSource),不进入分发产物;与产品
  动态链接 heif.dll 的 LGPL 合规口径一致。

## 已知样张缺口(Codex 复核记录,待授权明确的样张补齐)

- EXIF/irot/imir 朝向样张(变换应用路径无回归网);
- 多帧 HEIC sequence(msf1 动图);
- 带 alpha 的 HEVC 样张(alpha 保真仅 uncompressed 路径覆盖);
- 10/12-bit HEVC HDR 样张(扩位映射逻辑已写,留人工——先例 RAW A6)。
