"""生成一张带完整 EXIF 的测试 JPEG，供 JanusPic 属性对话框冒烟验证。
覆盖 IFD0(Make/Model/Orientation) + Exif 子 IFD(拍摄时间/曝光/光圈/ISO/焦距) + GPS IFD。
"""
from pathlib import Path

from PIL import Image
from PIL.TiffImagePlugin import IFDRational

# 相对脚本自身定位输出，任何检出路径下可再生成（Codex review P3）。
OUT = str(Path(__file__).resolve().parent / "10-exif.jpg")

img = Image.new("RGB", (640, 480), (70, 130, 190))

exif = Image.Exif()
# IFD0
exif[0x010F] = "JanusCam"      # Make
exif[0x0110] = "JX-100"        # Model
exif[0x0112] = 6               # Orientation = 6 (顺时针 90°)
exif[0x0131] = "JanusPic-fixture"  # Software

# Exif 子 IFD (0x8769)
exif[0x8769] = {
    0x9003: "2024:06:15 14:30:00",       # DateTimeOriginal
    0x829A: IFDRational(1, 200),          # ExposureTime 1/200s
    0x829D: IFDRational(28, 10),          # FNumber f/2.8
    0x8827: 400,                          # ISOSpeedRatings
    0x920A: IFDRational(50, 1),           # FocalLength 50mm
}

# GPS IFD (0x8825)：北纬 31°13'48"  东经 121°28'30"
# 度分秒须为 IFDRational 序列（避免 Pillow 对裸元组的 _limit_rational 报错）。
exif[0x8825] = {
    0x0001: "N",
    0x0002: (IFDRational(31, 1), IFDRational(13, 1), IFDRational(48, 1)),
    0x0003: "E",
    0x0004: (IFDRational(121, 1), IFDRational(28, 1), IFDRational(30, 1)),
}

img.save(OUT, "JPEG", exif=exif, quality=90)
print("written:", OUT)

# 读回确认 EXIF 已嵌入
back = Image.open(OUT)
got = back.getexif()
print("IFD0 Make:", got.get(0x010F), "Model:", got.get(0x0110),
      "Orientation:", got.get(0x0112))
sub = got.get_ifd(0x8769)
print("Exif DateTimeOriginal:", sub.get(0x9003), "ISO:", sub.get(0x8827),
      "FNumber:", sub.get(0x829D), "FocalLength:", sub.get(0x920A))
gps = got.get_ifd(0x8825)
print("GPS lat:", gps.get(0x0002), "lon:", gps.get(0x0004))
