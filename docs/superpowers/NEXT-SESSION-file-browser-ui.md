# 新会话提示词 — 文件浏览 UI（Plan ④ 续）

> 把下面「续点」与代码块贴进一个干净会话即可继续。

## 当前进度（2026-06-20 更新）—— 文件浏览特性全部完成并合入 master

已**全部合入 master**(全量 69/69 绿,均 TDD + 逐任务双审 + Codex 审核):
- Plan ①（令牌刷新）`docs/superpowers/plans/2026-06-19-token-refresh.md` ✅
- Plan ②（BrowseModel 数据引擎）`docs/superpowers/plans/2026-06-19-browse-model.md` ✅
- Plan ③（chrome 控件 BreadcrumbBar/FolderTreePanel/FileInfoPanel）`docs/superpowers/plans/2026-06-19-browse-chrome-widgets.md` ✅
- **Plan ④（视图与窗口）`docs/superpowers/plans/2026-06-19-browse-window.md` ✅**（2026-06-20 合入,master `d5d9105`,特性分支 `feat/file-browser-window` 已删除）
  - Task 1 `ThumbnailGridView` 虚拟化布局/滚动范围、Task 2 绘制可视单元 + 缩略图(共享 ThumbnailLoader、仅可视请求)、Task 3 选择/激活命中测试、Task 4 `BrowseDetailsView`、Task 5 `FileBrowserWindow` 组装、Task 6 main.cpp 接线 + 看图「浏览…」+ E2E、Task 7 全量回归 + Codex 审核 — 全部 ✅。
  - 落地件:`ui/src/{BrowseModel,BreadcrumbBar,FolderTreePanel,FileInfoPanel,ThumbnailGridView,BrowseDetailsView}.{h,cpp}`、`ui/include/janus/ui/FileBrowserWindow.h` + `ui/src/FileBrowserWindow.cpp`(导出窗口)、`ui/src/ThumbnailLoader.h`(异步缩略图)。新增测试套件:ThumbnailGridView / BrowseDetailsView / FileBrowserWindowE2E。
  - Codex 收尾审核修复(均经 TDD 红→绿):①文件夹激活进入目录而非交看图窗;②「在看图中打开」/快捷看图遵从文件夹导航;③详情视图键盘选中(currentChanged)同步焦点;④详情视图 model reset 时清焦点去重态。另拒绝 1 个 Codex 编码误报(中文注释"吞代码"的 cannot-compile P1,以全量构建+ctest 为证)。

**无续点 —— 文件浏览特性(Plans ①②③④)已完整交付。** 后续若扩展(spec 中的 deferred:评分/标签/收藏夹树/磁盘用量/视频/拖放/Wildcard·Regex 搜索/自绘窗口控件/网格方向键导航等),另起新 plan。

---

> 以下为原始完整提示词(背景/约定仍适用)。地基(令牌刷新 + BrowseModel)已合入 master。

```text
继续 JanusPic 的「文件浏览」功能(browse.html 的 Qt 落地)。地基已完成并合入 master,本会话负责写并执行 Plan ③、Plan ④,把 FileBrowserWindow 做出来。全程用简体中文回复(代码/标识符/路径/命令保持英文)。

## 背景与现状(已在 master)
- JanusPic = C++20 / Qt 6.10 Widgets,微内核 + 插件;看图主窗口是 ui/src/MainWindow。
- 已完成并合入:主题引擎(ThemeService/QSS/tokenColor)、令牌已刷新为新设计系统、BrowseModel 数据引擎。全量 ctest 63/63 绿。
- 设计来源:design_januspic_integration/browse.html(+ assets/ uploads/),浏览器打开即视觉基准(仅视觉参考,不做 QWebEngine 运行时集成)。

## 先读这些(按序)
1. 设计 spec(权威,含两轮 Codex 评审收口的「设计修订」F1–F12 与「复审补遗」):
   docs/superpowers/specs/2026-06-19-file-browser-design.md
2. 已执行的两份计划(范式参考):
   docs/superpowers/plans/2026-06-19-token-refresh.md
   docs/superpowers/plans/2026-06-19-browse-model.md
3. 已落地的数据引擎(FileBrowserWindow 要消费它,勿改其行为):
   ui/src/BrowseModel.h / ui/src/BrowseModel.cpp
4. 可复用件:ui/src/ThumbnailLoader.h(异步缩略图 request(path,edge)→ready(path,QImage)+clearPending)、
   core/include/janus/core/ImageMetadata.h(readImageMetadata→EXIF)、
   core/include/janus/core/IDirectoryNavigator.h、core/include/janus/core/IImageSource.h、
   ui/include/janus/ui/MainWindow.h、ui/src/MainWindow.cpp(buildMenus/wireBusSubscriptions 范式)。

## BrowseModel 公共 API(消费方要点)
QObject;enum State{Loading,Ready,Empty,Error}、Kind{Folder,Image,Raw,Gif}、GroupMode{Date,Name}、SortMode{Name,Date,Size,Type};
struct Entry{path,name,isFolder,kind,ext,pixelSize,bytes,mtime,childCount};
setDirectory(dir 异步扫描)/setGroupMode/setSort(mode,desc)/setSearch(text);
state()/currentDir()/groupCount()/groupTitle(g)/itemCount(g)/entryAt(g,row)/totalImages()/totalFolders()/totalBytes();
signals stateChanged(State,QString detail) 与 reset()。构造:BrowseModel(IImageSourceRegistry*, parent)。

## 本会话要做(剩余两份计划)
- Plan ③ chrome 控件(各自可独立单测):
  BreadcrumbBar(路径段→navigate 信号)、FolderTreePanel(快速访问 QStandardPaths + QFileSystemModel 目录树→navigate)、FileInfoPanel(预览 + 文件区 + 相机/EXIF 区 readImageMetadata + 操作按钮,可开关)。
- Plan ④ 视图与窗口:
  ThumbnailGridView(虚拟化自绘:分组标题 + 文件夹/图片单元 + 收藏星[预留]+RAW/GIF 角标 + 名称/尺寸·大小 + 悬停勾选 + 选中描边;复用单个 ThumbnailLoader;仅可视区请求 + generation/路径校验丢弃过期回包)、
  BrowseDetailsView(QTreeView 列:名称/类型/日期/大小/尺寸,与网格共享选择)、
  FileBrowserWindow(JANUS_UI_API QMainWindow:菜单栏=文件/查看/帮助 + quick-bar 看图/主题、浏览工具栏、三栏 QSplitter、QStatusBar;补充 QSS 取色经 tokenColor 并订阅 theme.changed[QPointer+QueuedConnection,析构 unsubscribe])、
  main.cpp 接线(双窗均由 main 持有,setQuitOnLastWindowClosed(false),关浏览窗=隐藏;openImageRequested(path)→唤起看图窗打开)、MainWindow 加「浏览…」动作、E2E(临时夹具目录:网格填充/选择更新信息+状态栏/双击发 openImageRequested)。

## 必须遵守的 spec 决策(已收口,勿重开)
- 独立 FileBrowserWindow(非 MainWindow 模式、非插件);v1 忠实核心,deferred:评分/标签/收藏夹树/磁盘用量/视频/拖放/Wildcard·Regex 搜索/自绘窗口控件。
- 大目录异步扫描(BrowseModel 已做)、网格必须虚拟化、空/加载/错误态占位、文件夹优先、文件名数字感知排序(BrowseModel 已做)。
- 浏览窗不作插件宿主;打开/编辑先 raise+activate 看图窗再交其处理;插件仍以 MainWindow 为父。

## 工作方式
1. 用 superpowers:writing-plans 写 Plan ③、Plan ④(no-placeholder、完整代码、bite-sized TDD、保存到 docs/superpowers/plans/YYYY-MM-DD-*.md)。
2. 用 superpowers:subagent-driven-development 执行(每任务:实现者→规格合规审查→代码质量审查→修复并复审→下一个;末了全局复审)。
3. 收尾用 superpowers:finishing-a-development-branch。
4. 可配合 codex 审 spec/计划(见记忆 codex-review-loop,注意编码误报模式)。

## 构建/测试基线与约定
- 构建:cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tXxx]
- 测试:ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R Regex] --output-on-failure(新 add_test 会触发自动重配)
- 新建特性分支用就地分支(git checkout -b feat/file-browser-ui),不要用 worktree(build/vs-x64-opencv 绑定主工作树)。
- ui/src 内部类单测=把 .cpp 编入测试 exe 并链 janus-core;导出类链 janus-ui;离屏 QPA;异步用 QTRY_*;缩略图测试需图像源 DLL 在 PATH(参考 tests/CMakeLists.txt 里 tBrowseModel/tImageView* 的 env 写法)。
- 提交信息中文,feat:/fix:/test:/docs: 前缀。
- 相关记忆:janus-build-verify、janus-ui-test-constraints、codex-review-loop、respond-in-chinese。
```
