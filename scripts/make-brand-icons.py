#!/usr/bin/env python3
"""重新生成应用图标与文件类型图标(设计稿 B1-03,各 7 档)。

app/resources/JanusPic.ico(exe 图标):

- 256 / 128 / 64:金属版(ui/resources/brand/logo-metal.png)。
- 48:扁平版(ui/resources/brand/logo.png)。
- 32 / 24 / 16:简化标志(设计稿 B1-02):圆心 (12, 12)、半径 9 的两段弧,端点
  x = 11 / x = 13 留 2 单位中缝,左青 #15A4D3、右绯 #D0307C,圆头描边
  3.2 / 3.4 / 4.0(24 单位)。

app/resources/JanusPicFile.ico(关联图片的文件类型图标,exe 第二图标组):
- 七档全用扁平版母版 Logo/Logo-flat.png(产品负责人指定,2026-10-22)。

每档单独渲染并预乘缩放,写 PNG 帧。生成后逐帧读回,核对每档来自哪一版。

用法: python scripts/make-brand-icons.py
"""
import math
import sys
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
METAL = ROOT / "ui" / "resources" / "brand" / "logo-metal.png"
FLAT = ROOT / "ui" / "resources" / "brand" / "logo.png"
FLAT_MASTER = ROOT / "Logo" / "Logo-flat.png"
OUT = ROOT / "app" / "resources" / "JanusPic.ico"
OUT_FILE = ROOT / "app" / "resources" / "JanusPicFile.ico"

SIZES = (256, 128, 64, 48, 32, 24, 16)
MARK_STROKE = {32: 3.2, 24: 3.4, 16: 4.0}
CYAN = (0x15, 0xA4, 0xD3, 255)
CRIMSON = (0xD0, 0x30, 0x7C, 255)


def downscale(img: Image.Image, size: int) -> Image.Image:
    # 预乘后缩放:透明边缘不发黑、不溢色。
    return img.convert("RGBa").resize((size, size), Image.LANCZOS).convert("RGBA")


def simplified_mark(size: int, stroke: float) -> Image.Image:
    ss = 16                                   # 超采样倍数
    canvas = size * ss
    unit = canvas / 24.0
    img = Image.new("RGBA", (canvas, canvas), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    width = stroke * unit
    radius = 9.0
    half_chord = math.sqrt(radius * radius - 1.0)   # 端点 x 偏离圆心 1 单位

    def arc(side: int, colour) -> None:
        top = math.atan2(-half_chord, side * 1.0)
        bottom = math.atan2(half_chord, side * 1.0)
        if side < 0:                          # 左弧经 180°
            start, end = bottom, top + 2 * math.pi
        else:                                 # 右弧经 0°
            start, end = top, bottom
        steps = 400
        points = []
        for i in range(steps + 1):
            a = start + (end - start) * i / steps
            points.append(((12 + radius * math.cos(a)) * unit,
                           (12 + radius * math.sin(a)) * unit))
        draw.line(points, fill=colour, width=max(1, round(width)), joint="curve")
        for x, y in (points[0], points[-1]):  # 圆头
            r = width / 2
            draw.ellipse((x - r, y - r, x + r, y + r), fill=colour)

    arc(-1, CYAN)
    arc(1, CRIMSON)
    return downscale(img, size)


def gold_pixels(img: Image.Image) -> int:
    count = 0
    for r, g, b, a in img.getdata():
        if a > 200 and r > 170 and 110 < g < 215 and b < 100 and r > g + 20:
            count += 1
    return count


def main() -> int:
    metal = Image.open(METAL).convert("RGBA")
    flat = Image.open(FLAT).convert("RGBA")
    frames = {}
    for size in SIZES:
        if size >= 64:
            frames[size] = downscale(metal, size)
        elif size == 48:
            frames[size] = downscale(flat, size)
        else:
            frames[size] = simplified_mark(size, MARK_STROKE[size])

    base = frames[256]
    others = [frames[s] for s in SIZES if s != 256]
    base.save(OUT, format="ICO", sizes=[(s, s) for s in SIZES], append_images=others)

    # 读回核对:Pillow 对缺档会静默拿 256 帧缩放,必须逐帧确认来源。
    ico = Image.open(OUT)
    got = sorted(w for w, _ in ico.ico.sizes())
    if got != sorted(SIZES):
        print(f"frame sizes {got} != {sorted(SIZES)}", file=sys.stderr)
        return 1
    for size in SIZES:
        frame = ico.ico.getimage((size, size)).convert("RGBA")
        gold = gold_pixels(frame)
        if size >= 64 and gold == 0:
            print(f"{size}px frame has no gold rim (expected metal)", file=sys.stderr)
            return 1
        if size < 64 and gold > 0:
            print(f"{size}px frame has gold pixels (metal leaked in)", file=sys.stderr)
            return 1
        print(f"{size:>3}px  gold={gold}")
    print(f"wrote {OUT.relative_to(ROOT)} ({OUT.stat().st_size} bytes)")

    master = Image.open(FLAT_MASTER).convert("RGBA")
    file_frames = {size: downscale(master, size) for size in SIZES}
    file_frames[256].save(OUT_FILE, format="ICO", sizes=[(s, s) for s in SIZES],
                          append_images=[file_frames[s] for s in SIZES if s != 256])
    ico = Image.open(OUT_FILE)
    got = sorted(w for w, _ in ico.ico.sizes())
    if got != sorted(SIZES):
        print(f"file icon sizes {got} != {sorted(SIZES)}", file=sys.stderr)
        return 1
    for size in SIZES:
        if gold_pixels(ico.ico.getimage((size, size)).convert("RGBA")) > 0:
            print(f"file icon {size}px has gold pixels (expected flat)", file=sys.stderr)
            return 1
    print(f"wrote {OUT_FILE.relative_to(ROOT)} ({OUT_FILE.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
