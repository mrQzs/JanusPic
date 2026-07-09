# T10:部署裁剪 + LTO + OpenCV 插件延迟加载

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T10 占位)与
> `docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(§附:实测产物
> 体积清单;「下一阶段做(P2)」第 2/8 条)。T6 收官时挂出的「OpenCV 4 插件
> delay-load/换实现」独立项与 T10 同属部署优化,本片合并处理其中 **delay-load
> 半边**,「换实现」明示为非目标(见 §1 非目标与 §2.4)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。
> **修订记录**:v2(2026-07-10)——设计门一审 4 条(2中2低)全采纳:
> ①(中)tOpenCvDelayLoad 纯 QLibrary::load 测不到生产面——PluginManager
> 用 `PreventUnloadHint|ResolveAllSymbolsHint` 并 resolve 三入口 + `create()`
> (`PluginManager.cpp:256-293`),factory/构造误触 cv:: 会漏测 → 测试复刻
> 生产 load hints + resolve `janus_plugin_abi/create/destroy` + `abi()` +
> `create()`/`destroy()` 后再断言模块表(§5);②(中)可达性断言补
> imgproc(防「删 imgproc 留 core」半分发态漏测),且测试用 DLL 清单与
> /DELAYLOAD 清单同源生成防漂移(§5);③(低)/DELAYLOAD 参数从
> `JANUS_OPENCV_*_DLL` 变量取 basename 生成,不硬编码 4120(§2.3);
> ④(低)helper 带 MODULES 参数,palette 及 core-only 目标只挂 core,
> 以链接零 LNK4199 为验收(§2.3)。
> **v3(2026-07-10)**——二审 2 条(1高1中,均落在 v2 修订文字自身)采纳:
> ①(高)§5 模块表断言曾写 `GetModuleHandleW(L"opencv_core*.dll")`——
> 该 API 不支持通配符,恒 nullptr 假阴性 → 改为 CMake 注入精确 basename
> (与 /DELAYLOAD、可达性清单三处同源),core/imgproc 逐一断言;
> ②(中)§2.3 示例 `foreach(_m IN LISTS ARGN)` 会把 MODULES 关键字当
> 模块名且 `_M` 未经 TOUPPER 生成 → 换 cmake_parse_arguments + TOUPPER
> 真实可用版。二审确认其余(dxc 剔除/门控库收缩/双 zlib 定案/LTO 挂点)
> 无新缺陷,修完即可过门。**三审过门。**

## 1. 背景与目标

**现状(2026-07-10,全部为 `build/vs-x64-opencv/bin/Release` 实测,dumpbin 佐证)**:

- 输出目录运行时体积 ~130MB,大头与归属:
  - OpenCV 系 **76.9MB**:mkl_tbb_thread.2(27.68)+ imgproc(27.02)+ core
    (18.5)+ imgcodecs(3.35)+ tbb12(0.33)。`opencv_core4120.dll` 的
    import 表**硬依赖** `tbb12.dll`/`mkl_tbb_thread.2.dll`/`zlib.dll`(dumpbin
    实测)——core 一加载,MKL 27.68MB 必进进程。
  - dxcompiler.dll(13.65)+ dxil.dll(1.44)= **15.1MB**:windeployqt 部署
    (Qt 6.10 默认行为);本应用纯 QWidget raster,无 Qt Quick/RHI 表面。
    现有 flags 只有 `--no-system-d3d-compiler`(那是旧 d3dcompiler_47,不覆盖
    DXC)。**Qt 6.10 windeployqt 自带 `--no-system-dxc-compiler` 官方开关**
    (`--help` 实测存在:"Skip deployment of the system DXC (dxcompiler.dll,
    dxil.dll)")。
  - 双 zlib:`zlib.dll`(90KB,被 tiff/heif/opencv_core import)与
    `zlib1.dll`(90KB,被 raw_r/libpng16 import)。**两者同为 1.3.1**
    (VersionInfo 实测),分别来自 3rdparty/libzlib 与 3rdparty/libraw 两棵
    预构建树;import 表 DLL 名写死,合并须重链 LibRaw(预构建,仓外)。
- **opencv_imgcodecs4120.dll(3.35MB)+ libpng16.dll(0.19MB)是无主拷贝**:
  T6.5 后全仓零 `imgcodecs/imdecode/imwrite` 编译引用(grep 实测,仅历史注释);
  4 个消费插件(resize/palette/auto-enhance/geometry)dumpbin 实测只 import
  `opencv_core4120.dll` + `opencv_imgproc4120.dll`(palette 仅 core);
  `libpng16.dll` 唯一消费方是 imgcodecs。但 `JanusThirdParty.cmake` 的
  `JANUS_OPENCV_LIBS` 仍三模块全链、`JANUS_OPENCV_RUNTIME_DLLS` 仍拷
  imgcodecs 及其依赖(jpeg62/libpng16/tiff 顺带,前两者 tiff 段/jpegtran
  另有归属)。
- **4 插件 OpenCV 是加载期硬依赖**:20 插件在 `show()` 前全量 load
  (manifest `lazy` 是死代码,审核报告 §43),插件 DLL 一 load,import 表把
  opencv_core+imgproc(连带 MKL/TBB)全部拉进进程——**即使用户从不使用
  缩放/调色板/自动增强/任意角旋转**。cv:: 调用点实测全在引擎函数体内
  (命令触发路径),无静态 cv 对象,无 initialize/activate 期触碰
  → MSVC `/DELAYLOAD` 的理想标的。
- janus 自有二进制(janus-base/plugin-sdk/core/ui 四模块 + 20 插件 + exe,
  合计 ~5.5MB)无任何 IPO/LTO 配置(顶层 CMakeLists 实测无
  `INTERPROCEDURAL_OPTIMIZATION`)。

**目标**:

- G1 **分发体积 −18.6MB**(130→~111MB,零功能损失):剔 dxcompiler/dxil
  (−15.1,官方开关+实测验证)、剔无主的 opencv_imgcodecs/libpng16
  (−3.5,门控库与拷贝清单收缩)。
- G2 **冷启动/常驻内存**:4 插件 OpenCV `/DELAYLOAD` 化——不触发编辑命令的
  会话,77MB OpenCV 模块(含 MKL)零映射零 I/O;插件 load 仅解析 janus/Qt
  依赖。
- G3 **janus 自有库 Release 开 IPO/LTO**:跨 TU 内联(引擎像素循环、core
  热路径)与小幅体积收益;带一键关断开关。
- G4 全程可验证:每步有 dumpbin 断言/删净重建回位/真机冒烟(T6.5 先例),
  防 PATH/残留 DLL 掩盖。

**非目标**(防蔓延):

- **不做 OpenCV「换实现」**(resize Lanczos/palette K-Means/auto-enhance
  CLAHE+Retinex/geometry 任意角的去 OpenCV 重写):XL 级算法手术,4 个
  golden 面重做,且碰 A1 16-bit 管线的 CV_16UC4 几何/缩放路径(16i 片落定,
  语义勿动)。它才是 −77MB 的真正来源,**delay-load 不缩体积**——本片把
  运行时成本先降为零,体积留给独立立项(见 §2.4 取舍)。
- 不做插件 manifest `lazy` 生效化(PluginManager 生命周期机制改造,涉 20
  插件语义;OpenCV 这个最大标的已被 delay-load 拿走,剩余收益量级待实测,
  独立评估)。
- 不重构建 OpenCV(WITH_LAPACK=OFF 甩 MKL):3rdparty 预构建树的再出包在
  仓外不可控,且若将来换实现路线成立则 OpenCV 整体退场,中间态投资无谓。
- 不动测试输出目录里的 *.txt 开发残渣(不属分发面;安装包裁剪属 P5)。
- 不做安装包(NSIS/MSIX,P5);本片验收以输出目录 bin/Release 的运行时
  DLL 集为准。

## 2. 方案与取舍

### 2.1 dxcompiler/dxil 剔除(片1)

**方案(推荐)**:`app/CMakeLists.txt` windeployqt 调用追加
`--no-system-dxc-compiler`。

- 依据:纯 Widgets 应用走 raster 后端,QRhi/D3D12 shader 编译无暴露面;
  dxc 二件套是 windeployqt 对 Qt Gui 的通用附带。
- 验证(「需实测」清零):删净输出目录 dxcompiler.dll/dxil.dll → 全量重建
  →断言**不回位**→ 真机启动冒烟(主窗/浏览器/放映/打印预览/编辑对话框
  各开一轮)+ 全量 ctest。任一环节露怯即回滚该 flag(回滚线明确,零改动
  成本)。
- 备选:POST_BUILD 里 `cmake -E rm` 手工删——对抗工具而非配置工具,升级
  Qt 后行为漂移,淘汰。

### 2.2 OpenCV 门控库收缩 + 双 zlib 定案(片1)

**方案(推荐)**:`JanusThirdParty.cmake`:

- `JANUS_OPENCV_LIBS` 收缩为 core+imgproc(imgcodecs 的 imported target
  与 find 一并删除);
- `JANUS_OPENCV_RUNTIME_DLLS` 收缩为 core/imgproc DLL + 依赖闭包
  tbb12/mkl_tbb_thread.2/zlib(zlib 本就随 TIFF/HEIF 段部署,幂等重拷无害
  但保留——OpenCV 段自足,Debug/无 TIFF 构建不破);**去 imgcodecs/
  jpeg62/libpng16/tiff**(jpeg62/tiff 归 TIFF 段与 jpegtran 部署管,
  libpng16 无人消费)。
- 消费方(4 插件 + 6 测试目标)链接语义不变——它们只用 core/imgproc 符号
  (dumpbin 实测),纯减法。
- 双 zlib **定案为「保留两份,记录在案」**:同版 1.3.1 无 CVE 分裂;
  `zlib1.dll` 被 raw_r.dll import 表写死(预构建),合并须仓外重链 LibRaw,
  90KB 收益不值;在 JanusThirdParty.cmake LibRaw 段落注释与本文档记录,
  防后人误删。
- 备选:把 imgcodecs 留在门控库「以防将来用」——违背「无主拷贝零容忍」,
  将来要用再加回(一行),淘汰。

### 2.3 OpenCV delay-load(片2)

**方案(推荐)**:JanusThirdParty.cmake OpenCV 段新增
`janus_delayload_opencv(target MODULES <core> [imgproc])` helper(与
`janus_copy_opencv_runtime` 并列,内聚同一门控上下文)。**/DELAYLOAD 的
DLL 名从 `JANUS_OPENCV_CORE_DLL`/`JANUS_OPENCV_IMGPROC_DLL` 取
`get_filename_component(... NAME)` 生成,不硬编码 4120**(find 逻辑允许
回退无版本名 `opencv_core.dll`,硬编码会在 3rdparty 换树时退化为未延迟
或 LNK4199——设计门低1):

```cmake
function(janus_delayload_opencv target)
    cmake_parse_arguments(DL "" "" "MODULES" ${ARGN})
    foreach(_m IN LISTS DL_MODULES)
        string(TOUPPER "${_m}" _M)
        get_filename_component(_dll "${JANUS_OPENCV_${_M}_DLL}" NAME)
        target_link_options(${target} PRIVATE
            $<$<NOT:$<CONFIG:Debug>>:/DELAYLOAD:${_dll}>)
    endforeach()
    target_link_libraries(${target} PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:delayimp>)
endfunction()
# 调用:janus_delayload_opencv(resize MODULES core imgproc)
#       janus_delayload_opencv(palette MODULES core)
```

- 挂点:4 插件 + 6 个链 `janus::opencv` 的测试目标(tGeometryEngine/
  tCropRotateModel/tCropRotateDialog/tResizeEngine/tAutoEnhanceEngine/
  tPaletteEngine)。测试目标同挂使**既有 ctest 直接回归「延迟触发→解析→
  执行」全链**——引擎用例首次 cv:: 调用即穿越 delay-load helper,解析失败
  当场红。
- Debug 门控与 OpenCV 链接门控同构($<NOT:$<CONFIG:Debug>>),否则对无
  import 的 DLL 指定 /DELAYLOAD 触发 LNK4199 警告。
- **按目标精确挂模块集**(设计门低2):palette 与只用 core 的测试目标只挂
  core;resize/geometry/auto-enhance 挂 core+imgproc(dumpbin 实测集)。
  验收:Release 链接**零 LNK4199**(对未 import 的 DLL 指定 /DELAYLOAD
  即警告,精确集从机制上消除)。
- **延迟解析可达性**:延迟触发用默认 LoadLibrary 搜索序,exe 目录(DLL
  所在)在序内;主程序与测试 exe 输出目录同为 DLL 唯一运行来源(T6.5
  已收敛 PATH 注入),全仓无 SetDefaultDllDirectories/SetDllDirectory
  收紧(grep 实测)——成立。
- 已知边界:①数据导入(`__declspec(dllimport)` 数据符号)不可 delay-load
  ——链接期 LNK1194 当场暴露,若某插件命中则该插件豁免并记录(cv:: API
  为函数面,社区经验可行,以链接实测定案);②延迟加载失败由 SEH 异常
  报告而非加载期失败——本片场景 DLL 恒随包分发,且 ctest 全链回归覆盖;
  ③PluginManager shutdown 卸插件后 opencv 模块留驻进程——无害(进程退出
  释放),不做 /DELAY:UNLOAD。
- 备选 A:manifest `lazy` 生效化——机制改造大、收益重叠,非目标(§1)。
- 备选 B:换实现——见 §2.4。

### 2.4 「换实现 −77MB」取舍(明示,不实施)

| 维度 | delay-load(本片) | 换实现(独立立项) |
|---|---|---|
| 分发体积 | 0(DLL 仍随包) | −77MB(OpenCV 全退场) |
| 冷启动/内存 | 不用编辑则零加载(≈全额收益) | 同等 |
| 工作量 | S(链接选项+测试) | XL(4 引擎重写+golden 重做) |
| 风险 | 链接期可证 | Lanczos4/CLAHE/K-Means 质量对齐、A1 CV_16UC4 деep 路径语义 |

结论:先 delay-load 落袋运行时收益;换实现待独立设计片论证质量对齐方案
(geometry 的 QTransform 双线性 vs cv::warpAffine Lanczos、CLAHE 自研等)
后另行过门。两者不冲突,换实现落地时 delay-load 配置随 OpenCV 退场一并删。

### 2.5 janus 库 IPO/LTO(片3)

**方案(推荐)**:顶层 `option(JANUS_ENABLE_LTO "janus 自有二进制 Release
IPO/LTO" ON)` + `check_ipo_supported`;`janus_add_module`/`janus_add_plugin`
两个 helper 内对目标设 `INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE`
(app exe 在 app/CMakeLists 单独设)。作用面 = 4 模块 + 20 插件 + exe。

- 测试目标不开(LTCG 链接时间 × 170+ 目标不值;测试与产品二进制的代码
  生成差异不影响语义回归——测试链接的是产品 DLL 的导出面)。
  注:6 个「编插件源」的测试目标(tResizeEngine 等)编译的是源文件副本,
  不受产品插件开 LTO 影响,语义等价性由 ctest 全量回归锁。
- MSVC 语义:/GL(编译)+ /LTCG(链接);与既有 /MP、AUTOMOC、
  WINDOWS_EXPORT_ALL_SYMBOLS OFF(显式导出宏)无冲突;LTCG 自动禁增量
  链接(CMake 处理)。
- 开关兜底:LTO 引发 ICE/行为异动时 `-DJANUS_ENABLE_LTO=OFF` 一键回退
  (排查通道,风险表 §6)。
- 收益诚实预估:自有面仅 ~5.5MB,体积收益数百 KB 量级;主要收益是引擎
  像素循环/core 热路径的跨 TU 内联机会与「该有的工程配置补齐」。不设
  性能验收门槛(无基准回归即可),体积前后对照记录进实施终态。
- 备选:全局 `CMAKE_INTERPROCEDURAL_OPTIMIZATION=ON`——连 170+ 测试
  目标一起 LTCG,全量构建时间显著上升,收益为零,淘汰。

## 3. 关键接口/边界

纯构建系统手术,**零 ABI/源码语义变更**:

- `cmake/JanusThirdParty.cmake`:JANUS_OPENCV_LIBS 收缩;
  `janus_delayload_opencv()` 新增;LibRaw 段双 zlib 定案注释。
- `cmake/JanusHelpers.cmake`:两 helper 挂 IPO 属性(读顶层开关)。
- `app/CMakeLists.txt`:windeployqt flag;exe IPO。
- 4 插件 + 6 测试 CMakeLists:`janus_delayload_opencv(<t>)` 一行。
- `tests/`:新增 tOpenCvDelayLoad(见 §5)。
- 顶层 `CMakeLists.txt`:JANUS_ENABLE_LTO 开关 + check_ipo_supported。

## 4. 分片计划

| 片 | 内容 | 独立验证 |
|---|---|---|
| T10.1 部署裁剪 | §2.1 dxc flag + §2.2 门控库收缩/zlib 定案 | 删净 dxc/dxil/imgcodecs/libpng16 → 重建**不回位**;dumpbin 断言 4 插件零 imgcodecs;真机冒烟;全量 ctest |
| T10.2 delay-load | §2.3 helper + 10 目标挂载 + tOpenCvDelayLoad | 新测试三断言;既有 6 引擎测试隐式回归延迟触发;真机冒烟(启动后模块表无 opencv → 触发缩放后有) |
| T10.3 LTO | §2.5 开关 + helper 挂点 | 全量重建 + 全量 ctest;体积前后对照记录 |

片序 1→2→3:3 的全量重建成本最高放最后,顺带做全链终验。

## 5. 测试计划

- **tOpenCvDelayLoad(新,片2)**:不链 OpenCV 的用例,**复刻生产加载面**
  (设计门中1:纯 `QLibrary::load` 测不到 factory/构造误触 cv::)——
  ①逐个按 PluginManager 真实序加载 4 插件 DLL(applicationDirPath 推导
  plugins/com.janus.*/;`setLoadHints(PreventUnloadHint|
  ResolveAllSymbolsHint)`,resolve `janus_plugin_abi/janus_plugin_create/
  janus_plugin_destroy`,调 `abi()` 与 `create()`/`destroy()`——与
  `PluginManager.cpp:256-293` 同构,initialize 需要完整 PluginContext
  不在本测覆盖面,边界记录在案),每步后断言 opencv 模块未加载——
  **`GetModuleHandleW` 不支持通配符**(二审高1,`opencv_core*.dll`
  字面查找恒 nullptr 是假阴性),模块名用 CMake 注入的精确 basename
  (与②同一来源),**core 与 imgproc 两个名字逐一断言 `==nullptr`**
  (核心:加载+创建不拖);②可达性:**core 与 imgproc 两个 DLL 逐一** `LoadLibraryW`
  成功后 FreeLibrary(设计门中2:防「删 imgproc 留 core」半分发态;
  DLL 名清单经 CMake `target_compile_definitions` 注入,与
  /DELAYLOAD 清单同源自 `JANUS_OPENCV_*_DLL` basename,防测试清单与
  链接清单漂移);③全部卸载还原。Debug 配置:插件本无 OpenCV import,
  断言①平凡成立(仍跑,锁「Debug 插件加载自足」),②QSKIP(Debug
  不拷 OpenCV DLL)。
- **延迟触发全链**:既有 tResizeEngine/tGeometryEngine/tAutoEnhanceEngine/
  tPaletteEngine/tCropRotateModel/tCropRotateDialog 挂 /DELAYLOAD 后,
  首次 cv:: 调用即真实穿越 delay-load 解析——零新增用例锁住触发路径。
- **构建产物验证动作**(片1/片3,非自动化用例,记录进实施终态):
  dumpbin /dependents 断言;删净重建回位/不回位;真机启动冒烟清单
  (主窗开图/浏览器/放映/打印预览/缩放对话框执行一次真缩放)。
- 全量门:每片 `cmake --build build/vs-x64-opencv --config Release` +
  `ctest -C Release`(Debug 抽验:片2 的 tOpenCvDelayLoad + 门控编译)。

## 6. 风险与安全

| 风险 | 级 | 缓解 |
|---|---|---|
| dxc 剔除后某隐蔽路径要 D3D12 shader 编译 | 低 | 真机冒烟清单(§5);露怯即回滚 flag(一行) |
| /DELAYLOAD 命中数据导入 LNK1194 | 低 | 链接期当场暴露;命中插件豁免并记录 |
| 延迟解析找不到 DLL(搜索序被收紧) | 低 | 全仓无 SetDefaultDllDirectories(grep 实测);tOpenCvDelayLoad ②断言可达性 |
| LTO 触发 MSVC ICE/行为异动 | 低 | JANUS_ENABLE_LTO=OFF 一键关;全量 ctest 回归 |
| 残留 DLL 掩盖裁剪失效(windeployqt 不删旧文件) | 中 | 验证一律「删净→重建→断言回位/不回位」(T6.5 先例) |
| 后人误删 zlib1.dll(「重复」表象) | 低 | LibRaw 段注释 + 本文档 §2.2 定案记录 |
| LNK4199(对未 import 的 DLL 指定 /DELAYLOAD) | 低 | 实施时按插件精确化 /DELAYLOAD 集,以链接零警告为准 |

安全面:无新增攻击面(不引入网络/路径/解析逻辑);delay-load 解析走
进程默认搜索序,DLL 植入风险与既有 import 无异(exe 目录优先)。
