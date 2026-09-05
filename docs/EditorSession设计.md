# EditorSession：统一编辑状态与版本校验

## 职责与边界

- `core::DocumentSession` 管理文件解码、页码导航、解码缓存和文件戳复核。其 `currentImage()` 仍是解码源，不冒充用户已编辑的图片。
- `core::EditorSession` 管理已展示的图片身份、当前可编辑像素、全尺寸标记、动画帧、加载/错误状态和有预算的撤销历史。不依赖 QWidget、MainWindow、EventBus 或插件。
- `ImageView` 管理渲染、缩放、旋转/翻转、手势和播放体。静态像素由 EditorSession 提交后交给视图显示；播放体的新动画帧反向同步到 EditorSession。两端通过 QImage 隐式共享，避免额外深拷贝。
- `MainWindow` 负责文档事件与展示的装配，`IImageEditUiService` 是插件的窄接口；不再各自持有展示路径、页码、待翻页标记、撤销栈或 APNG 编辑世代。

EditUndoStack 已移到 core 的私有实现，默认历史预算仍为 512 MiB，当前帧不逐出。前后对比只能使用尚未被预算逐出的原始基态。

## 版本契约

`EditorVersion` 包含编辑会话 UUID、文档状态版本和编辑版本；不是文件名、指针或 QImage::cacheKey，也不是安全凭证。

文档状态版本在 open/翻页意图、关闭、解码成功/失败及同步全尺寸升级时推进。事件携带该版本，MainWindow 丢弃与文档当前状态不一致的排队事件，重复 opened 不重置已提交编辑。预读和单纯缓存失效不代表展示状态已经改变。

EditorSession 的编辑版本在换图、加载、关闭、失败恢复、全尺寸替换、像素编辑、撤销、重做及动画换帧时推进，不回退、不因重新打开同一张图片而复位。因此以下情况均不能复活旧任务：

- A → B → A，或同一路径命中缓存后重新打开。
- 翻页尚未完成，文档仍报告旧页码的窗口。
- 编辑后撤销回原图，底层 QImage 又变成原来的 cacheKey。
- 动画循环再次显示同一缓存帧。
- 另一窗口恰好拥有相同图片和版本数字。

所有回写同时检查票据和 **DocumentSession 此刻的状态版本**，不能只检查 UI 最后处理过的版本。后者无法覆盖“文档已变、queued UI 事件还未执行”的间隙。

## 插件接入

```cpp
const auto snapshot = edit->captureSnapshot();
if (!snapshot.isValid()) return;
// worker 只捕获 snapshot.image 等值，不捕获窗口或 EditorSession。
// ...处理完后回到 GUI 线程...
if (!edit->applyImage(result, snapshot.version)) return;
```

captureSnapshot 先确保全尺寸；无法完整解码或处于切图/翻页窗口时返回无效快照，不把缩略帧交给编辑。对播放中的动画会暂停在捕获帧，用户可通过播放控件恢复；普通 `currentImage()` 读取不暂停播放。

`isCurrent(version)` 可提前避免无用计算，但不是提交保证：最后仍必须调用带版本的 applyImage。多个任务基于同一快照时，首个成功提交会使其他结果失效。工作线程直接读取/修改编辑会话的调用会被拒绝；跨线程只传值快照。

视图替换期间另有很短的展示重入保护：Qt 同步信号（如销毁播放体）不能在像素安装到一半时再次捕获或回写编辑。它不持有图片或版本，只保护 MainWindow 的装配步骤。

无版本 applyImage 仅保留给同步 GUI 兼容入口，不能用来提交异步或对话框结果。所有内置编辑插件均已迁移。工作台中的局部参数/矢量撤销仍留在各对话框内；应用后的整图撤销只有 EditorSession 一份。旧插件撤销/重做命令 ID 保留为全局历史的别名，菜单显示为“撤销编辑/重做编辑”。

“应用并另存为”事件必须携带 `editorVersion`，排队期间切图或出现新编辑则取消这次请求，不能另存另一张图片。APNG 安装也复用编辑票据，并保留独立的磁盘文件戳检查和取消令牌。

## ABI 与验证

IDocumentSession 追加 stateRevision；IImageEditUiService 追加快照、校验、版本化应用及历史操作接口。插件 ABI 从 `janus-plugin-2.2` 升为 `janus-plugin-2.3`，宿主、内置插件及测试夹具同步更新；旧二进制需重编译，不能混用。

EditorSessionTest 覆盖独立快照、预算、竞争提交、ABA、动画循环、错误恢复、线程边界和重复/陈旧事件。MainWindowEditorSessionTest 通过真实编辑服务验证排队窗口、同路径重开、共享历史和翻页失败；多页源为明确的测试桩，Qt 基础 CI 不依赖 TIFF SDK 也会运行这些边界测试。DocumentSessionTest 额外检查事件版本及同步升级后的晚到全尺寸结果。
