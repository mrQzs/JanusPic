#!/usr/bin/env python3
"""重新生成应用图标与文件类型图标(各 7 档:256 / 128 / 64 / 48 / 32 / 24 / 16)。

- app/resources/JanusPic.ico(exe 图标):七档全用金属版
  ui/resources/brand/logo-metal.png(由 Logo/Logo.png 预乘缩到 512px)。
- app/resources/JanusPicFile.ico(关联图片的文件类型图标,exe 第二图标组):
  七档全用扁平版母版 Logo/Logo-flat.png。

两者分工是产品决定(2026-10-22):标题栏、托盘面板、应用图标用金属版,文件类型用
扁平版。设计稿 B1-03 原本让 48 及以下改用扁平版 / 简化标志,已被该决定取代。

每档单独预乘缩放,写 PNG 帧。生成后逐帧读回,核对每档来自哪一版:扁平版的不透明
像素几乎全是平涂两色,金属版是拉丝渐变,平涂色占比很低(48 档以上还能看到金边)。

用法: python scripts/make-brand-icons.py
"""
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
METAL = ROOT / "ui" / "resources" / "brand" / "logo-metal.png"
FLAT_MASTER = ROOT / "Logo" / "Logo-flat.png"
OUT = ROOT / "app" / "resources" / "JanusPic.ico"
OUT_FILE = ROOT / "app" / "resources" / "JanusPicFile.ico"

SIZES = (256, 128, 64, 48, 32, 24, 16)
FLAT_PALETTE = ((0x00, 0xAC, 0xF0), (0xE4, 0x18, 0x80))   # Logo-flat.png 平涂两色


def downscale(img: Image.Image, size: int) -> Image.Image:
    # 预乘后缩放:透明边缘不发黑、不溢色。
    return img.convert("RGBa").resize((size, size), Image.LANCZOS).convert("RGBA")


def gold_pixels(img: Image.Image) -> int:
    count = 0
    for r, g, b, a in img.getdata():
        if a > 200 and r > 170 and 110 < g < 215 and b < 100 and r > g + 20:
            count += 1
    return count


def flat_ratio(img: Image.Image) -> float:
    """不透明像素里落在扁平版平涂两色附近的比例。"""
    opaque = flat = 0
    for r, g, b, a in img.getdata():
        if a < 230:
            continue
        opaque += 1
        if any(abs(r - pr) <= 16 and abs(g - pg) <= 16 and abs(b - pb) <= 16
               for pr, pg, pb in FLAT_PALETTE):
            flat += 1
    return flat / opaque if opaque else 0.0


def write_ico(path: Path, frames: dict) -> Image.Image:
    frames[256].save(path, format="ICO", sizes=[(s, s) for s in SIZES],
                     append_images=[frames[s] for s in SIZES if s != 256])
    ico = Image.open(path)
    got = sorted(w for w, _ in ico.ico.sizes())
    if got != sorted(SIZES):
        raise SystemExit(f"{path.name}: frame sizes {got} != {sorted(SIZES)}")
    return ico


def main() -> int:
    # 读回核对:Pillow 对缺档会静默拿 256 帧缩放,必须逐帧确认来源。
    metal = Image.open(METAL).convert("RGBA")
    ico = write_ico(OUT, {size: downscale(metal, size) for size in SIZES})
    for size in SIZES:
        frame = ico.ico.getimage((size, size)).convert("RGBA")
        gold, ratio = gold_pixels(frame), flat_ratio(frame)
        if (size >= 48 and gold == 0) or ratio > 0.25:
            print(f"{OUT.name} {size}px: gold={gold} flat={ratio:.2f} (expected metal)",
                  file=sys.stderr)
            return 1
        print(f"{OUT.name} {size:>3}px  gold={gold} flat={ratio:.2f}")

    flat = Image.open(FLAT_MASTER).convert("RGBA")
    ico = write_ico(OUT_FILE, {size: downscale(flat, size) for size in SIZES})
    for size in SIZES:
        frame = ico.ico.getimage((size, size)).convert("RGBA")
        gold, ratio = gold_pixels(frame), flat_ratio(frame)
        if gold > 0 or ratio < 0.75:
            print(f"{OUT_FILE.name} {size}px: gold={gold} flat={ratio:.2f} (expected flat)",
                  file=sys.stderr)
            return 1
        print(f"{OUT_FILE.name} {size:>3}px  gold={gold} flat={ratio:.2f}")
    print(f"wrote {OUT.relative_to(ROOT)} ({OUT.stat().st_size} bytes), "
          f"{OUT_FILE.relative_to(ROOT)} ({OUT_FILE.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
