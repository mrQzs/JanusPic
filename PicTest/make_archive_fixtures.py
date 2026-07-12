# -*- coding: utf-8 -*-
"""F21 压缩包直读手动测试样张生成器。

生成漫画压缩包到 PicTest/archives/,覆盖:格式(zip/cbz/rar/cbr/7z/cb7)、
内页多格式(png/jpg/webp/gif)、子目录、中文名、加密档、无图档、单页、大量页。

工具:Pillow(图)、zipfile(zip/cbz)、WinRAR rar.exe(rar/cbr/加密)、
libarchive archive.dll via ctypes(7z/cb7)。缺哪个跳哪个并提示。
可重复运行(覆盖)。用法:python make_archive_fixtures.py
"""
import io
import os
import subprocess
import sys
import zipfile

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "archives")
RAR_EXE = r"C:\Program Files\WinRAR\rar.exe"
ARCHIVE_DLL_DIR = os.path.normpath(os.path.join(HERE, "..", "3rdparty", "LibArchive", "bin"))

# 页色板(翻页时视觉可辨)。
PALETTE = [
    (231, 76, 60), (230, 126, 34), (241, 196, 15), (46, 204, 113),
    (26, 188, 156), (52, 152, 219), (155, 89, 182), (52, 73, 94),
    (149, 165, 166), (211, 84, 0), (39, 174, 96), (41, 128, 185),
]


def _font(size):
    # 优先中文字体(微软雅黑 msyh.ttc 中英字形俱全),否则画中文成豆腐块。
    for name in ("msyh.ttc", "msyhbd.ttc", "simhei.ttf", "arial.ttf", "seguisb.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except Exception:
            pass
    return ImageFont.load_default()


def page_image(page_no, total, fmt, label=None, w=800, h=1120):
    """一张漫画页:大页码 + 格式标签 + 边框,便于人工核对顺序/格式。"""
    bg = PALETTE[(page_no - 1) % len(PALETTE)]
    img = Image.new("RGB", (w, h), bg)
    d = ImageDraw.Draw(img)
    d.rectangle([8, 8, w - 9, h - 9], outline=(255, 255, 255), width=6)
    big = _font(220)
    mid = _font(70)
    small = _font(48)
    txt = f"{page_no:02d}"
    tb = d.textbbox((0, 0), txt, font=big)
    d.text(((w - (tb[2] - tb[0])) / 2, h * 0.30), txt, font=big, fill=(255, 255, 255))
    sub = label or f"page {page_no} / {total}"
    d.text((w * 0.5 - 200, h * 0.62), sub, font=mid, fill=(255, 255, 255))
    d.text((w * 0.5 - 120, h * 0.72), f".{fmt}", font=small, fill=(0, 0, 0))
    return img


def encode(img, fmt):
    """PIL Image -> bytes(指定格式)。gif/webp 走对应编码。"""
    buf = io.BytesIO()
    pil_fmt = {"jpg": "JPEG", "jpeg": "JPEG", "png": "PNG", "webp": "WEBP",
               "gif": "GIF", "bmp": "BMP"}[fmt.lower()]
    save_img = img
    if pil_fmt == "GIF":
        save_img = img.convert("P", palette=Image.ADAPTIVE)
    save_img.save(buf, pil_fmt)
    return buf.getvalue()


def write_zip(path, entries):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in entries:
            z.writestr(name, data)


def make_7z(path, entries):
    """libarchive archive.dll via ctypes 写 7z(无 7z CLI/py7zr 时的离线路径)。"""
    import ctypes
    if not os.path.isdir(ARCHIVE_DLL_DIR):
        raise RuntimeError("LibArchive/bin 不存在")
    os.add_dll_directory(ARCHIVE_DLL_DIR)
    lib = ctypes.CDLL(os.path.join(ARCHIVE_DLL_DIR, "archive.dll"))
    lib.archive_write_new.restype = ctypes.c_void_p
    lib.archive_write_set_format_7zip.argtypes = [ctypes.c_void_p]
    lib.archive_write_open_filename.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.archive_entry_new.restype = ctypes.c_void_p
    lib.archive_entry_set_pathname.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.archive_entry_set_size.argtypes = [ctypes.c_void_p, ctypes.c_int64]
    lib.archive_entry_set_filetype.argtypes = [ctypes.c_void_p, ctypes.c_uint]
    lib.archive_entry_set_perm.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.archive_write_header.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    lib.archive_write_data.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t]
    lib.archive_write_data.restype = ctypes.c_ssize_t
    lib.archive_entry_free.argtypes = [ctypes.c_void_p]
    lib.archive_write_close.argtypes = [ctypes.c_void_p]
    lib.archive_write_free.argtypes = [ctypes.c_void_p]
    AE_IFREG = 0o100000
    a = lib.archive_write_new()
    lib.archive_write_set_format_7zip(a)
    if lib.archive_write_open_filename(a, path.encode("utf-8")) != 0:
        raise RuntimeError("archive_write_open_filename 失败")
    for name, data in entries:
        e = lib.archive_entry_new()
        lib.archive_entry_set_pathname(e, name.encode("utf-8"))
        lib.archive_entry_set_size(e, len(data))
        lib.archive_entry_set_filetype(e, AE_IFREG)
        lib.archive_entry_set_perm(e, 0o644)
        lib.archive_write_header(a, e)
        if data:
            lib.archive_write_data(a, data, len(data))
        lib.archive_entry_free(e)
    lib.archive_write_close(a)
    lib.archive_write_free(a)


def make_rar(path, entries, password=None):
    """WinRAR rar.exe 造 rar(内页先写临时目录再打包)。password 非空则加密。"""
    import shutil
    import tempfile
    if not os.path.isfile(RAR_EXE):
        raise RuntimeError("rar.exe 不存在")
    tmp = tempfile.mkdtemp(prefix="rarsrc_")
    try:
        for name, data in entries:
            fp = os.path.join(tmp, name.replace("/", os.sep))
            os.makedirs(os.path.dirname(fp), exist_ok=True)
            with open(fp, "wb") as f:
                f.write(data)
        if os.path.exists(path):
            os.remove(path)
        cmd = [RAR_EXE, "a", "-ep1", "-r", "-idq"]
        if password:
            cmd.append("-hp" + password)   # 头+数据加密
        cmd += [path, "."]
        subprocess.run(cmd, cwd=tmp, check=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def pages(n, fmts=("png",), label_fmt=False):
    """n 页 entries: (名, bytes)。fmts 循环取格式。名为 001.<fmt> 零填充。"""
    out = []
    for i in range(1, n + 1):
        fmt = fmts[(i - 1) % len(fmts)]
        out.append((f"{i:03d}.{fmt}", encode(page_image(i, n, fmt), fmt)))
    return out


def main():
    os.makedirs(OUT, exist_ok=True)
    made, skipped = [], []

    # 1) 基础漫画 10 页 png —— cbz 与 zip 双扩展名。
    basic = pages(10, ("png",))
    write_zip(os.path.join(OUT, "comic-basic.cbz"), basic)
    write_zip(os.path.join(OUT, "comic-basic.zip"), basic)
    made += ["comic-basic.cbz", "comic-basic.zip"]

    # 2) 内页多格式(png/jpg/webp/gif 轮转)—— 验任意受支持格式在包内可解。
    mixed = pages(12, ("png", "jpg", "webp", "gif"))
    write_zip(os.path.join(OUT, "comic-mixed-formats.cbz"), mixed)
    made += ["comic-mixed-formats.cbz"]

    # 3) 子目录(章节)+ 跨目录自然序。
    sub = []
    for ch in (1, 2, 3):
        for p in range(1, 5):
            fmt = "jpg"
            sub.append((f"chapter{ch}/{p:03d}.{fmt}",
                        encode(page_image((ch - 1) * 4 + p, 12, fmt,
                                          label=f"ch{ch} p{p}"), fmt)))
    write_zip(os.path.join(OUT, "comic-subdirs.cbz"), sub)
    made += ["comic-subdirs.cbz"]

    # 4) 中文文件名(UTF-8;zipfile 默认置 UTF-8 flag)—— 验中文名解码/显示。
    cn = []
    names = ["001-封面.png", "002-第一话.jpg", "003-第二话.webp",
             "004-番外篇.png", "005-完.jpg"]
    for i, nm in enumerate(names, 1):
        fmt = nm.rsplit(".", 1)[1]
        cn.append((nm, encode(page_image(i, len(names), fmt, label="中文"), fmt)))
    write_zip(os.path.join(OUT, "comic-中文名.cbz"), cn)
    made += ["comic-中文名.cbz"]

    # 5) 单页(边界)。
    write_zip(os.path.join(OUT, "single-page.cbz"), pages(1, ("png",)))
    made += ["single-page.cbz"]

    # 6) 无图档(只 txt)—— 验「无图」报错。
    write_zip(os.path.join(OUT, "no-images.zip"),
              [("readme.txt", b"no images here\n"), ("notes.md", b"# nothing\n")])
    made += ["no-images.zip"]

    # 7) 混入非图文件的漫画(图+txt/db,验只列图片)。
    withjunk = pages(6, ("jpg",)) + [("readme.txt", b"comic info"),
                                     ("Thumbs.db", b"\x00\x01")]
    write_zip(os.path.join(OUT, "comic-with-junk.cbz"), withjunk)
    made += ["comic-with-junk.cbz"]

    # 8) 大量页(50 页,验滚动/性能/自然序 001..050)。
    write_zip(os.path.join(OUT, "comic-50pages.cbz"), pages(50, ("jpg",)))
    made += ["comic-50pages.cbz"]

    # 9) 7z / cb7(libarchive ctypes)。
    try:
        make_7z(os.path.join(OUT, "comic.7z"), pages(10, ("png",)))
        make_7z(os.path.join(OUT, "comic.cb7"), pages(10, ("jpg",)))
        made += ["comic.7z", "comic.cb7"]
    except Exception as e:
        skipped.append(f"7z/cb7 ({e})")

    # 10) rar / cbr（WinRAR）+ 加密 rar。
    try:
        make_rar(os.path.join(OUT, "comic.rar"), pages(10, ("png",)))
        make_rar(os.path.join(OUT, "comic.cbr"), pages(10, ("jpg",)))
        make_rar(os.path.join(OUT, "encrypted.rar"), pages(5, ("png",)),
                 password="test123")
        made += ["comic.rar", "comic.cbr", "encrypted.rar (密码 test123)"]
    except Exception as e:
        skipped.append(f"rar/cbr ({e})")

    print("生成到:", OUT)
    for m in made:
        print("  [OK]", m)
    for s in skipped:
        print("  [跳过]", s)


if __name__ == "__main__":
    sys.exit(main())
