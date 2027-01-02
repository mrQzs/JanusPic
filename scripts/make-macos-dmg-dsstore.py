#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Deterministic commercial-grade macOS DMG builder (headless-safe).

Generates the brand drag-to-install background (1x + Retina 2x) and builds the
.dmg with a precise binary .DS_Store (icon view, 660x400 window, 108px icons,
hidden toolbar/sidebar/pathbar/statusbar, locked icon coordinates) via dmgbuild
(BSD-2, actively maintained; writes .DS_Store through ds_store + mac_alias).
Works identically in an Aqua GUI session, over SSH, and in GitHub Actions CI —
no Finder AppleScript involved.

Build-time dependencies (auto-installed with pip --user when missing):
  dmgbuild, Pillow.  Nothing here ships inside JanusPic.app.

Usage:
  python3 make-macos-dmg-dsstore.py --stage DIR --output OUT.dmg \
      --volname "JanusPic 1.2.1" [--icon JanusPic.icns]
The stage directory must contain JanusPic.app (and nothing else that should
be visible at the volume root).
"""
import argparse
import os
import subprocess
import sys
import tempfile


def ensure_deps():
    missing = []
    try:
        import dmgbuild  # noqa: F401
    except ImportError:
        missing.append("dmgbuild")
    try:
        import PIL  # noqa: F401
    except ImportError:
        missing.append("Pillow")
    if not missing:
        return
    print(f"Installing missing build-time deps: {', '.join(missing)}", flush=True)
    cmd = [sys.executable, "-m", "pip", "install", "--user", "--quiet"] + missing
    rc = subprocess.call(cmd)
    if rc != 0:
        sys.stderr.write(
            "Error: pip install failed (network/proxy?). Cannot build the\n"
            "commercial DMG layout deterministically; falling back is up to\n"
            "the caller.\n")
        sys.exit(2)
    # --user site-packages may not be on sys.path for this interpreter yet.
    import site
    import importlib
    user_site = site.getusersitepackages()
    if isinstance(user_site, str) and user_site not in sys.path:
        sys.path.insert(0, user_site)
    importlib.invalidate_caches()


def render_backgrounds(out_dir):
    """Brand drag-install guide: obsidian gradient + champagne gold double
    chevron (双映) + bilingual instruction. Returns (bg1x, bg2x) paths."""
    from PIL import Image, ImageDraw, ImageFont

    W, H = 660, 400
    app_xy = (180, 195)
    apps_xy = (480, 195)

    def font(size, bold=False):
        candidates = [
            "/System/Library/Fonts/PingFang.ttc",
            "/System/Library/Fonts/STHeiti Medium.ttc",
            "/System/Library/Fonts/Helvetica.ttc",
            "C:/Windows/Fonts/msyh.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        ]
        for path in candidates:
            if os.path.isfile(path):
                try:
                    idx = 1 if (bold and path.endswith("PingFang.ttc")) else 0
                    return ImageFont.truetype(path, size, index=idx)
                except Exception:
                    try:
                        return ImageFont.truetype(path, size)
                    except Exception:
                        continue
        return ImageFont.load_default()

    def render(scale):
        w, h = W * scale, H * scale
        img = Image.new("RGB", (w, h))
        d = ImageDraw.Draw(img)
        # Vertical obsidian gradient with a warm champagne glow band.
        top = (24, 19, 15)
        bottom = (38, 30, 22)
        for y in range(h):
            t = y / max(1, h - 1)
            r = int(top[0] + (bottom[0] - top[0]) * t)
            g = int(top[1] + (bottom[1] - top[1]) * t)
            b = int(top[2] + (bottom[2] - top[2]) * t)
            d.line([(0, y), (w, y)], fill=(r, g, b))
        # Soft radial glow behind the arrow corridor.
        glow = Image.new("L", (w, h), 0)
        gd = ImageDraw.Draw(glow)
        cx, cy = (app_xy[0] + apps_xy[0]) // 2 * scale, app_xy[1] * scale
        gd.ellipse([cx - 210 * scale, cy - 90 * scale,
                    cx + 210 * scale, cy + 90 * scale], fill=26)
        from PIL import ImageFilter
        glow = glow.filter(ImageFilter.GaussianBlur(40 * scale))
        warm = Image.new("RGB", (w, h), (232, 190, 118))
        img = Image.composite(warm, img, glow)
        d = ImageDraw.Draw(img)

        # Double chevron (双映) between the two icons, champagne gold.
        gold = (232, 190, 118)
        gold_dim = (170, 126, 59)
        mid_x = (app_xy[0] + apps_xy[0]) // 2
        y = app_xy[1]
        for offset, color, width in ((-14, gold_dim, 7), (10, gold, 9)):
            x = (mid_x + offset) * scale
            arm = 26 * scale
            thick = width * scale
            pts = [
                (x - arm, y * scale - arm),
                (x + arm // 2, y * scale),
                (x - arm, y * scale + arm),
                (x - arm + thick, y * scale + arm),
                (x + arm // 2 + thick, y * scale),
                (x - arm + thick, y * scale - arm),
            ]
            d.polygon(pts, fill=color)

        # Bilingual instruction, centered near the bottom.
        zh = "将 JanusPic 拖入应用程序文件夹"
        en = "Drag JanusPic to Applications"
        f_zh = font(17 * scale, bold=True)
        f_en = font(12 * scale)
        zh_w = d.textlength(zh, font=f_zh)
        en_w = d.textlength(en, font=f_en)
        d.text(((w - zh_w) / 2, 322 * scale), zh, font=f_zh, fill=(240, 228, 205))
        d.text(((w - en_w) / 2, 352 * scale), en, font=f_en, fill=(178, 164, 142))
        return img

    bg1 = os.path.join(out_dir, "background.png")
    bg2 = os.path.join(out_dir, "background@2x.png")
    render(1).save(bg1)
    render(2).save(bg2)
    return bg1, bg2


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--stage", required=True, help="Directory containing JanusPic.app")
    ap.add_argument("--output", required=True, help="Output .dmg path")
    ap.add_argument("--volname", required=True)
    ap.add_argument("--icon", default="", help="Volume .icns path")
    ap.add_argument("--window-pos", nargs=2, type=int, default=[200, 120])
    ap.add_argument("--window-size", nargs=2, type=int, default=[660, 400])
    args = ap.parse_args()

    stage = os.path.abspath(args.stage)
    app = os.path.join(stage, "JanusPic.app")
    if not os.path.isdir(app):
        sys.stderr.write(f"Error: {app} not found\n")
        return 1

    ensure_deps()
    import dmgbuild

    with tempfile.TemporaryDirectory(prefix="janus-dmg-bg.") as tmp:
        bg1, _bg2 = render_backgrounds(tmp)
        settings = {
            "filename": os.path.abspath(args.output),
            "volume_name": args.volname,
            "format": "UDZO",
            "filesystem": "HFS+",
            "files": [app],
            "symlinks": {"Applications": "/Applications"},
            "icon_locations": {
                "JanusPic.app": (180, 195),
                "Applications": (480, 195),
            },
            "background": bg1,
            "window_rect": ((args.window_pos[0], args.window_pos[1]),
                            (args.window_size[0], args.window_size[1])),
            "default_view": "icon-view",
            "icon_size": 108,
            "text_size": 12,
            "label_pos": "bottom",
            "arrange_by": None,
            "grid_offset": (0, 0),
            "show_status_bar": False,
            "show_tab_view": False,
            "show_toolbar": False,
            "show_pathbar": False,
            "show_sidebar": False,
            "sidebar_width": 0,
        }
        if args.icon and os.path.isfile(args.icon):
            settings["icon"] = os.path.abspath(args.icon)
        dmgbuild.build_dmg(settings["filename"], args.volname, settings=settings,
                           defines={}, lookForHiDPI=True)

    if not os.path.isfile(args.output):
        sys.stderr.write("Error: dmgbuild did not produce the DMG\n")
        return 1
    print(f"DMG built with deterministic .DS_Store layout: {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
