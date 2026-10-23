#!/usr/bin/env python3
"""生成安装向导品牌图(设计稿 B1-05),替换 Inno Setup 现代风格的默认图片。

- packaging/wizard/WizardImage-<档>.bmp:欢迎 / 完成页左侧大图。
  浅色径向底 + 金属版 Logo + 字标「JanusPic」+ 副名「双映」+ 金线 + 底部品牌色拉丝带。
- packaging/wizard/WizardSmallImage-<档>.bmp:内页右上小图,白底扁平版 Logo
  (低于 64px 用扁平版,不用金属版)。

只出绿白一套:同一套图服务所有语言与系统主题,另一种品牌色只出现在 Logo 里。
设计稿上的「双鉴」是旧名,按品牌改名用「双映」;英文语言下也显示副名(图片不随语言切换)。

尺寸按 Inno Setup 6 的多 DPI 推荐档(100% … 250%),每档单独按 4 倍超采样绘制后缩小,
写 24 位 BMP(Inno 全版本都认)。版面以 100% 的 164 × 314 为基准等比放大,
多出的高度留在字标与底带之间。

用法: python scripts/make-installer-art.py
依赖: Pillow;字体用仓库内 Space Grotesk(字标)与系统微软雅黑(副名)。
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
METAL = ROOT / "ui" / "resources" / "brand" / "logo-metal.png"
FLAT = ROOT / "Logo" / "Logo-flat.png"
WORDMARK_FONT = ROOT / "ui" / "resources" / "fonts" / "SpaceGrotesk-VariableFont_wght.ttf"
CJK_FONT = Path("C:/Windows/Fonts/msyh.ttc")
OUT = ROOT / "packaging" / "wizard"

# Inno Setup 6 推荐尺寸:档 → (大图, 小图)
SIZES = {
    100: ((164, 314), (55, 55)),
    125: ((192, 386), (64, 68)),
    150: ((246, 459), (83, 80)),
    175: ((273, 556), (92, 97)),
    200: ((328, 604), (110, 106)),
    225: ((355, 700), (119, 123)),
    250: ((410, 797), (138, 140)),
}
SS = 4  # 超采样倍数

BG_CENTER, BG_MID, BG_EDGE = (0xFF, 0xFF, 0xFF), (0xF4, 0xFB, 0xFD), (0xE6, 0xF7, 0xFB)
WORDMARK = (0x00, 0x10, 0x20)
SUBNAME = (0x0B, 0x3A, 0x46)
GOLD = (0xB0, 0x88, 0x48)
BAND_STOPS = ((0.00, (0x01, 0x68, 0xA8)), (0.30, (0x02, 0x9D, 0xDA)), (0.55, (0x49, 0xE1, 0xFD)),
              (0.75, (0x20, 0xC1, 0xF6)), (1.00, (0x00, 0x80, 0xBD)))


def lerp(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def stops_at(stops, t):
    for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
        if t <= t1:
            return lerp(c0, c1, 0 if t1 == t0 else (t - t0) / (t1 - t0))
    return stops[-1][1]


def radial_background(w, h):
    """radial-gradient(circle at 50% 30%, 白 0%, F4FBFD 55%, E6F7FB 100%),半径取到最远角。"""
    small = Image.new("RGB", (max(1, w // 8), max(1, h // 8)))
    sw, sh = small.size
    cx, cy = sw * 0.5, sh * 0.3
    far = max(((x - cx) ** 2 + (y - cy) ** 2) ** 0.5 for x in (0, sw) for y in (0, sh))
    stops = ((0.0, BG_CENTER), (0.55, BG_MID), (1.0, BG_EDGE))
    px = small.load()
    for y in range(sh):
        for x in range(sw):
            px[x, y] = stops_at(stops, min(1.0, ((x - cx) ** 2 + (y - cy) ** 2) ** 0.5 / far))
    return small.resize((w, h), Image.BICUBIC)


def band(w, h, unit):
    """底部品牌色带:横向五停渐变 + 每 3 单位一条 1 单位宽的白 8% 拉丝细纹。"""
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    for x in range(w):
        d.line([(x, 0), (x, h)], fill=stops_at(BAND_STOPS, x / max(1, w - 1)))
    over = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    od = ImageDraw.Draw(over)
    step, line = 3 * unit, max(1, unit)
    for y in range(0, h, step):
        od.rectangle([0, y, w, y + line - 1], fill=(255, 255, 255, 20))
    img.paste(over, (0, 0), over)
    return img


def text_center(draw, cx, top, text, font, fill, spacing=0):
    """水平居中写一行(spacing 为字距,按字符逐个排),返回行高。"""
    widths = [draw.textlength(ch, font=font) for ch in text]
    total = sum(widths) + spacing * (len(text) - 1)
    x = cx - total / 2
    ascent, descent = font.getmetrics()
    for ch, cw in zip(text, widths):
        draw.text((x, top), ch, font=font, fill=fill)
        x += cw + spacing
    return ascent + descent


def wizard_image(size):
    w, h = size[0] * SS, size[1] * SS
    s = min(size[0] / 164, size[1] / 314) * SS  # 100% 版面单位 → 当前超采样像素
    img = radial_background(w, h)
    draw = ImageDraw.Draw(img)

    logo_side = round(120 * s)
    logo = Image.open(METAL).convert("RGBA").resize((logo_side, logo_side), Image.LANCZOS)
    img.paste(logo, ((w - logo_side) // 2, round(43.5 * s)), logo)

    wm = ImageFont.truetype(str(WORDMARK_FONT), round(16.3 * s))
    wm.set_variation_by_axes([600])
    sub = ImageFont.truetype(str(CJK_FONT), round(10 * s))
    y = round(175.5 * s)
    y += text_center(draw, w / 2, y, "JanusPic", wm, WORDMARK, spacing=0.5 * s)
    y += round(3 * s)
    y += text_center(draw, w / 2, y, "双映", sub, SUBNAME, spacing=3.9 * s)
    y += round(6 * s)
    rule_w = round(24 * s)
    draw.rectangle([(w - rule_w) // 2, y, (w + rule_w) // 2, y + max(1, round(0.5 * s)) - 1], fill=GOLD)

    band_h = round(48 * s)
    img.paste(band(w, band_h, SS), (0, h - band_h))
    gold_h = max(SS, round(1 * s))
    gold = Image.new("RGBA", (w, gold_h), GOLD + (204,))   # 金线 80%
    img.paste(gold, (0, h - band_h - gold_h), gold)
    return img.resize(size, Image.LANCZOS)


def small_image(size):
    w, h = size[0] * SS, size[1] * SS
    img = Image.new("RGB", (w, h), (255, 255, 255))
    side = round(min(w, h) * 0.91)
    logo = Image.open(FLAT).convert("RGBA").resize((side, side), Image.LANCZOS)
    img.paste(logo, ((w - side) // 2, (h - side) // 2), logo)
    return img.resize(size, Image.LANCZOS)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for pct, (big, small) in SIZES.items():
        wizard_image(big).save(OUT / f"WizardImage-{pct}.bmp")
        small_image(small).save(OUT / f"WizardSmallImage-{pct}.bmp")
        print(f"{pct}%: {big[0]}x{big[1]}, {small[0]}x{small[1]}")


if __name__ == "__main__":
    main()
