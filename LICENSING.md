# JanusPic 许可与组合版本分发

JanusPic 原有代码继续使用根目录 [Apache License 2.0](LICENSE)，文件已有的版权和许可证声明保持有效。第三方文件以各自的声明为准。

2026-10-19 引入并修改的 Snow 设置搜索、编码产物、日常工具栏、剪贴板缓存、快捷键规范化、Windows 分享契约、系统缩略图回退、Windows Shell 日常操作和 Windows 锁屏背景实现使用 **GPL-3.0-or-later**，具体文件、固定来源提交与修改范围见 [Snow 移植说明](licenses/snow-apps/NOTICE.md)。这些文件不能仅按 Apache-2.0 分发。

包含这些代码的 JanusPic 组合程序按 GPL v3 的条件分发。Apache-2.0 原代码的许可不会因此消失；发行包同时保留 Apache、GPL 以及其他第三方许可。参见 [Apache 的 GPL 兼容性说明](https://apache.org/licenses/GPL-compatibility.html)。

对外发布该组合版本的二进制时，须同时提供该版本完整的对应源码及构建、安装所需脚本，包含本项目的修改和所需依赖源码（系统库例外以各许可定义为准）。下载发行包的同一位置应明确链接到准确版本的对应源码；只链接 Snow 上游、仅提供本文或使用不能对应实际二进制的旧 tag 都不够。正式签名不替代源码提供义务。

本轮开发构建尚未对外发布。发布时按 [发布流程](docs/发布流程.md) 复核对应源码和第三方分发要求。
