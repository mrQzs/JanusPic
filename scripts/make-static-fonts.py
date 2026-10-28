#!/usr/bin/env python3
"""从 Space Grotesk 可变字体切出 5 个静态字重(Light / Regular / Medium / SemiBold / Bold)。

为什么要静态字重:主程序改用 Qt 的 GDI 字体枚举(省掉 DirectWrite 字体库把本机全部
已装字体的索引复制进进程的几十 MB,见 docs/perf/2026-10-29-font-database-memory.md)。
GDI 只认可变字体的默认实例(Light),界面正文会整体变细,所以按设计用到的字重各切一份。
上游静态包(floriankarsten/space-grotesk fonts/ttf/static)没有 SemiBold,而界面大量用
600;这里统一从同一个可变字体切,五档字形与原先可变字体渲染一致。

命名:Regular / Bold 是传统四样式里的一员(名字表 1 = Space Grotesk);其余三档的传统族名
带字重("Space Grotesk Medium" + Regular),并写排版族名 16 / 17,Qt 据此归回同一族。
字体为 SIL OFL 1.1,版权行没有保留字体名,派生字重可沿用原名;版权与许可证记录原样保留。

依赖: fontTools(pip install fonttools)
用法: python scripts/make-static-fonts.py
"""
from pathlib import Path

from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "ui" / "resources" / "fonts"
SOURCE = FONTS / "SpaceGrotesk-VariableFont_wght.ttf"
FAMILY = "Space Grotesk"
WEIGHTS = ((300, "Light"), (400, "Regular"), (500, "Medium"), (600, "SemiBold"), (700, "Bold"))
RIBBI = ("Regular", "Bold")


def rename(font: TTFont, style: str) -> None:
    name = font["name"]
    for name_id in (1, 2, 3, 4, 6, 16, 17, 25):
        name.removeNames(nameID=name_id)
    legacy_family = FAMILY if style in RIBBI else f"{FAMILY} {style}"
    name.setName(legacy_family, 1, 3, 1, 0x409)
    name.setName(style if style in RIBBI else "Regular", 2, 3, 1, 0x409)
    name.setName(f"SpaceGrotesk-{style};static", 3, 3, 1, 0x409)
    name.setName(f"{FAMILY} {style}", 4, 3, 1, 0x409)
    name.setName(f"SpaceGrotesk-{style}", 6, 3, 1, 0x409)
    if style not in RIBBI:
        name.setName(FAMILY, 16, 3, 1, 0x409)
        name.setName(style, 17, 3, 1, 0x409)


def main() -> None:
    for weight, style in WEIGHTS:
        font = instancer.instantiateVariableFont(TTFont(SOURCE), {"wght": weight},
                                                 updateFontNames=False)
        if "STAT" in font:
            del font["STAT"]
        rename(font, style)
        os2 = font["OS/2"]
        os2.usWeightClass = weight
        # fsSelection: bit 0 斜体、5 粗体、6 常规——只留与传统样式名一致的那一位。
        os2.fsSelection = (os2.fsSelection & ~0b1100001) | (0b100000 if style == "Bold" else 0b1000000)
        font["head"].macStyle = 1 if style == "Bold" else 0
        out = FONTS / f"SpaceGrotesk-{style}.ttf"
        font.save(out)
        check = TTFont(out)
        assert "fvar" not in check and check["OS/2"].usWeightClass == weight, out
        print(f"{out.name}: {out.stat().st_size} bytes, weight {weight}")


if __name__ == "__main__":
    main()
