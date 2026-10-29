# B7-T3 / T5 / T6 实现方案

> 日期:2026-10-30。B7-T1(AI 模型管理)、B7-T2(超分处理前检查)已实现。用户的决定:T3、T6 参考市面上的做法,T5 按推荐走 B。

## 决定(参考市面做法,2026-10-30 查证)

**T3 → Windows ML 运行库(自带 DirectML),设备页照商业软件的「自动 / 指定显卡 / 只用 CPU」+ 出错回退。**
- 微软官方渠道:DirectML 转入维护后,ORT 的 DirectML 版改由 Windows ML 分发。
  - NuGet `Microsoft.Windows.AI.MachineLearning` 2.5.96 自带 ORT 1.28.3 + DirectML,最低 Win10 1903。
  - C/C++ 只能自包含部署,约 41 MB。Win11 24H2+ 还能按硬件自动下载 NVIDIA / Intel / AMD / 高通的 EP。
  - 这就是独立的 DirectML NuGet 停在 1.24.4 的原因:换了发行渠道,不是没人维护(ORT 1.30 / 1.31 的发布说明里仍有 DirectML 修复)。
- 开源:
  - chaiNNer:NVIDIA 走 CUDA / TensorRT,AMD / Intel 走 NCNN(Vulkan)。
  - Upscayl:只用 NCNN Vulkan 跑 Real-ESRGAN。
  - Krita AI Diffusion:PyTorch 的 CUDA / ROCm / XPU。
  - 这些路线要么得装 CUDA 或 PyTorch,要么只适合超分;LaMa / BiRefNet 这类模型用不了。
- 商业:DxO PhotoLab、Topaz、Lightroom 在 Windows 上走 DirectML / Windows ML 或厂商后端,都给「自动 / 指定显卡 / 只用 CPU」(这是已有了解,本次没能联网逐条核实)。
- 计划:
  - 用 Windows ML 带的 ORT 换掉现在的 CPU 运行库,只留一套。它的下载包 52 MB,比现在的 83 MB 还小。
  - 要在 1.28.3 上重做四个模型的加载与结果校验;不过关就退回「CPU 1.31 + Windows ML 显卡包」两套。
  - 许可证(微软软件许可,NuGet 要求接受)接入前要看清再分发条款。

**T3 许可证核查(2026-10-30,读了 NuGet 包里的 license.txt)**

| | Windows ML 运行库(`Microsoft.Windows.AI.MachineLearning` 2.5.96) | 两套:CPU 版 ORT 1.31(MIT)+ 显卡包(ORT DirectML 1.24.4,MIT + `Microsoft.AI.DirectML` 1.15.4) |
|---|---|---|
| 再分发 | 允许(随应用分发的文件),但附带条件:要让最终用户同意不低于微软条款保护力度的协议,发布方要为微软承担赔偿(indemnify) | DirectML 可再分发许可只写「可以在你开发的应用里复制和分发」,没有最终用户协议和赔偿条款 |
| 数据条款 | 「软件可能收集你的使用信息发给微软,多数场景可关闭,但不是全部」 | DirectML 许可里同样的标准条款;ORT 本身可以关遥测 |
| 版本 | ORT 1.28.3,微软主推 | 显卡包的 ORT 停在 1.24.4,DirectML 处于维护状态 |
| 下载(用 HTTP 分段请求只取需要的文件) | 约 17.5 MB(onnxruntime 7.6 + DirectML 9.5 + WinML 0.4),落盘约 43 MB | 显卡包约 15.3 MB(onnxruntime 6.0 + DirectML 9.3),落盘约 36 MB;CPU 版不变 |

两条路都能用分段请求直接从 nuget.org 取单个文件,不用下载整包,也不用我们托管。

**用户决定(2026-10-30)**:走 Windows ML 运行库,哪个新用哪个。所以:
- CPU 仍用 ORT 1.31,比 Windows ML 带的 1.28.3 新。
- 显卡用 Windows ML 2.5.96(ORT 1.28.3 + DirectML),比冻结的 DirectML 包 1.24.4 新。

**已实现**:
- 清单 `gpuRuntime`:整包下载(52 MB)后只解出 `onnxruntime.dll` 和 `DirectML.dll`,按大小和 SHA-256 校验。下载前弹出微软许可条款,用户同意才下。
  - 分段请求只取单个文件可以省下约 35 MB,但要给下载器加整套 ZIP 中央目录解析;先没做。
- worker:
  - `provider = "dml"` 时校验 `DirectML.dll`,并按完整路径先装入它(`onnxruntime.dll` 静态导入它,System32 里还有一份旧版)。
  - ORT API 版本往下协商,用 `GetExecutionProviderApi("DML")` 按显卡序号追加 DirectML。
  - 失败时把 ORT 原文(系统代码页)作为 `detail` 带回。
- 宿主:
  - `executionPlan` 按偏好(`ai/device` → 环境变量 `JANUS_AI_DEVICE`)选显卡。「自动」挑专用显存最多的独立显卡;它上次出过错,就先用 CPU。
  - 显卡那次失败:记进 `device-status.json`,用 CPU 运行库重做一次。
- 显卡列表(DXGI):跳过软件渲染器,并去掉远程桌面 / 串流软件虚拟显示器造成的同卡重复项。
- 界面:插件 ▸ 工具 ▸ AI 推理设备…(自动 / 每块显卡 / 只用 CPU,出错提示与「重试」,复制诊断信息);AI 模型页多一行「显卡加速运行库」。
- 本机实测(RTX 4090 + UHD 770):
  - MODNet 在 DirectML 上跑通,蒙版与 CPU 的平均差 < 1%。
  - 指定不存在的显卡号时记下 `887A0002`,自动用 CPU 做完。(2026-10-30):
- 核心 `janus/core/RawDevelop.h`:`decodeRaw` 走 LibRaw 16 位 sRGB,有进度,可取消,半尺寸供预览;`developDecoded` 是 16 位图像层。
  - 解码层只管两样:白平衡来源(拍摄时 / 自动)和高光模式(高光恢复 0 = 裁切,1–39 = 混合,40+ = 重建),变了才重新解码。
  - 图像层管:自定义色温 / 色调(相对拍摄时白平衡的增益)、曝光、高光压缩、亮度降噪(自引导滤波)、锐化(USM)。曝光、色温、高光压缩在线性光里算;降噪、锐化只动亮度,差值加回三个通道。
- 存储:`EditRecord::source` 存显影参数。这张 RAW 的「原图」= 按参数显影出的全尺寸图,编辑步骤叠在它上面;只显影、没别的编辑时记录也保留。
- 换底图:`EditorSession::rebase` 清撤销历史,新底图算已保存(原文件不改)。之后在后台把原有步骤叠回去。
  - 没显影过时做的编辑是叠在内嵌预览上的。尺寸不同时先确认,再清掉这些编辑;重开按记录套用时直接清,不询问。
- 界面:编辑 ▸ RAW 显影…(只对 RAW 可用)。
  - 对话框先显示内嵌 JPEG,后台解半尺寸;解完切到「全尺寸」层级,滑块即时预览。
  - 确定后主窗口在后台做全尺寸显影,状态栏显示进度。
- 重开:记录里有显影参数,就先显影再叠步骤。关了自动套用时提示「这张 RAW 有上次的显影参数」,点「恢复」再做。顺手修了「恢复」按钮在关了自动套用时只会再弹一次提示的问题。
- 测试用手写的最小线性 DNG(`tests/TestDng.h`)走真实 LibRaw 解码;CI 没有 LibRaw 时这几项跳过。

**T6 → 照 darktable:lensfun 数据库随安装包内置。**
- 开源:
  - darktable 链接 lensfun,打包时跑 `lensfun-update-data`,把最新数据库打进安装包;校正方式三选一:嵌入元数据(索尼 / 富士 / 奥林巴斯 / 松下 / DNG 自带的参数)、lensfun、只校正暗角。
  - RawTherapee 用 lensfun 自动匹配,另可用用户自带的 Adobe LCP 配置。
  - digiKam 用 lensfun。
- 商业:Lightroom、Capture One 用自家配置,随版本更新;DxO 按检测到的机身镜头在线下载光学模块(未核实)。
- 计划:
  - 数据库固定到某个提交,放进仓库,随插件打包;用脚本更新。
  - 校正方式先做 lensfun 和只校正暗角;嵌入元数据要解析各家 makernote,放到下一步。
  - 匹配规则照 lensfun:按字符类分词,EXIF 镜头名的每个词都要在库里的型号中出现,得分 = 2×命中 / (两边词数之和)。
  - 插值:畸变、色差在相邻焦距间插值;暗角按焦距 / 光圈 / 对焦距离做反距离加权(p = 3.5),和 lensfun 一致。

## T3 AI 推理设备(显卡加速)

**看板要的**:选「自动 / 独立显卡 / 集成显卡 / 只用 CPU」;自动时优先显卡,驱动报错(如 `887A0005` 设备已移除)自动回退 CPU 并记下来;「复制诊断信息」只含设备型号、驱动版本、错误码。

**现状**:`JanusAiWorker` 动态加载 ONNX Runtime **1.31.0 CPU 版**,按模型清单从官方 Release 下载、校验 SHA-256。

**GPU 路线(2026-10-30 实查)**

| 路线 | 覆盖 | 额外下载 | 维护状态 | 代价 |
|---|---|---|---|---|
| DirectML EP | 所有 DX12 显卡,Win10 1903+ | ORT DirectML 版 + `DirectML.dll`,解出来约 40 MB(待实测) | NuGet `Microsoft.ML.OnnxRuntime.DirectML` 停在 **1.24.4**(CPU 版已到 1.31.1);`Microsoft.AI.DirectML` 停在 1.15.4,微软已转为维护状态 | 要第二套、旧 7 个小版本的运行库;官方只发 NuGet 包(DirectML 包 202 MB),要么用户下整包再解出两个 DLL,要么我们自己托管解出的文件 |
| CUDA | 只有 NVIDIA | ORT GPU 包 + CUDA / cuDNN,几百 MB 到 GB | 活跃 | 太重,覆盖窄 |
| Windows ML | Win11 24H2+,系统按硬件自动装 NVIDIA / Intel / AMD / 高通的 EP | 由 Windows App SDK / 系统提供 | 微软主推(`Microsoft.Windows.AI.MachineLearning` 2.6) | 要 Windows App SDK 运行时和引导;Win10 用不了;worker 的推理接线要换一套 |

**建议**:先做 DirectML,作为可选的「显卡加速包」:CPU 版仍是默认,用户在设备页选显卡时才下载。理由:它是唯一跨厂商、又不用换整套接线的方案。Windows ML 等最低系统要求能提到 Win11 24H2 时再换。

**要你定**:
1. 用不用 DirectML 这条已冻结的路线?
2. 文件从哪里下载:用户下官方 NuGet 包(202 MB),还是我们在发布页托管解出的两个 DLL(约 40 MB,要签名和维护)?

## T5 RAW 可调整显影

**看板要的**:
- 画质分三档:预览(内嵌 JPEG,立即可用)/ 全尺寸(按当前参数解码,有进度)/ 导出(16 位,只在另存时生成)。
- 参数:曝光、白平衡(拍摄时 / 自动 / 自定义)、高光恢复、降噪、锐化。
- 参数存在 JanusPic 里、原文件不改,下次打开沿用。

**现状**:
- `RawImageSource` 默认只解内嵌预览;「完整解码」是全局开关(`perf/rawFullDecode`),重启才生效。
- 转换插件里另有一套作用在已解码图上的 8 位冲洗管线(`convert_engine::develop`)。

**两种做法**

| | A. 在已解码图上调(编辑记录里一步) | B. 解码层 + 图像层混合(推荐) |
|---|---|---|
| 做法 | 全尺寸解码一次(相机白平衡),显影参数作为参数化步骤 `raw.develop` 进编辑记录 | LibRaw 按「高光恢复档位」做 16 位全尺寸解码,这一档改了才重新解码(2–5 秒);曝光、白平衡微调、降噪、锐化在 16 位图上算,拖滑块即时;参数也记成编辑记录里的一步 |
| 存储 / 沿用 | 直接复用 B7-T4 编辑记录 | 同左,解码档位记在同一条记录里 |
| 画质 | 白平衡和高光恢复只能在已裁切的数据上做,过曝区救不回来;现有管线是 8 位 | 白平衡、高光恢复在 RAW 数据上做;整条 16 位 |
| 要新做的 | 打开显影面板时把当前图换成全尺寸解码(core 里加「替换当前文档底图」的接口);16 位化现有管线 | 同左,再加 LibRaw 进度回调和按档位重新解码 |
| 工作量 | 中 | 中偏大(大约多出三成) |

**建议 B**。用户打开「RAW 显影」就是冲着 RAW 的宽容度来的,A 做出来和普通调色差不多。

**要你定**:
1. 选 A 还是 B?
2. 全局开关「完整解码」要不要保留?建议保留:它决定一打开就解全尺寸,显影面板则是按需解。

## T6 镜头校正

**看板要的**:
- 按 EXIF 自动识别机身 + 镜头 + 焦距,匹配内置镜头库。
- 畸变 / 暗角 / 色差可分别开关。
- 没匹配上时可手动选相近镜头,或只校正暗角。
- 校正写进编辑结果,可在编辑记录里重调。

**数据来源**:
- [lensfun](https://github.com/lensfun/lensfun) 的镜头数据库是事实标准:darktable、RawTherapee 都用它。
- 数据库维护很活跃(最新提交 2026-10-28),59 个 XML 共 5.2 MB,压缩后约 1 MB。
- 许可:数据是 CC BY-SA 3.0(要署名;数据库本身改了要同样许可共享,不影响我们的代码)。
- 库是 LGPL-3,依赖 GLib,发行版停在 0.3.4(2023)。

**建议**:
- 不引入 lensfun 库(GLib 在 Windows 上太重),只用它的数据库。
- 畸变(poly3 / poly5 / ptlens)、暗角(pa)、横向色差(linear / poly3)按 lensfun 文档里公开的公式自己实现。
- 做成参数化步骤 `lens.correct`,接进 B7-T4 编辑记录。
- 识别用 LibRaw 的镜头信息(RAW)和 EXIF `LensModel`(JPEG / HEIC)。

**要你定**:
1. 用不用 lensfun 数据库(CC BY-SA 3.0,要在关于页和许可文件里署名)?
2. 数据库怎么来:随安装包内置(约 1 MB,跟着版本更新),还是像模型一样用到时下载(能单独更新,但要多一条下载和校验)?
