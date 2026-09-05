# P82 本地抠图设计

> 状态：首版决策稿
>
> 日期：2026-09-04

## 产品定位

JanusPic 的首版抠图定位为“轻量、离线、参数可调”的当前图片编辑能力，而不是云端 AI 服务，也不宣传成适用于所有复杂场景的一键智能抠图。首版面向电商白底图、扫描签名、图标、截图、证件照及其他纯色或近纯色背景；输出保持原图尺寸，以透明 alpha 替换背景，再通过现有 `IImageEditUiService::applyImage()` 回写显示图。

建议菜单名称使用“移除背景…”；对话框明确显示“本地处理，不会上传图片”，并提供棋盘格、白色和黑色三种预览背景。应用结果时保留原有透明度：`Aout = Ain * Amask / 255`。JPEG 等不支持 alpha 的格式继续由现有保存链路提示，抠图插件本身不直接覆盖文件。

## 首版：纯 Qt 边界连通方案

首版采用“边界连通色键”，不冒充 GrabCut：

1. 从四边自动取样主导背景色；用户也可用吸管替换背景样本。用 RGB 均方色差而非逐通道固定阈值比较像素，容差由用户可调。
2. 始终从图像边界出发，自动模式以边缘主色、吸管模式以用户选定颜色作为判定样本，再使用非递归的 8 邻接像素队列泛洪。只有颜色接近样本且与边界连通的区域才会被移除，避免误删主体内部同色但封闭的区域。
3. 在“确定背景”和“确定前景”之间保留软过渡带，用平滑插值生成 8 位 alpha；羽化只作用于边界带，不能对整张蒙版做全局模糊。
4. 首版提供容差、边缘羽化、净边和反相；“保留/移除”修补笔刷及其局部撤销/重做作为下一阶段。未来笔画必须是硬约束，重算时不能被自动分类覆盖。
5. 实时预览在等比例缩小的工作图上计算；用户点击“应用”后才在后台对原分辨率执行一次同算法。放大预览蒙版只能作为全分辨率分类的提示，不能直接双线性放大后当最终 alpha，以免产生轮廓漂移和假透明边。

该方案全部使用 Qt/C++ 与项目已有基础设施即可实现，不需要模型、网络、Python、OpenCV 或新的运行时 DLL。复杂背景下参数调整仍无法得到满意结果时，应提示“当前模式更适合纯色或近纯色背景”，而不是静默产生破坏性结果。

## 本轮不内置 ONNX Runtime / OpenCV 的原因

- OpenCV 的 GrabCut 是矩形加前景/背景笔画驱动的迭代图割，并非自动 alpha matting。OpenCV 官方教程本身展示了头发被误删、仍需手工修补的情况。OpenCV 采用 Apache-2.0，许可不是障碍，但 JanusPic 当前不依赖 OpenCV，仅为这一个入口重新引入 `core/imgproc` 会增加安装体积、DLL 面和发布维护成本，收益不足。[GrabCut 官方教程](https://docs.opencv.org/4.x/d8/d83/tutorial_py_grabcut.html)；[OpenCV 许可](https://github.com/opencv/opencv/blob/4.x/LICENSE)
- ONNX Runtime 采用 MIT，但“运行时”之外还必须确定模型、模型许可、固定预处理和质量基线。当前官方 `Microsoft.ML.OnnxRuntime 1.29.0` NuGet 下载包为 147.83 MB（包含多平台资产），直接纳入会显著改变 JanusPic 的轻量便携包；官方虽支持按模型裁剪算子和 minimal ORT build，但这应作为独立 AI 能力包构建，而不是首版前置依赖。[官方 NuGet](https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime)；[自定义/最小构建](https://onnxruntime.ai/docs/build/custom.html)；[MIT 许可](https://github.com/microsoft/onnxruntime/blob/main/LICENSE)
- ONNX Runtime 官方明确指出恶意模型可故意消耗大量内存或算力，近期版本也修复过外部数据任意文件读取等问题。因此未来只能加载 JanusPic 固定清单中、经过签名和哈希校验的模型，不能把任意 `.onnx` 文件当插件输入。[模型验证说明](https://onnxruntime.ai/docs/)；[官方发布与安全修复](https://github.com/microsoft/onnxruntime/releases)
- 2026 年 Windows AI API 已提供本地前景提取，但当前图像 AI API 要求 Copilot+ PC 的 NPU，并要求应用以 MSIX 声明 `systemAIModels` 能力；JanusPic 现有 Inno Setup/portable 分发不能把它作为通用基线，只能以后做可用时的加速后端。[Windows AI Imaging 概览](https://learn.microsoft.com/en-us/windows/ai/apis/imaging)；[Image Foreground Extractor](https://learn.microsoft.com/en-us/windows/ai/apis/image-foreground-extractor)

## 适用与失败场景

| 场景 | 首版预期 |
| --- | --- |
| 白色/单色/渐变较小的商品背景 | 自动结果良好，少量调容差 |
| 扫描签名、Logo、截图素材 | 良好；边界连通可保护封闭内区 |
| 人像配纯色墙、绿幕 | 可用；发丝质量取决于前景/背景色差 |
| 背景有阴影或压缩噪声 | 可调容差和羽化；首版可能无法完整移除 |
| 主体与背景近色且相连 | 易误删；须等待后续“保留”笔刷或 AI 后端 |
| 街景、树林、室内杂乱背景 | 不属于首版自动能力 |
| 玻璃、烟雾、婚纱、运动模糊、反光 | 单张 RGB 本身欠定，传统色键不能可靠还原真实透明度 |
| 多主体且主体贴边 | 自动边界采样可能污染；可尝试吸管，仍可能失败 |

OpenCV 的 GrabCut 论文/教程以及 MODNet、RVM 论文都区分了“分割掩码”和逐像素 alpha matte；二值分割直接用于换背景会出现明显边缘伪影。首版必须在界面和文档中如实描述这个质量边界。[MODNet 论文](https://arxiv.org/abs/2011.11961)；[RVM 论文](https://arxiv.org/abs/2108.11515)

## 安全、内存与线程约束

- 全程离线，无网络权限、遥测、临时上传或后台模型下载；源图和蒙版只在进程内。若未来使用官方 ONNX Runtime 构建，要关闭非必要遥测并继续在 UI 中说明本地处理。[ONNX Runtime 隐私说明](https://github.com/microsoft/onnxruntime/blob/main/docs/Privacy.md)
- 对宽、高、像素数和所有 `stride * height`/缓冲区乘法做溢出检查。使用比解码器更严格的 64 MP / 768 MiB 单任务护栏，并把调用方仍持有的源图、工作格式转换、输出图、字节蒙版及最坏情况像素索引队列都计入峰值；预计超限时拒绝全分辨率应用。
- 禁止递归 flood-fill；使用连续的整数像素索引队列和字节蒙版，每个像素最多入队一次，避免为每个节点单独堆分配。源 `QImage` 通过隐式共享传入，但护栏仍按其实际存储收费；算法所需的工作副本和最终输出也单独计量。
- 实时预览限制到不超过约 2 MP；参数拖动做 debounce，并以 generation id 丢弃旧结果。长循环定期检查取消标志。
- 插件使用私有 `QThreadPool`，`maxThreadCount=1`；每次全图计算先取得 `janus::base::HeavyWorkPermit`，禁止在算法内部再开启无界并行。GUI 线程只更新控件和接收结果。
- 应用前再次核对当前文档路径、页码和 `QImage::cacheKey()`，避免用户切图后把旧任务结果写入新图。插件关闭时断开回调、请求取消并等待线程池排空，遵循现有 OCR/二维码/自动增强插件的卸载规则。
- 测试至少覆盖：空图、1×1、透明源图、负 `bytesPerLine` 假设禁用、超大尺寸拒绝、主体贴边、封闭同色区、既有 alpha 相乘、取消/关闭、切页后的陈旧结果、全背景和全前景。

## 未来可插拔 AI 后端评估

AI 后端应实现独立的 `IMattingBackend` 形态；基础插件永远保留传统引擎和无模型回退。模型作为数据包按需安装，运行时/模型均固定版本，复用发布链的 HTTPS、精确长度、SHA-256、detached CMS/Authenticode 与原子替换，不允许自定义算子或 ONNX external data。下载后推理仍完全离线。

| 方案 | 体积与公开性能 | 质量/范围 | 许可与商用风险 | JanusPic 建议 |
| --- | --- | --- | --- | --- |
| MODNet | 官方研究演示以约 512 边长推理，论文为 GTX 1080 Ti 上 67 FPS；官方仓库提到的 7 MB 在线模型未公开，不能据此制定包体预算 | 真正的单图人像 alpha matting，对头发和孔洞优于普通分割；不适合商品、动物或任意物体 | 仓库明确声明代码、模型和 demo 为 Apache-2.0 | **第二阶段首选人像后端**；自行固定并复核 ONNX 导出物，Windows CPU 性能必须实测 |
| U²-Net / U²-NetP | 公开权重 176.3 MB / 4.7 MB；论文在 320×320、GTX 1080 Ti 上为 30/40 FPS | 通用显著物体检测，输出是显著性概率而非物理 alpha；小模型适合粗蒙版，发丝/透明材质有限 | 仓库有 Apache-2.0 LICENSE，但权重通过外部 Drive 分发且 README 未单独写明权重授权，发布前应取得明确的权重许可结论 | 可作为小型通用**粗选后端**，必须接首版边缘/笔刷精修，不应宣传为高质量 matting |
| BRIA RMBG 1.4 | 1024×1024、44.1M 参数；官方 ONNX 为 176 MB，FP16 88.2 MB，量化 44.4 MB | 人物、物体、动物、文字等通用背景移除，输出灰度蒙版；质量范围较广 | 明确仅非商用，商业使用需与 BRIA 签约 | 默认发行版**不内置**；只有取得商业许可后才评估 |
| BRIA RMBG 2.0 | 约 0.2B 参数；ONNX 1.02 GB，最小列出的 Q4F16 仍为 234 MB | 更强的通用高分辨率二分图分割，输出 8 位 alpha | CC BY-NC 4.0，商业使用需协议 | 体积和许可均不符合轻量默认包，不采用 |
| Robust Video Matting | 官方 MobileNetV3 ONNX：FP32 14.3 MB、FP16 7.16 MB；ONNX 已在 CPU/CUDA 测试，公开速度数字主要是 GPU | 真正的人体视频 alpha + 前景色，递归状态带来时序稳定；不是通用静态物体模型 | GPL-3.0，纳入当前分发存在显著合规义务 | 仅在未来视频编辑阶段、完成法律评审后考虑，不用于本轮静态抠图 |
| SAM ViT-B/L/H | 官方权重约 375 MB / 1.25 GB / 2.56 GB | 点/框提示下的通用对象分割，输出 mask，不是真实 alpha；仍需独立 matting 精修 | 模型/代码 Apache-2.0 | 体积和 CPU 成本过高，不用于一键去背景；只可能作为未来专业交互选区 |
| MobileSAM | 官方权重 38.8 MB，9.66M 参数；仓库报告单 GPU 点提示流程约 12 ms，但没有可直接套用的 Windows CPU 承诺 | 比 SAM 轻的交互分割，仍是 mask 而非 alpha | Apache-2.0 | 可在后期作为点/框选主体后端，后接传统或专用 alpha matting |
| Windows AI Image Foreground Extractor | 模型由系统管理，不增加应用模型包；返回 0–255 灰度 alpha | 本地自动前景提取，最贴合目标体验 | 平台 API；当前受 Copilot+ NPU、较新 Windows 与 MSIX capability 限制 | 未来做运行时能力探测后的可选快路径，绝不能成为唯一实现 |
| ONNX Runtime / Windows ML | ORT 可按模型裁剪为 ORT format；Windows ML 可共享系统运行时与执行提供器 | 是推理基础设施，不决定抠图质量；默认 ORT 会按物理核心创建线程 | ORT 为 MIT；模型许可仍需逐一审计 | AI 阶段优先试 Windows ML framework-dependent 或 CPU-only minimal ORT；线程数必须接入 Janus 全局预算并关闭 spinning |

ONNX Runtime 默认 CPU session 会使用物理核心数规模的 intra-op 线程，并允许每 session 独立线程池。JanusPic 若接入它，应使用 sequential execution、限制 intra-op 线程到 `nestedWorkerLimit()`、关闭 spinning，并尽量使用全局线程池，防止与解码/缩略图/OCR 重任务叠加。[ORT 线程管理](https://onnxruntime.ai/docs/performance/tune-performance/threading.html)；[Windows ML 迁移与共享运行时](https://learn.microsoft.com/en-us/windows/ai/new-windows-ml/migrate-to-windows-ml)

## 官方来源

- [MODNet 官方仓库（含模型许可声明）](https://github.com/ZHKKKe/MODNet)；[MODNet 论文](https://arxiv.org/abs/2011.11961)
- [U²-Net 官方仓库](https://github.com/xuebinqin/U-2-Net)；[U²-Net 论文](https://arxiv.org/abs/2005.09007)；[仓库 LICENSE](https://github.com/xuebinqin/U-2-Net/blob/master/LICENSE)
- [BRIA RMBG 1.4 官方模型卡](https://huggingface.co/briaai/RMBG-1.4)；[1.4 ONNX 文件尺寸](https://huggingface.co/briaai/RMBG-1.4/tree/main/onnx)
- [BRIA RMBG 2.0 官方模型卡](https://huggingface.co/briaai/RMBG-2.0)；[2.0 ONNX 文件尺寸](https://huggingface.co/briaai/RMBG-2.0/tree/main/onnx)
- [RVM 官方仓库](https://github.com/PeterL1n/RobustVideoMatting)；[官方发布模型尺寸](https://github.com/PeterL1n/RobustVideoMatting/releases/tag/v1.0.0)；[GPL-3.0](https://github.com/PeterL1n/RobustVideoMatting/blob/master/LICENSE)
- [Segment Anything 官方仓库与权重](https://github.com/facebookresearch/segment-anything)；[SAM 论文](https://arxiv.org/abs/2304.02643)；[Apache-2.0](https://github.com/facebookresearch/segment-anything/blob/main/LICENSE)
- [MobileSAM 官方仓库](https://github.com/ChaoningZhang/MobileSAM)；[38.8 MB 官方权重](https://github.com/ChaoningZhang/MobileSAM/blob/master/weights/mobile_sam.pt)；[Apache-2.0](https://github.com/ChaoningZhang/MobileSAM/blob/master/LICENSE)
- [ONNX Runtime 官方文档](https://onnxruntime.ai/docs/)；[最小构建](https://onnxruntime.ai/docs/build/custom.html)；[线程管理](https://onnxruntime.ai/docs/performance/tune-performance/threading.html)
- [Windows ML 概览](https://learn.microsoft.com/en-us/windows/ai/new-windows-ml/overview)；[Windows AI Image Foreground Extractor](https://learn.microsoft.com/en-us/windows/ai/apis/image-foreground-extractor)
