#!/usr/bin/env python3
"""重新生成标题栏窗控圆钮(最小化 / 最大化 / 关闭)。

母版:4096px 透明底的 {minimize,maximize,close}-4k.png,放在仓库根
window-controls-4k-transparent/ 下运行本脚本;母版不入库,生成后即删掉该目录,换图时再放回。
各自按不透明区域(alpha > 8)裁出、补成正方形、清掉外围零星的半透明噪点,再统一缩到
SIZE,即使几张母版的直径或位置略有出入,三颗在标题栏里也一样大、各自居中。

输出 ui/resources/window/win-{min,max,close}.png(janus_brand.qrc 前缀 /janus/window)。
SIZE 取 128:标题栏圆钮约 18–22 逻辑像素,300% 缩放下约 66px、字号放大到 150% 也不到
100px,运行时只做缩小。

依赖: Pillow
用法: python scripts/make-window-controls.py
"""
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "window-controls-4k-transparent"
OUT = ROOT / "ui" / "resources" / "window"
SIZE = 128
NOISE = 8   # 外围零星噪点的 alpha 上限
NAMES = (("minimize", "win-min"), ("maximize", "win-max"), ("close", "win-close"))


def ball(path: Path) -> Image.Image:
    img = Image.open(path).convert("RGBA")
    alpha = img.getchannel("A").point(lambda a: a if a > NOISE else 0)
    img.putalpha(alpha)
    img = img.crop(alpha.getbbox())
    side = max(img.size)
    square = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    square.paste(img, ((side - img.width) // 2, (side - img.height) // 2))
    # 预乘后缩放:透明边缘不发黑、不溢色。
    return square.convert("RGBa").resize((SIZE, SIZE), Image.LANCZOS).convert("RGBA")


def main() -> int:
    missing = [n for n, _ in NAMES if not (SOURCE / f"{n}-4k.png").is_file()]
    if missing:
        print(f"缺少母版: {', '.join(missing)}(应在 {SOURCE})", file=sys.stderr)
        return 1
    OUT.mkdir(parents=True, exist_ok=True)
    for source, target in NAMES:
        out = OUT / f"{target}.png"
        ball(SOURCE / f"{source}-4k.png").save(out, optimize=True)
        print(f"{out.relative_to(ROOT)}: {out.stat().st_size} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
