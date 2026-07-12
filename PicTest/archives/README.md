# F21 压缩包直读 —— 手动测试样张集

由 `PicTest/make_archive_fixtures.py` 生成(可重复运行覆盖)。每张漫画页画有大页码
(01、02…)+ 格式标签,翻页/排序是否正确一眼可辨。已用 libarchive 读回校验。

## 用法
在 `build/vs-x64-opencv/bin/Release/JanusPic.exe` 里:菜单「打开」选「压缩包」过滤组、
或直接把下面的档**拖进窗口**、或右键关联/命令行 `JanusPic.exe <档路径>`。

## 正常档(应正确翻阅)
| 档 | 内容 | 验证点 |
|---|---|---|
| `comic-basic.cbz` / `.zip` | 10 页 PNG | 基础:开档→首图 01→←/→翻页环绕 |
| `comic-mixed-formats.cbz` | 12 页 PNG/JPG/WebP/GIF 轮转 | **任意受支持格式在包内都能解** |
| `comic-subdirs.cbz` | chapter1/2/3 各 4 页 | 跨子目录自然序(ch1 全部→ch2→ch3) |
| `comic-中文名.cbz` | 5 页,中文文件名(封面/第一话…) | **中文名解码/显示**(UTF-8) |
| `comic-with-junk.cbz` | 6 图 + readme.txt + Thumbs.db | 只列 6 张图,非图被过滤 |
| `comic-50pages.cbz` | 50 页 JPG(001..050) | 大量页滚动/性能/自然序 |
| `single-page.cbz` | 1 页 | 边界:单图自环 |
| `comic.7z` / `comic.cb7` | 10 页 | **7z 格式**(libarchive 读) |
| `comic.rar` / `comic.cbr` | 10 页 | **RAR 格式**(libarchive 自研 BSD 读器) |

## 错误档(应优雅报错、不崩)
| 档 | 预期 |
|---|---|
| `encrypted.rar` | 「压缩包已加密,暂不支持」(密码 test123,本功能 v1 不输密码) |
| `no-images.zip` | 「压缩包内没有可显示的图片」(只含 txt) |

## 期望行为速查(设计 §3.3/§6.4)
- 开压缩包 → 标题「包名 — 原条目名」(如 `comic-basic.cbz — 001.png`,**不含** 00000_ 前缀)。
- archive 模式下**删除/重命名/移动/覆盖式保存**动作**灰置**(内容是临时副本);
  「复制到文件夹」「另存为」仍可用(导出到包外)。
- 最近文件记的是**压缩包路径**(下次能重开),不是临时页路径。
- 切回普通图片后,上述破坏性动作恢复可用。

> 单张多格式样张(PNG/JPG/BMP/WebP/静态&动态 GIF/多页 TIFF/EXIF)见上级 `PicTest/`。
