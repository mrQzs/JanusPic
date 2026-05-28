# 打开失败时清空旧缩略图

> 状态：已实现（2026-05-28）
> 类型：缺陷修复
> 范围：`MainWindow` 打开失败状态、缩略图栏同步、回归测试

## 背景

用户先打开一个包含正常图片的文件夹后，缩略图栏会显示该文件夹的图片列表。随后如果再打开一个不能加载的图片，或者打开一个没有可显示图片的文件夹，主视图进入错误或空状态，但缩略图栏仍保留上一组图片，造成当前上下文误导。

## 处理策略

- 在 `MainWindow` 内新增统一的 `clearThumbnails()`，由窗口负责清空缩略图模型、选择状态和当前索引。
- `openPath()` 建立导航上下文失败时立即清空缩略图，避免非图片、缺失文件或不可枚举目录继续显示旧列表。
- `document.error` 和 `document.closed` 事件到达时清空缩略图，使主视图错误/关闭状态与底部栏一致。
- 打开空文件夹和拖放空文件夹时也清空缩略图，覆盖菜单与拖放两条 UI 入口。

## 复查顺序

1. `ui/src/MainWindow.cpp`：先看 `clearThumbnails()`，确认清空行为只重置缩略图模型和选择状态。
2. `ui/src/MainWindow.cpp`：再看 `openPath()`、`onActionOpenFolder()`、`onDocumentEvent()`、`dropEvent()`，确认所有打开失败路径都会调用清空。
3. `ui/include/janus/ui/MainWindow.h`：确认只新增私有 helper，没有扩大公共 API。
4. `tests/MainWindowThumbTest.cpp`：确认回归覆盖“正常目录 -> 坏图”和“正常目录 -> 空文件夹”两类复现路径。

## 验证

- `cmake --build build/vs-x64-opencv --config Release --target tMainWindowThumb`：通过。
- `ctest --test-dir build/vs-x64-opencv -C Release -R MainWindowThumb --output-on-failure`：通过。
- `ctest --test-dir build/vs-x64-opencv -C Release --output-on-failure`：14/14 通过。
- `cmake --build build/vs-x64-opencv --config Release --target JanusPic`：Release 主程序重新生成。

## 注意事项

当前策略是“打开目标不能形成有效图片上下文时，缩略图栏不继续代表旧上下文”。如果以后要支持“坏图在同目录中仍保留目录缩略图并只标记该项失败”，需要重新定义缩略图栏在解码失败时的产品语义，并补充单项失败状态 UI。
