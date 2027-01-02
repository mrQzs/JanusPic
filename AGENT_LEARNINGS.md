# AGENT_LEARNINGS

每次犯错后追加一条:错误 / 应避免的模式 / 更优解法。开始新任务前先读本文件。

## 2026-10-22 · 新品牌界面(设计系统、金属栏、关于页、图标)

### 1. 改了品牌位置却没换成真 Logo
- **错误**:第一阶段只改了欢迎页自绘双色圆的颜色,没换成 `Logo/Logo.png`;简报早已写明欢迎页、托盘、双页封面都要换新 Logo。用户:「为啥不用我们的logo???」
- **避免**:碰到品牌元素只改表面属性(颜色、尺寸),不查它在简报 / 设计稿里的要求。
- **更优**:动任何品牌位置前先 grep 简报 §Logo 和对应画板;品牌标志一律用位图资源(`BrandLogo` / `BrandBadge::composeBadge`),禁止 QPainter 自绘仿制。

### 2. 英文翻译里留了中文
- **错误**:`双鉴` 的英文译文写成了 `双鉴`,`scripts/verify-translations.ps1` 会失败;ctest 不跑它,只有 CI 跑,本地全绿也没发现。
- **避免**:改了 `.ts` 只跑 ctest 就当通过。
- **更优**:每次改 `translations/*.ts` 后用 pwsh(不是 PS 5.1)跑 `scripts/verify-translations.ps1`。

### 3. 窗口显示后才排队改几何,冲掉了画布视口
- **错误**:窗控高度跟随菜单项用了 `Qt::QueuedConnection`,在首次显示后又改一次菜单栏高度 → 画布视口重算,覆盖了文档的 viewport hint,`MainWindowEnsureFull` 6 次挂 4 次。
- **避免**:用排队调用「等对方先算完」来同步布局尺寸;只跑一次测试就认定稳定。
- **更优**:按 Qt 源码同法现算(不读对方缓存),在 FontChange / StyleChange(含首次 QSS polish)里同步更新,使尺寸在首次显示前就定好;改到主窗口几何的改动,把时序敏感的测试连跑 6–8 次。

### 4. 无 Q_OBJECT 的 QWidget 子类被全局 QSS 铺底
- **错误**:`BrandLogo`、品牌面板里的标语容器没有 Q_OBJECT,QStyleSheetStyle 把它当普通 QWidget 设 `WA_StyledBackground`,在渐变底上露出方块。
- **避免**:自绘 / 透明容器默认会透明。
- **更优**:这类控件显式 `setStyleSheet("background: transparent;")`(或带 objectName 的选择器);新界面在绿白、红黑两套主题都截图看一遍。

### 5. 换了容器底色,没查子控件的原生绘制
- **错误**:工具栏底从白改成 chrome 灰后,「日常看图」「更多」下拉键仍走原生绘制,露出白框、箭头压住末字。
- **避免**:只看自己改的控件,不看同一容器里没被 QSS 接管的兄弟控件。
- **更优**:改容器底色后逐个检查子控件是否都有 QSS 规则;下拉键要给 `::menu-indicator` 定位和右侧留白,并做像素回归。

### 6. QToolBar 命名前就缓存了边距
- **错误**:`QToolBarLayout` 在构造时(还没 objectName)取边距,`QToolBar#quickBar` 的 padding / spacing 要等换主题才生效,工具栏高度 37 ↔ 49 跳变。
- **更优**:给 QToolBar 设 objectName 后 `ensurePolished()` 再补发一次 `QEvent::StyleChange`;Qt 把工具栏 padding-left 当四边统一边距(`PM_ToolBarFrameWidth`)。

### 7. 定宽控件放进竖排布局没写对齐
- **错误**:欢迎页拖放卡片定宽 460,`addWidget` 未给 `Qt::AlignHCenter`,最近行比它宽时贴左。
- **更优**:定宽 / 定高控件进 box layout 一律显式给对齐标志,并用「旁边有更宽子项」的场景测居中。

### 8. 含反斜杠的替换写进 Python 脚本
- **错误**:用 Python 字符串做含 `\\` 的源码替换,转义层层叠加,断言失败白跑一轮。
- **更优**:含反斜杠 / 引号的精确替换直接用 Edit 工具。

### 9. 界面文案规则(AGENTS.md 第 6、7 条)
- 新界面不加可有可无的次要标签和说明文字,让布局说明问题;删可见标签时保留 `accessibleName` / `accessibleDescription` / tooltip,读屏仍可用。

## 2026-10-22 · B2 使用模式(切片 A)

### 10. 菜单行加了图标,当前项就看不出来了
- **错误**:模式菜单每行带模式图标后,QSS 下 Qt 不再为勾选项画 ✓,当前模式与其它模式外观一样。
- **避免**:给可勾选菜单项加图标而不截图核对勾选态。
- **更优**:可勾选且带图标的菜单行另给当前态标识(如 `QMenu#x::item:checked { color: accent-ink; font-weight: 600; }`);新菜单一律截图看一眼。

### 11. 新建工具栏排版前就按宽度收放
- **错误**:按宽度把专属工具收进「更多」的逻辑在工具栏刚建好时就跑了,那时宽度还是默认值,先全收、下一次 Resize 才放回。
- **更优**:几何相关的收放在 `testAttribute(Qt::WA_Resized)` 为真(主窗口排版已给出几何)之后再做,首次定宽的 Resize 会自然触发。

### 12. 工具栏按钮禁用态被 ID 选择器盖住
- **错误**:`#quickBar QToolButton { color }` 的 ID 选择器优先级高于通用的 `[janusQuickBtn]:disabled`,禁用的工具文字和可用的一样深。
- **更优**:容器级(带 ID)的颜色规则旁边同时写 `:disabled` 版本;禁用态在截图里要能一眼看出。

## 2026-10-22 · B2-11 删除确认

### 13. 构建失败后照样读 ctest 结果
- **错误**:janus-ui 编译失败(删掉了仍在用的 include),同一条命令里的 ctest 跑的是旧二进制,5 个用例「通过」,差点当成验证通过。
- **更优**:构建与测试分两步;先确认构建退出码为 0、没有 `error C` / `error LNK`,再看测试结果。

### 14. 原生勾选框在红黑底上几乎看不见
- **错误**:确认框里的普通 QCheckBox 走原生指示器,深色调色板下方框与底色融在一起。
- **更优**:新对话框里的勾选框用已有的主题化样式(`janusDockCheck` 属性),两套主题都截图核对。

## 2026-10-22 · B2 切片 B(阅读与评分工具)

### 15. 断言读了没写过的配置键,空过
- **错误**:`cfg.get("dualPage/coverAlone").toBool() == false` 在键根本没写入时也成立(空 QVariant 转 false),掩盖了「封面单页」开关没生效的 bug。
- **更优**:断言配置值时给与期望相反的缺省值(`get(key, true)` 再比 false),或先断言 `contains(key)`。

### 16. 先刷新再读用户刚翻转的勾选态
- **错误**:可勾选代理被点后 Qt 已翻转它,`triggerModeTool` 先 `refreshModeTools()` 把代理拨回目标旧值,再比较就永远相等,开关失效。
- **更优**:在任何会同步状态的调用之前,先把用户请求的新状态记下来,再据此驱动目标。

## 2026-10-22 · B2-11 文件操作(重命名 / 复制移动 / 同名冲突)

### 17. 容器上不带选择器的样式表连带盖掉了子控件
- **错误**:复制 / 移动分段的容器写了 `setStyleSheet("background: transparent;")`,不带选择器的声明对容器和所有子控件都生效,把全局 `QPushButton[janusSegment]:checked` 的强调底色盖成透明,选中段看不出来。
- **避免**:给有子控件的容器写裸声明;以为「只对自己生效」。
- **更优**:容器一律带选择器(`QWidget#name { … }`);只有叶子控件(标签、自绘控件)才可写裸声明。截图里核对每个有状态的子控件。

### 18. 脚本插入锚点不唯一,代码插进了类声明
- **错误**:Python 脚本用 `s.find('// 片F4:')` 找插入点,第一处是类声明里的槽注释(前面有缩进),整段测试函数被插进了 `private slots:` 中间。
- **更优**:插入锚点同替换一样先断言 `count == 1`,或带上行首 / 换行一起匹配;插完立即看一眼插入处上下文。

### 19. 长脚本塞进 Git Bash heredoc、手跑测试猜 Qt 路径
- **错误**:又一次把百行 Python 用 `<<'EOF'` 内联进 Bash 命令,报 `unexpected EOF`,白跑一轮;手动运行测试 exe 时 PATH 写了猜的 `D:\Qt\…`,进程 `0xC0000409` 崩溃,看不到任何输出。
- **更优**:长脚本先用 Write 写进 scratchpad 再执行;手动跑测试前从 `build/vs-x64/CMakeCache.txt` 读 `JANUS_QT_ROOT`(当前 `C:/Qt/6.10.1/msvc2022_64`),同时设 `QT_PLUGIN_PATH`、`QT_QPA_PLATFORM=offscreen`,或直接 `ctest -R <名> -V`。

## 2026-10-22 · B2-04 菜单栏 / B2-05 查找文件名栏

### 20. 把目录扫描当成同步完成
- **错误**:查找栏用例在 `setCurrent` + `open` 之后立刻输入查找词,断言计数「2 / 3」,实得「无匹配」——目录 seed 是后台扫描,列表还没到齐;产品里同样的时序(大文件夹刚打开就 Ctrl+F)会让计数一直停在「无匹配」,直到再敲一个字。
- **避免**:用例或界面逻辑假设导航列表在 `setCurrent` 返回时就绪;只在输入变化时刷新派生读数。
- **更优**:依赖文件列表的读数(查找计数、N/M)在扫描完成事件和目录变化刷新后都要重算;用例用 `QTRY_*` 等最终状态,不写固定等待。

## 2026-10-22 · B2-06 / B2-07 自定义工具栏与工具组

### 21. findChild 找到了还没销毁的旧对话框
- **错误**:用例保存第一个编辑器后马上切模式再打开,`findChild<QDialog*>` 返回的是已 `deleteLater` 但还没销毁的旧对话框,标题断言对着旧窗口失败。
- **避免**:同名对象可能前后各有一个时,直接拿 `findChild` 的第一个结果当「刚打开的那个」。
- **更优**:重开前先 `QTRY_VERIFY(!findChild…)` 等旧的销毁,或按 `isVisible()` / 实例地址筛;对话框的 `finished` 处理里 `deleteLater` 的都按「下一轮事件循环才消失」对待。

## 2026-10-23 · B2-08 全屏

### 22. 新加的界面测试没进 offscreen 环境清单
- **错误**:新建 `tMainWindowFullScreen` 只写了 `add_test`,没加进 `set_tests_properties(... QT_QPA_PLATFORM=set:offscreen ...)` 那张清单;直接跑 exe 时我手动设了 offscreen 所以通过,ctest 下却在真桌面上开了全屏窗口并失败。
- **避免**:新测试只用手动设好环境的命令行验证,不过一遍 ctest。
- **更优**:新增 GUI 测试同时加进 tests/CMakeLists.txt 末尾的环境清单(或给它自己的 `ENVIRONMENT_MODIFICATION`),并用 `ctest -R ^名字$` 跑一次确认。

### 23. 位置动画的终点在几何到位前就算好了
- **错误**(旧代码,本轮截图发现):进全屏时 `QPropertyAnimation(pos)` 的终点取自进全屏前的视口尺寸;全屏几何晚到触发的 relayout 被动画逐帧盖回,控制条停在屏幕中间。原有测试只断言 `isVisible()`,没发现。
- **更优**:动画驱动一个「进度 / 位移」量,由摆放函数按当前父尺寸现算位置;浮层测试要断言落定几何(居中、离底距离),不只断言可见。

### 24. 计时器驱动的界面测试:短超时抢跑、原地移动不出事件
- **错误**:为提速把无操作超时设成 150ms,唤回后等淡入落定的间隙里计时器又到点把条收了,断言落定位置失败;第二轮截图把指针移到和上一轮相同的点,Qt 丢弃零位移移动,唤回没触发。
- **更优**:要看落定状态的那一段先把超时调长;需要指针事件时先移到别处再移到目标点。

### 25. 往用户正在用的桌面里注入按键
- **错误**:为了在真屏上核对全屏,用 SendKeys 给运行中的 JanusPic 发 F11;两次按键之间用户切到了别的窗口(远程桌面),第二个 F11 落进了用户的应用,JanusPic 停在全屏没退出来。
- **避免**:在用户的真实桌面上做输入注入(SendKeys / SendInput),默认前台窗口不会变。
- **更优**:真屏核对只做只读截取(DPI 感知的 CopyFromScreen / PrintWindow);需要操作时让用户自己按,或在离屏 / 独立测试窗口里驱动。截屏脚本先 `SetProcessDpiAwarenessContext(-4)`,否则 150% 缩放下只截到左上角。

## 2026-10-23 · B2-10 切换提示 / B2-12 贴靠布局

### 26. 样式表字面量撑破 MSVC 上限
- **错误**:往 `ThemeStyleSheet.cpp` 的第二段 `QStringLiteral(R"(...)")` 里加了几条规则,janus-core 编译报 `C2026 字符串太大`。
- **更优**:MSVC 单个字符串字面量约 16K 字符;样式表按主题段拆成多个 `qss += QStringLiteral(R"(...)")`,新增一段规则时顺手看一眼所在字面量的长度。

## 2026-10-23 · M1 画布与状态(B3-09 / B3-14 / B3-15)

### 27. 只在 ui/src 里的新类,两类测试目标会各断一次
- **错误**:新建 `ProgressDialog` 供 FileBrowserWindow 用,只加进了 janus-ui;`tFileBrowserWindowE2E` 直接编译 `FileBrowserWindow.cpp`(不链 janus-ui),链接报 LNK2019。测试里写 `findChild<janus::ui::ProgressDialog*>`,而链 janus-ui DLL 的测试拿不到未导出类的 `staticMetaObject`。
- **更优**:新增 ui/src 类前先 `grep` tests/CMakeLists.txt 里哪些目标直接列了调用方的 .cpp,同步加进源列表;测试按 Qt 导出的基类 + objectName 查(`findChild<QDialog*>("…")`),不点名未导出的类。

### 28. 改成员的静态类型前先看声明
- **错误**:给缩略图委托加了 `setColors()`,但 `m_thumbDelegate` 声明为 `QStyledItemDelegate*`,编译报 C2039;改测试时删了一个局部变量,后面还有一处引用,又断一次。
- **更优**:给已有成员调新方法前先 grep 它的声明类型;删变量前 grep 同函数里的全部引用。两次断都是一次 grep 能省的整轮构建。

## 2026-10-23 · M2 截图与办公(B4-01..08)

### 29. 第二个同类部件改 objectName,掉样式又抢了 findChild
- **错误**:给截图反馈新建第二个 CanvasToast 时顺手 `setObjectName("captureToast")`,全局 QSS 按 `#canvasToast` 上色,改名就成了无样式白框(M1 已犯过一次同样的改名);改回同名后又发现它建在模式提示之前,测试 `findChild<QFrame*>("canvasToast")` 会先拿到它。
- **避免**:复用带 objectName 选择器样式的部件时改名;同名部件先建的会被 findChild 先找到。
- **更优**:复用部件保留 objectName,区分用动态属性(`setProperty("captureToast", true)`);新加的同名实例建在已有实例之后,或测试按属性 / 父对象筛选。

### 30. 直接编译插件源码的测试目标也要跟着加链接
- **错误**:OCR 对话框用了核心令牌和图标库,`tOcrDialog` 直接编译 `OcrDialog.cpp` 却只链 janus-base,报 C1083 找不到头文件——与第 27 条同一类,换了个目录又犯一次。
- **更优**:在 ui/src 或 plugins/*/src 里加任何新依赖(头文件、库、新 .cpp)前,先 `grep -n "<改动的文件名>.cpp" tests/CMakeLists.txt`,把直接编译它的测试目标的 include / link / 源列表一起补上。

## 2026-10-23 · M3 整理与选片(B5-01..11)

### 31. 测试目标会抄另一个目标的源列表
- **错误**:给 `tCompareWindow` 补了品牌对话框 / 图标库源和编译选项后,`tQtPaintProbeTest` 仍然断——它用 `get_target_property(... tCompareWindow SOURCES)` 抄源列表,却自己写 include 目录与链接。只 grep 了 `CompareWindow.cpp` 出现的位置,没看到间接引用。
- **更优**:改一个测试目标的源列表时,再 `grep -n "<目标名>" tests/CMakeLists.txt`,找出 `get_target_property` / `foreach` 里引用它的目标,把编译定义、include、链接一起同步。

### 32. 这里的 `cat -A` 不显示 `
`
- **错误**:用 `cat -A` 看到行尾只有 `$` 就判断文件是 LF,其实工作区是 CRLF(git 检出时转换);据此写的替换锚点没对上。
- **更优**:判断换行一律用字节计数(`python -c "s=open(p,'rb').read(); print(s.count(b'
'))"`);脚本替换前先确认锚点在文件里恰好出现一次,别手写猜测的空行。

## 2026-10-23 · M4 编辑(B6-01..10)

### 33. 第 19 条又犯:百行脚本仍塞进 heredoc
- **错误**:改调整尺寸对话框的替换脚本仍用 `<<'PYEOF'` 内联,Bash 报 `unexpected EOF while looking for matching`,这一轮白跑。
- **更优**:超过二三十行的脚本一律先 Write 成 scratchpad 文件(构造函数这种大段正文也单独成文件,脚本里 `open().read()` 拼进去),再执行。

### 34. 第 29 条又犯:给套件部件改 objectName,掉了按名字写的样式
- **错误**:编辑套件的分段控件样式写成 `QFrame#editSeg`,边框、调色板两处调用方又 `setObjectName("frFill" / "palK")`,控件会变回裸框。
- **更优**:共享部件的样式一律按动态属性选(`QFrame[janusEditSeg="true"]`),objectName 留给调用方当测试名;新写共享部件时先想「调用方会不会改名」。

### 35. 替换锚点是另一行的子串
- **错误**:把 4 空格缩进的 `for (const auto& tool : kQuickEditTools) {` 批量替换时,它也是 8 空格那行的子串,计数断言多算了一处,后面单独替换 8 空格行时报找不到。
- **更优**:批量替换前用整行(含行首缩进与换行)做锚点,或用正则 `^    for` 加 `re.M`;断言计数时把子串命中也算进去。

### 36. 只前置声明的类型上调方法
- **错误**:调色板插件里 `m_ctx->document()->currentPath()`,`IDocumentSession` 只经 `ICoreContext.h` 前置声明,编译报 C2027。
- **更优**:通过指针调用某个类型的方法前,确认文件 include 了该类型的完整头,不能只靠别的头里的前置声明。

## 2026-10-23 · B7 AI 修图(B7-01..05)

### 37. 凭目录名猜构建目标
- **错误**:按目录 `plugins/matting` 猜目标叫 `matting`,`cmake --build --target matting` 报 MSB1009 项目文件不存在;实际目标是 `ai-matting`。
- **更优**:单独构建插件前先看 `plugins/<目录>/CMakeLists.txt` 里 `janus_add_plugin(<目标名>` 的名字。

### 38. 重建标签后测试手里的指针悬空
- **错误**:模型准备块 `setFacts()` 每次都删掉重建读数标签,抠图测试在纯色模式时就按名字取 `matModelDescription`(那时还没建),之后切模式又重建——要么取不到,要么拿着已删除的指针。
- **更优**:会被测试或调用方按名字 / 指针持有的子控件,结构不变时原地改字;起名放在构造期一次完成。

## 2026-10-23 · B8 阅读(B8-01..05)

### 39. 第 36 条又犯:测试里用只被前置声明的 Qt 类
- **错误**:阅读器测试 `findChild<QFrame*>(...)->isHidden()`,`QFrame` 只经 DualPageWindow.h 前置声明,全量构建报 C2027。
- **更优**:测试里每个要调成员的 Qt 部件类型(QFrame / QPushButton / QLabel…)都在测试文件里显式 include;被测头文件为了编译快只做前置声明,别指望它带进来。

### 40. 在 `public slots:` 段里声明枚举
- **错误**:给 ImageView 加长图接口时把 `enum class FitKind` 与几个查询函数插在 `fitToWindow()` 旁边,那里是 `public slots:` 段,AutoMoc 报 `Not a signal or slot declaration`。
- **更优**:往 Q_OBJECT 类加声明前先看所在访问段;枚举、结构体与非槽成员放在普通 `public:` 段,槽段只放槽函数。

### 41. 测试样例没满足自己写的判定规则
- **错误**:长图判定写的是「高 ≥ 3 倍宽」,测试却用 2000×4000 当「宽于视口的长图」,它根本不是长图,第 10 轮跑测试必挂(复核时才发现)。
- **更优**:写边界测试时把样例尺寸代回判定式算一遍;每个样例旁注明它满足 / 不满足哪一条。

## 2026-10-23 · B9 批量与输出(B9-01..09)

### 42. 第 36 / 39 条第三次:用了套件头里只前置声明的类,测试也没把新符号引进来
- **错误**:PDF 对话框调 `StagePill::prevButton()->setEnabled()`,`QToolButton` 只经 EditToolKit.h 前置声明,C2027;同一轮给 PdfBuilder 加了 `pageGeometry`,测试文件靠逐个 `using` 引名字,没补就 C2065。
- **更优**:调用套件返回的任何 Qt 部件指针的成员前,在本文件 include 该类;往被测命名空间加新函数 / 类型时,同步 grep 测试顶部的 `using janus::…` 清单一起补。

### 43. 新成员名和类里已有成员撞名
- **错误**:批处理效果预览新加读数标签 `QLabel* m_previewMeta`,类里早有 `ImageMetadata m_previewMeta`(EXIF 缓存),C2040。
- **更优**:往大类里加成员前先 grep 名字;同一概念的界面件与数据分开命名(`…Info` 标签 / `…Meta` 数据)。

### 44. 第 37 条又犯:凭印象写类型名
- **错误**:订阅句柄写成 `janus::plugin::SubscriptionId`,实际是嵌套类型 `IEventBus::SubscriptionId`,编译报错。
- **更优**:用接口里的类型 / 函数前先打开它的头文件看一眼声明,别按「应该叫这个」写。

### 45. 第 39 / 42 条第四次:头文件里加新类型的成员,没先看前置声明表
- **错误**:设置窗头文件加 `QFrame* m_jumpBox`、`SettingsGroup* m_commonKeysGroup`,两处都没有前置声明,C2143 连带一屏「未声明」;后来又把 cpp 里的 `m_updateCard` 改成 `QWidget` 外壳,头里还是 `QFrame*`,C2440。
- **更优**:往头文件加成员时,同一步核对文件顶部的 `class Qxxx;` 与命名空间里的前置声明;改了成员在 cpp 里的实际类型,同一次编辑改头文件声明。

### 46. 绕过 edit_lib 直接 `str.replace`,CRLF 文件里静默没替换
- **错误**:给 SettingsDialog.h 补前置声明用了裸 `s.replace('…;\n', …)`,文件是 CRLF,一个字没换也不报错,编译照旧失败,白跑一轮。
- **更优**:改文件一律走 edit_lib 的 `F.rep`(断言命中次数 + 自动适配换行);临时脚本也不例外。

### 47. 经 Bash 命令行传含反斜杠的代码,双反斜杠被吃掉
- **错误**:在 Bash heredoc 里用 Python 写 C++ 正则 `"\\(&.\\)"`,落盘只剩单反斜杠(这一条本身第一次写进来时也被吃掉了),MSVC 报 C4129 未知转义,正则变成捕获组,去助记符失效。
- **更优**:含反斜杠的代码(正则、路径、转义)只用 Write / Edit 写;C++ 正则优先用原始字面量 `R"(…)"`;编译日志里的 C4129 当错误看。

### 48. 对整数用 `qRound`,MSVC 报重载歧义
- **错误**:B10 快捷键管理器、B11 插件中心与放映失败卡里写了 `qRound(fh * 23)`(`fh` 是 int),C2668 三次。
- **更优**:字高乘整数直接写 `fh * 23`;只有乘了小数(`fh * 0.8`)才包 `qRound`。

### 49. 中文字面量写成 `QStringLiteral` 过不了翻译校验
- **错误**:插件分组要认老清单里的中文分类名,写了 `QStringLiteral("编辑")` 做比较,`verify-translations.ps1` 判「未翻译的中文字面量」。
- **更优**:界面文字一律 `qtTrId`;只用于比较 / 关键词的中文写 `QString::fromUtf8(...)`(代码里既有做法)。

### 50. 第 47 条同一天又犯:heredoc 里写换行转义
- **错误**:修插件抽屉时在 Bash heredoc 的 Python 里写了 C++ 的换行转义,落盘变成字面换行,字符串常量断成两行(编译前 grep 才发现)。
- **更优**:改 C++ 源码只走「Write 写脚本文件 → python 跑」或 Edit;Bash heredoc 只留给不含反斜杠的小改。换行用 `QLatin1Char('\n')` 也要经 Write / Edit 写(这条第一次写进来时,反斜杠又被吃了一次)。

### 51. 多参数 `QString::arg` 模板删了占位符却没删参数,后面整体错位
- **错误**:B3-11 改状态页样式表时去掉了唯一的 `%4`,`.arg(…)` 里第 4 个参数还在。多参数 `arg` 按「剩下的最小编号」依次填,`%5` 以后全部错一位:标题字号变成颜色值、按钮和错误框拿错颜色,一直到第 10 轮全量测试才暴露。
- **更优**:改多参数模板时,先数清模板里还有哪些编号,参数个数与之一一对应;编号出现空洞就同步删参数(或改用命名替换)。运行日志里的「QString::arg: N argument(s) missing」当错误看。

### 52. 第 39 条又犯:测试里用 `QLabel` 没包含头
- **错误**:给使用模式测试加启动提示用例,`findChild<QLabel*>` 后调 `text()`,测试文件没有 `#include <QLabel>`,C2027。
- **更优**:往测试里加用例时,先看文件顶部的 include,用到的每个部件类型都要在场。

## 2026-10-24 · 第 11 轮 补漏(托盘 B11-03 / 右键 S16 / 插件管理 S17 / 安装向导 B1-05)

### 53. 第 47 / 50 条第三次:含反斜杠的脚本又走了 heredoc
- **错误**:用 Bash heredoc 生成一段 Python 修补脚本,里面的 `'\n'` 被吃成真换行,脚本语法错。
- **更优**:只要脚本里有反斜杠(`\n`、`\t`、Windows 路径、正则),一律用 Write 工具写文件再执行,没有例外;heredoc 只放不含反斜杠的几行命令。

### 54. 多文件修补脚本改到一半断了,前面的文件已经落盘
- **错误**:一个脚本依次改 6 个文件,每改完一个就 `save()`;第 6 个文件的锚点没对上(多算了一个空行),前 5 个已写盘,整段脚本没法原样重跑,只能拆出剩下的部分再跑。
- **更优**:多文件脚本先把所有文件的替换都做完(锚点断言全过),最后统一 `save()`;锚点从文件里用字节读出来再写,别凭 sed 显示的空行数猜。

### 55. 用控件自己的调色板判断深浅色,被透明 QSS 底改写
- **错误**:托盘面板用 `palette().color(QPalette::Window)` 判断主题;全局 QSS 给它设了 `background: transparent`,QSS 抛光后会把这个画刷写进控件调色板,Window 成了全透明,`lightness()` 为 0,绿白主题被当成红黑(顾问审核时拦下,离屏测试没有全局 QSS 测不出来)。
- **避免**:给透明 / 自绘控件(或它的父链)读 `palette()` 定主题。
- **更优**:主题深浅看应用调色板 `QGuiApplication::palette()`(ThemeService 设的),或直接问主题服务;只有 QSS 底色不透明的控件(QMenu、QTreeView 等)才能用自身调色板。

## 2026-10-29 · 第 12 轮 补欠项(任务进行中 / 立即重启 / 快捷键内联录制)

### 56. 半成品文本发进了编辑工具,落盘后才发现
- **错误**:写中文注释的编辑调用里,`// ` 后面只发出了乱码占位(换页符 + `f`),有一次 `newText` 还截在半句,把原有的 `protected:` 一行一起替换掉了;靠事后 `grep` / `git diff` 才发现并补回。
- **避免**:编辑内容没想完整就先发出调用;中文注释直接塞进 Edit 的 JSON。
- **更优**:多行或带中文注释的改动先用 Write 写成 Python 脚本(edit_lib `F.rep`,断言命中次数),再执行;每次编辑后 `git diff <文件>` 看一眼,确认没有控制字符、没吞掉相邻行。

### 57. Git Bash 的 `sed -i` 会把 CRLF 改成 LF
- **错误**:用 `sed -i` 改一行注释,整份 MainWindow.cpp / PluginHubWindow.h 的换行变成 LF(autocrlf 提交时会归一,所以 diff 看不出来,但工作区混了两种换行,后续按 CRLF 写的锚点会对不上)。
- **更优**:改文件只走 Edit 或 edit_lib 脚本(读写都 `newline=''`,按文件原有换行写回);不用 `sed -i`。

### 58. 以为状态栏空闲时 `currentMessage()` 为空
- **错误**:后台任务进度先写成「状态栏没在显示别的消息才 `showMessage`」;但 JanusStatusBar 的常驻信息行本身就是经 `showMessage` 显示的,打开图片后 `currentMessage()` 永远非空,进度根本不会出现(自查时发现,未提交)。
- **更优**:要在状态栏常驻显示的东西,加进 JanusStatusBar 的显示层级(临时消息 > 警告 > 任务进度 > 信息行,`setTaskLine`),不要绕过它直接 `showMessage`;改状态栏前先读 `persistentText()`。

## 2026-10-29 · 字体枚举改 GDI / 窗控圆钮

### 59. 第 56 条当天又犯:中文注释直接写进 Edit,又发出半截
- **错误**:给 main.cpp 加字体枚举的注释时,Edit 的 `newText` 在 `// ` 后只剩乱码占位,还把原有的 `QApplication app(argc, argv);` 一起替换掉了;靠 `git diff` 才发现,用脚本补回。
- **更优**:带中文注释的任何改动(哪怕一行)都先 Write 成 Python 脚本再执行,Edit 只用于不含中文的纯代码替换;改完必看 `git diff <文件>`。

### 60. 换了全局字体度量,折行标签被裁切
- **错误**:改用 GDI 字体枚举后,「找不到这个文件」页的说明文字只剩中间一条:QLabel 折行 + 以 `AlignHCenter` 加进竖排布局,布局按 sizeHint 给对齐项分高,QLabel 的 sizeHint 会试半宽折成两行、却只分到一行高。原先的字体度量恰好让它一行放得下,问题一直藏着(同文件的错误盒早就因同样原因改成显式定尺寸)。
- **更优**:改字体、字号、字体引擎这类全局度量后,实机截图看一遍带说明文字的页面;折行 QLabel 不要带对齐加进 box 布局,要么不加对齐让它吃满列宽,要么像 `relayoutErrorBox` 那样按 `boundingRect` 显式定尺寸。

### 61. 第 53 条又犯:修补脚本走 heredoc,`\r\n` 被吃成真换行
- **错误**:换窗控母版后改脚本说明,先因文件是 CRLF 锚点没对上(断言拦住,后面的删目录没执行);接着用 Bash heredoc 写 Python 去补换行处理,`'\r\n'` 落盘成了真换行,脚本直接坏掉。
- **更优**:改文件的 Python 一律先 Write 成文件;脚本里统一「读入后把 CRLF 换成 LF 处理,写回时按原换行还原」,不要再在 heredoc 里写任何反斜杠。不可逆的操作(删目录)放在修改与校验都成功之后,用 `&&` 串起来。

## 2026-10-29 · 主题跟随使用模式

### 62. 新默认被旧的显式偏好挡住,用户自己就看不到改动
- **错误**:「主题跟随使用模式」第一版让以前选过「跟随系统」的配置照旧跟系统走;用户本机正好 `ui/theme/followSystem=true`,他提的需求在他自己机器上完全不生效(实机验证前读配置才发现)。
- **避免**:加新的默认行为时,只按「没设过」的情况想,不查已有的同类开关会不会把它压掉。
- **更优**:用户明确改产品规则时,新规则在升级后对所有人生效,旧的同类选择只在用户之后再次明确选择时才算数;实机验证前先读一遍用户的真实配置(`%APPDATA%\JanusPic\JanusPic.ini`)。

## 2026-10-29 · 体验短板补齐(第 1 批)

### 63. 第 44 条又犯:凭印象写 Qt API 名
- **错误**:16 位取色写了 `QColor::red16()`,QColor 并没有这个成员(16 位分量在 `rgba64().red()`),整轮构建白跑。
- **更优**:用不常用的 Qt API 前先在 `C:/Qt/6.10.1/msvc2022_64/include` 里 grep 一下声明(或查 Src 下的源码),再写。

### 64. 第 39 / 52 条又犯:测试里新用了 QMenu 没包含头
- **错误**:手势「编辑」菜单的测试调 `edit->menu()->actions()`,SettingsDialogTest 没有 `#include <QMenu>`,C2027。
- **更优**:给测试加用例时,把新碰到的每个部件类型(QMenu / QAction / QLabel…)在写断言的同一步补进测试文件的 include。

## 2026-10-29 · 第 16 轮全量测试

### 65. 本地跑全量没带 CI 的测试环境,误报 + 桌面弹窗
- **错误**:直接 `ctest -C Release` 跑全量,没设 `QT_QPA_FONTDIR`(offscreen 平台找不到系统字体)和 `QT_FORCE_STDERR_LOGGING`(QtTest 在无控制台时把报告发到 OutputDebugString),结果 BrandBadge / OcrEngine / 查找栏布局三处按字体度量失败,且失败日志全空;为看原因又直接从 bash / cmd 启动测试 exe,在用户桌面上弹了报错窗。
- **更优**:本地全量照 `scripts/ci-windows.ps1` 的环境跑(`QT_QPA_FONTDIR=%WINDIR%\Fonts`、`QT_FORCE_STDERR_LOGGING=1`、`QT_PLUGIN_PATH`);单独复跑测试 exe 时由父进程先 `SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX)` 再启动(临时目录 `runquiet.py` / `runctest.py`),不要直接在桌面会话里裸跑。

### 66. 自制的翻译缺项检查漏掉跨行拼接的字符串
- **错误**:`ts_missing.py` 只认单个字面量,`qtTrId("……收藏夹。" "恢复后不能撤销。")` 这种相邻字面量拼接的 id 一直没被查出来,第 8 轮加的两条设置页文案到第 16 轮才由 lupdate 报出来、英文界面一直显示中文 id。
- **更优**:加完文案后用 lupdate 的结果核对新增 id(跑 `janus_update_translations` 后只取「新增」那几条,再 `git checkout` 还原 .ts——本仓库的 .ts 里有 lupdate 看不见的运行时 id,不能整份接受 lupdate 输出)。

### 67. 裸 `git commit` 把用户事先暂存的文件一起提交并推送了
- **错误**:直方图那次没走 `ship2.sh`,改用 `git add <文件> && git commit`;索引里用户早先暂存的 `Logo/展示板.png`(明确不该提交)跟着进了 2fb1970 并推上 master,只能补一个删除提交(b28d59f),大文件仍留在历史里。
- **更优**:提交一律带路径(`git commit -- <路径…>`,即 `ship2.sh` 的做法),不靠 `git add` 再裸提交;提交前看一眼 `git diff --cached --name-status`,索引里有不属于本次的条目就停下。

## 2026-10-29 · 修 CI / 待实现页第一批

### 68. 只在 Release 下验证,漏掉 Qt 调试断言抓到的析构期回调
- **错误**:`OcrSelectDialog` 把子对象 `QGraphicsScene` 的 `selectionChanged` 连到成员槽;对话框析构时场景随 QObject 子对象删除、删框时又发信号,槽进到已析构的对象。Release 下测试全过(未定义行为没露头),照 CI 跑 Debug 才以 `0xc0000409` 断言暴露。
- **更优**:子对象信号连本类成员槽、且子对象会在析构时发信号(场景选择、模型重置、焦点链)时,在析构函数里先 `child->disconnect(this)`;新加的窗口类合并前至少跑一次 Debug 版测试(CI 两种配置都跑)。

### 69. CI 的翻译检查要求 .ts 与 lupdate 输出逐字一致
- **错误**:一直用自写脚本往 en_US.ts 插条目,CI 的 `janus_update_translations` + `git diff --exit-code` 早已失败:有 8 条落在错误的上下文、23 条 lupdate 扫不到的 `QT_TRID_NOOP`(头文件不在目标源列表)、140 条早已无源的旧 id、行号位置全过时。
- **更优**:每次提交前跑 `janus_update_translations`(临时目录 `trsync.sh`:lupdate 后跑 verify-translations),把 lupdate 的输出一起提交;插新条目仍可用脚本,但最终以 lupdate 生成的文件为准。只写在头文件里的 `QT_TRID_NOOP` 表,头文件必须列进目标的源列表。

### 70. 想按映像名批量结束进程(差点误杀用户的会话)
- **错误**:要停掉自己后台跑的 CI 脚本时,写了 `taskkill /F /IM pwsh.exe /T` 和 `/IM MSBuild.exe`;这会把用户自己开着的 PowerShell 窗口、别的构建一起杀掉(这次命令被中断没执行,事后看到用户有 4 个 pwsh 会话、还有一个别的 python 任务在跑)。
- **更优**:只结束自己启动的进程:启动时记下 PID(或按命令行精确匹配,如 `Get-CimInstance Win32_Process | ? CommandLine -like '*JanusPic-ci*'`),按 PID 结束;永远不要按映像名批量 kill。

### 71. ThemeStyleSheet 的单个原始字符串超过 MSVC 16 KB 上限
- **错误**:往样式表中间那段 `QStringLiteral(R"(...)")` 里加编辑记录抽屉的规则,MSVC 报 C2026「字符串太大」。
- **更优**:样式表按段拼接,新功能的规则另起一段 `qss += QStringLiteral(R"(...)");`,不往已有的长段里塞。

### 72. 测试里写 `T obj(QString());` 被当成函数声明
- **错误**:`ui::EditHistory history(QString());` 编译报 C2228「.registerOperation 的左边必须有类」:这是 most vexing parse,编译器把它当成返回 EditHistory、参数是函数指针的函数声明。
- **更优**:临时对象做构造参数时用花括号 `T obj{QString()};`,或先起个具名变量。

### 73. 没看依赖边界就让 ui 链接 libs/ai
- **错误**:为 B7-T1 模型管理页把对话框放进 janus-ui 并链接 `janus::ai`,CMake configure 直接报「janus-ui: forbidden link to janus::ai」;`docs/持续集成与依赖边界.md` 早写明 ui 只能依赖 base / plugin-sdk / core,AI 只给插件用。
- **更优**:新功能要跨模块时先查 `cmake/dependency-boundaries.json` 和那份文档,再决定放哪一层;这次改成独立插件 `ai-models`(插件可依赖 ai),界面用普通 QDialog + IThemeService 取色。

### 74. 第 33 / 47 / 50 条又犯:两百行的多文件生成脚本塞进 heredoc
- **错误**:为镜头校正插件一次性在 Bash heredoc 里用 Python 写三个新文件(含正则),heredoc 在中途被截断,Python 报字符串未闭合,什么都没写成。
- **更优**:新文件一律用 Write 工具逐个写;要批量改已有文件就先 Write 一个 .py 脚本再跑。heredoc 只留给几行、不含反斜杠的小改。

### 75. 第 47 / 74 条同一轮又犯:用 heredoc 改脚本里含反斜杠的字面量
- **错误**:生成脚本里按「换行 + 右花括号 + 换行」查找函数结尾,因文件是 CRLF 找不到;接着在 heredoc 里写 Python 去替换脚本中的这行,反斜杠被 Bash 改掉,替换没命中,又白跑一次。记这一条时又用了 heredoc,反斜杠转义第三次被吃成真换行。
- **更优**:脚本出错直接用 Edit 改脚本本身;在 edit_lib 读出的文本里找行尾一律用 `d.nl`,不写死换行转义;往 AGENT_LEARNINGS 追加内容也用 Write 写的脚本,不用 heredoc。

## 2026-11-27 · 修 CI 基线与显示色彩回归

### 76. 对无 ICC 标签的 8 位 QImage 无条件 `setColorSpace(SRgb)` 触发 COW 深拷贝
- **错误**:`applyMonitorIccSinglePass` 在比较源/目标色彩空间前先对 `!colorSpace().isValid()` 的图调用 `sdrImage.setColorSpace(QColorSpace::SRgb)`。这会触发 `QImage::detach()` 深拷贝像素，破坏 `PyramidRenderer` 的 `raw.constBits() == display.constBits()` 零拷贝共享假设，让单块瓦片计费翻倍并击穿 `RhiResidencyWidgetD3D11` 的 300 KB 缓存预算；同时仅在本地 `vs-x64`（启用 LibRaw）跑测试漏掉了 CI 无 LibRaw 基线下 `RawDevelopDialog` 首帧未立绘的问题。
- **更优**:先计算逻辑源色彩空间 `srcCs` 并与 `targetCs` 比较，仅在 `srcCs != targetCs` 真正需要转换时才调用 `setColorSpace`；涉及可选第三方库或像素共享路径的改动，同时在 `ci-vs-x64`（`JANUS_ENABLE_THIRDPARTY=OFF`）下回归测试并补充 `constBits()` 共享断言。

## 2026-12-01 · F29 重复/相似图片清理

### 77. `changeEvent(PaletteChange)` 内无条件 `setStyleSheet()` 触发递归栈溢出
- **错误**:`DuplicateCleanerWindow::changeEvent` 监听 `QEvent::PaletteChange` 并调用 `applyTheme()` → `setStyleSheet(...)`。Qt 样式表引擎在 `setStyleSheet` 时会调用 `QWidget::setPalette()` 并同步派发 `PaletteChange`，形成无限递归并在测试中直接栈溢出（`0xc00000fd`）。
- **更优**:在 `applyTheme()` 内加布尔重入守卫（`m_applyingTheme`）并仅在 `styleSheet() != qss` 时调用 `setStyleSheet(qss)`；涉及新建窗口类务必在 `show()` 后用真实测试跑过完整交互链。

## 2026-12-02 · CI 安装器生命周期修复与 F30

### 78. Inno Setup `ValueType: none` 会忽略 `ValueName`，且 `finally` 抛错会掩盖 `catch` 的原始失败
- **错误**:`packaging/JanusPic.iss` 为 `OpenWithProgids` 写了 `ValueType: none; ValueName: "{#ProgId}"`，Inno Setup 对 `none` 仅建键不建值，导致 `.jpg\OpenWithProgids` 从未写入 `JanusPic.Image`；同时 `test-installer-lifecycle.ps1` 的 `finally` 中 `Remove-DisposableDirectory` 未对 Inno 卸载子进程短暂占用 `uninstall-lifecycle.log` 做重试，抛出 `IOException` 直接覆盖了 `catch` 里的真实断言失败。
- **更优**:Inno Setup 注册 `OpenWithProgids` 必须用 `ValueType: string; ValueName: "..."; ValueData: ""`；PowerShell 清理块对瞬态文件句柄锁做有限重试，并在已有 `$lifecycleFailure` 时降级为 `Write-Warning`，绝不掩盖主测试断言。

## 2026-12-25 · P2 性能优化复核与测试编写

### 79. 测试直接调用 `MainWindow` 的 `private slots:` 导致 C2248
- **错误**:在 `MainWindowChromeTest.cpp` 中未先核对 `ui/include/janus/ui/MainWindow.h` 的访问控制段，直接调用了 `window.showCommandPalette(...)` 和 `window.onHudToggled(...)`（两者均为 `private slots:`），触发 `error C2248` 白跑一轮编译。
- **避免**:凭实现文件里的成员函数签名直接假定其在公有头文件中为 `public`。
- **更优**:在测试中调用窗口类槽函数前，先读公开头文件确认位于 `public`/`public slots` 还是 `private slots`；对 `private slots` 优先通过已挂载的公开 `QAction`（`setChecked` / `trigger`）驱动真实用户链路，确需带参直调时使用 `QMetaObject::invokeMethod`。

## 2026-12-27 · P3-8 基准测试等待逻辑收口

### 80. 在 CTest 单元测试里用 `< 5.0 ms` 墙钟上限断言事件唤醒，在 Debug 首跑下偶发超阈值
- **错误**:`PerfBenchmarkWaitTest` 初版用新起 `std::thread` 忙等 2 ms 后投递事件并断言 `medianWakeupMs < 5.0`，在 `ci-vs-x64` Debug 刚编译完首跑时因 `QAdoptedThread` 首次构造、Debug CRT 堆校验与调度抖动测得 `5.926 ms` 失败。
- **避免**:在常规 CTest 用例中写死毫秒级墙钟上限门禁（以及用固定睡眠替代线程间握手）。
- **更优**:CTest 单元测试通过监听 `QAbstractEventDispatcher::aboutToBlock` 计数（`aboutToBlockCount == 1`）与原子握手确定性验证「真阻塞等待 + 单次事件即唤醒 + 无轮询空转」；真实延迟收益由进程隔离的 `scripts/run-perf.py` Release 基准做 A/B 量化。

### 81. 跨平台 `QAbstractEventDispatcher`（Win32 / Glib / UNIX）的 `interrupt()` 清理与嵌套 `QEventLoop` 活锁
- **错误**:①在 `QEventDispatcherWin32` 下调用 `dispatcher->interrupt()` 后仅做一次 `processEvents(AllEvents)`，因 `wasInterrupted` 早退未消费队列中的 `WM_QT_SENDPOSTEDEVENTS`（且 `aboutToBlock` 抛异常时在清理前直接 rethrow），导致下一次 `WaitForMoreEvents` 漏阻塞（`aboutToBlockCount == 0`）；②外层 `WaitForMoreEvents` 回调内若启动标准 `QEventLoop::exec()`，外层 `aboutToBlock` 守卫未被单次解除（且 `QEventDispatcherUNIX` 在 `qt_safe_poll` 唤醒后不发 `awake()`），会在 Glib/UNIX 下持续 `interrupt()` 内层事件循环造成活锁；③重入测试在进外层 `waitFor` 前先投递了队列事件，被首轮非阻塞排空直接吃掉而未真正覆盖外层 `aboutToBlock` 连接。
- **避免**:假定各平台 `QAbstractEventDispatcher` 的 `awake`/`aboutToBlock`/`interrupt` 时序一致，或仅凭源码审阅跳过本机 WSL2（默认 Glib 与 `QT_NO_GLIB=1` UNIX 双路径）实跑。
- **更优**:每次 `WaitForMoreEvents` 触发自身 `aboutToBlock` 检查后立即单次解除本轮守卫（`disarmedForCall = true`）防止误打断回调内的嵌套 `QEventLoop::exec()`；仅在仍处于阻塞窗口时响应超时 `interrupt()`，并在正常返回与异常重抛前完整排空 Win32 的 `WM_QT_SENDPOSTEDEVENTS` 与 `sendPostedEventsTimerId`；重入用例必须先通过原子握手确认外层已进入 `aboutToBlock` 再投递唤醒事件。

## 2026-12-28 · 官网顶栏部署与远端核验

### 82. 远端 SSH / HTTPS 复合命令未设协议层超时与 `NotificationTimeoutSeconds`，后台卡死未自唤醒
- **错误**:将 `scp`、`ssh` 与无超时上限的 Python 外网 Playwright 请求串在单条后台命令中，且未传 `NotificationTimeoutSeconds` 与 `-o ConnectTimeout`；转后台后因外网连接挂起而静默阻塞，直到用户追问才发现并取消重跑。
- **避免**:发起任何跨网 `scp` / `ssh` / HTTP 校验命令时不设连接与读超时，或不设 `NotificationTimeoutSeconds` 就结束回合等待。
- **更优**:所有预期会结束的跨网或构建命令一律显式设置 `NotificationTimeoutSeconds`；`ssh` / `scp` 必加 `-o ConnectTimeout=10 -o ServerAliveInterval=5`，线上 HTTPS 字节级核验优先用 `curl.exe --compressed --max-time 10` 分步确定性执行。

## 2026-12-29 · macOS 跨平台永久修复与 Mach-O 打包审计

### 83. `otool -l` 的 `LC_BUILD_VERSION` 内含 `ld` 工具版本号，且 `base/src` 公共层禁用 `Q_OS_*` 宏
- **错误**:①在 `packaging/macos/build-dmg.sh` 审计 Mach-O 最低系统版本时对整份 `otool -l` 输出使用全局正则 `(?:minos|version)\s+(\d+\.\d+)`，误匹配了 `LC_BUILD_VERSION` 尾部 `tool 3`（`ld` 链接器）的 `version 1230.1`，导致暂存包 `Info.plist` 的 `LSMinimumSystemVersion` 被抬升为 `1230.1`；②初版在 `base/src/AutostartManager.cpp` 中使用 `#ifndef Q_OS_WIN`，触发 `scripts/check-dependencies.py --strict-core-portability` 边界门禁报错。
- **避免**:对 `otool -l` 全文做不区分 Load Command 类型的字段名正则匹配；或在 `base/src`、`core/src` 非 `platform/` 目录引入任何 `Q_OS_*` / `_WIN32` 平台编译宏。
- **更优**:解析 `otool -l` 时必须先按 `"Load command "` 分块，在 `cmd LC_BUILD_VERSION` 块内仅提取 `minos`，在旧版 `cmd LC_VERSION_MIN_MACOSX` 块内才提取 `version`；公共层处理盘符路径（如 `[A-Za-z]:[/\\]`）一律使用无平台宏的纯字符谓词或通过 `BasePlatformRegistry` SPI 分发。

### 84. Homebrew `@rpath/` 传递依赖漏打包、`libheif` 无压缩编解码开关与 GitHub Actions `QT_ROOT_DIR`
- **错误**:①`scripts/bundle-macos-app.py` 仅收集以 `/` 开头的外部动态库依赖，遇到 Homebrew CMake 公式（如 `jpeg-xl` → `@rpath/libjxl_cms.dylib`）通过 `LC_RPATH /opt/homebrew/...` 解析的 `@rpath/` 或 `@loader_path/` 传递依赖时漏拷入 `Contents/Frameworks/`，随后又删掉 `/opt/homebrew/` 的 `LC_RPATH`，导致 `JanusPic.app` 在无 Homebrew 环境或 `AppLauncherE2E` 下启动崩溃；②GitHub Actions 的 `install-qt-action` v4 导出变量为 `QT_ROOT_DIR` 而旧 workflow 误读 `Qt6_DIR`（且 `macos-14` 已退役需用 `macos-15`），同时 Homebrew 预编译 `libheif` bottle 默认未开 `WITH_UNCOMPRESSED_CODEC=ON`。
- **避免**:删除外部 `LC_RPATH` 前未先解析并捆绑所有非系统 `@rpath/*.dylib` 与越界 `@loader_path/*.dylib`；直接捆绑未开 `WITH_UNCOMPRESSED_CODEC=ON` / `ENABLE_PLUGIN_LOADING=OFF` 的通用 bottle `libheif`。
- **更优**:在 `bundle-macos-app.py` 删除外部 `LC_RPATH` 前先展开原 `LC_RPATH` 与源目录递归落盘全部 `@rpath/*.dylib` / `@loader_path/*.dylib`，缺失立即抛 `FileNotFoundError`；macOS 全三方流水线用 `brew unpack libheif` 以 `-DWITH_UNCOMPRESSED_CODEC=ON -DENABLE_PLUGIN_LOADING=OFF -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0` 编译，并统一传 `${{ env.QT_ROOT_DIR }}`。

### 85. `QtImageSource` 漏报 `.apng` 扩展名叠加 macOS `FSEvents` 延迟回调导致 `onDirectoryChanged` 误关文档丢编辑
- **错误**:Qt 内置 `qpng` 插件的 `QImageReader::supportedImageFormats()` 只上报 `"png"` 不含 `"apng"`，`QtImageSource` 仅靠 `\x89PNG` 魔数打开 `.apng` 却未在 `supportedExtensions()` 上报 `"apng"`，导致 `DirectoryNavigator` 过滤掉 `.apng`（`nav->count() == 0`）；macOS `FSEvents` 随后异步送达创建文件时的延迟 `directoryChanged` 事件，`MainWindow::onDirectoryChanged()` 见 `stillThere == false` 误判文件已被删除并调用 `doc->close()`，清空当前画布与未保存编辑。
- **避免**:支持魔数打开的扩展格式未同步登记进 `IImageSource::supportedExtensions()`；或 `onDirectoryChanged()` 在 `stillThere == false` 时不检查磁盘文件是否真实存在及 `m_editorSession->isModified()` 就直接关档/切图。
- **更优**:`QtImageSource` 在检测到 `"png"` 可用时同步注册 `"apng"`；`MainWindow::onDirectoryChanged()` 在 `stillThere == false` 但当前打开文件仍在磁盘存在或 `m_editorSession->isModified()` 为真时保留当前文档与未保存编辑。


### 86. 对大文件使用全量 `write_file` 覆写引入无关函数笔误（`!s.isZero()`）
- **错误**:在重构 `ColorAdjustEngine.cpp` 盒式模糊与多线程管线时使用了整文件 `write_file` 覆写，导致原本无需修改的 `Params::isIdentity()` 被误写为 `return !s.isZero();`，使 `ColorAdjustEngineTest` 中 3 个恒等参数用例失败。
- **避免**:在只需修改文件局部函数时对数百行实现文件使用整文件 `write_file` 重写。
- **更优**:优先使用精确局部 `edit_file` 修改目标函数，保持未涉及逻辑（如 `isIdentity`、预置参数表）零改动，并在每次改动后立即运行对应测试套件验证。

### 87. Python `tarfile.TarInfo(name)` 默认 `mtime=0`（1970-01-01），导致远端增量 Ninja 构建跳过重编译
- **错误**:使用内存字节流构造 `tarfile.TarInfo(name=rel)` 同步代码到远端 macOS 构建机时未显式设置 `info.mtime`，`tar -xzf` 解出文件的修改时间为 `1970-01-01`，早于既有 `build/macos-arm64-release` 中的产物时间戳，导致 Ninja 跳过重新配置与编译。
- **避免**:用 `tarfile.TarInfo(name)` 打包内存流同步增量构建目录时省略 `info.mtime`。
- **更优**:内存构造 `TarInfo` 时显式赋值 `info.mtime = int(time.time())`（或在解包后校验目标测试符号/重新触发 `cmake` 时间戳），确保 Ninja/Make 增量依赖图精确感知所有变更文件。

### 88. AppleClang `arm64` 默认 `-ffp-contract=on` 会将标量基线 `a += w * b` 融合为 `fmadd`，破坏与 `-ffp-contract=off` NEON 算子的逐位一致性
- **错误**:`janus_target_simd_sources` 为 `ImgKernelSimd_neon.cpp` 显式加了 `-ffp-contract=off`（执行未融合 `vmulq_n_f32` + `vaddq_f32`），但标量参考实现 `Resample.cpp` 未设 `-ffp-contract=off`；在 `x86_64` 基线 SSE2 下无硬件 FMA 故标量也是未融合乘加，但在 `AppleClang arm64` 下基线即含硬件 `fmadd` 且默认 `-ffp-contract=on`，导致标量路径融合而 NEON 路径未融合，在 16-bit 浮点重采样上出现 1 ULP 差异。
- **避免**:仅给 SIMD 扩展编译单元设置浮点收缩策略（`-ffp-contract=off` / `/fp:precise`），而忽略标量参考编译单元在不同架构下的默认 FMA 收缩差异。
- **更优**:对要求跨 ISA 逐位一致（`memcmp == 0`）的算法库目标（如 `janus-imgkernel`），在目标级统一施加 `-ffp-contract=off`（GCC/Clang/AppleClang）与 `/fp:precise`（MSVC），使标量与所有 SIMD 档位严格遵循同一 IEEE-754 舍入语义。

### #89 Windows PowerShell 5.1 管道 UTF-8 BOM 与远端非登录 SSH `cmake` 路径
- **错误**:使用 Windows PowerShell 5.1 `@' ... '@ | ssh host "bash -s"` 管道投递脚本时，PowerShell 5.1 默认在标准输入首字节插入 UTF-8 BOM（`\xEF\xBB\xBF`），导致首行 `set -euo pipefail` 解析失败；同时远端 macOS 非登录 SSH 会话未加载交互 shell `PATH`，裸调 `cmake` 报 `command not found` 而回退到旧二进制。
- **反模式**:假设 PowerShell 5.1 管道为无 BOM UTF-8，或在远端已有构建目录时盲猜交互终端 `PATH` 中的 `cmake` 位置。
- **更优**:通过无 BOM 文件（`scp` / Python `utf-8` 写入）投递远端脚本，或从既有构建目录 `CMakeCache.txt` 的 `CMAKE_COMMAND:INTERNAL=` 直接提取精确 `cmake` 可执行路径，并对编译产物执行版本号断言（`--version` == 预期版本）。

### #90 手动创建 GitHub Release 时遗漏 `latest.json` 在线更新清单资产
- **错误**:使用 `gh release create` 手动上传 `.zip` / `.dmg` 与 `SHA256SUMS.txt` 时未附带 `latest.json`，导致客户端 `UpdateChecker` 请求 `https://github.com/mrQzs/JanusPic/releases/latest/download/latest.json` 经 GitHub 302 重定向至当前 Release 后返回 `HTTP 404`。
- **反模式**:仅上传人类下载的二进制压缩包与校验文件，忽略软件内置更新检查器依赖的机器可读清单资产 `latest.json`。
- **更优**:每次发布 GitHub Release（`vX.Y.Z`）时必须同步生成并上传兼容 `UpdateChecker` 的无 BOM UTF-8 `latest.json`，并用 `curl -fsSL .../releases/latest/download/latest.json` 验证端到端 `HTTP 200` 闭环。

### #91 C++ Most Vexing Parse：`std::vector<T> buf(size_t(n))` 被解析为函数声明
- **错误**:在局部作用域编写 `std::vector<float> origRow(size_t(w));` 时，C++ 语法将带括号的函数式转型形参 `size_t(w)` 解析为形参声明 `size_t w`，从而使整行退化为局部函数声明而非容器构造，导致后续 `origRow[i]` 与 `origRow.data()` 报 `C2109`/`C2660` 编译错误。
- **反模式**:在直接初始化（`T var(...)`）的单参数构造中使用函数式类型转换 `Type(ident)`。
- **更优**:容器构造传参统一使用 `static_cast<size_t>(w)`，从语法上彻底消除函数声明歧义。

### #92 `QCollator` 跨平台标点权重差异导致混合路径分隔符（`\` vs `/`）自然排序顺序反转
- **错误**:压缩包内同时存在 `"ch\\001.jpg"` 与 `"ch/002.jpg"` 时，直接将未归一化的原始路径作为 `QCollator` 排序键：Windows Win32 `CompareStringEx` 标点权重表将 `\` 排在 `/` 之前，而 macOS CoreFoundation / Linux ICU 按码位标点序将 `/`（`0x2F`）排在 `\`（`0x5C`）之前，导致 macOS 上 `"ch/002.jpg"` 反超 `"ch\\001.jpg"`。
- **反模式**:在不做分隔符归一化的原始归档路径字符串上直接调用 `QCollator::compare` 进行目录层级自然排序。
- **更优**:保留 `displayPath` 原始解码值不变，而在生成 `sortKey` 时统一将 `\` 归一化为 `/`，配合 `std::stable_sort` 保证 Windows / macOS / Linux 三端自然序 100% 一致。

### #93 栈上 `WorkBatch` 内置完成 `std::mutex` 与无锁 `pendingWorkers == 0` 快路引发 ARM64 析构竞态
- **错误**:线程池分派器在调用方栈上构造 `WorkBatch { atomic<int> pendingWorkers; mutex doneMutex; condition_variable doneCv; }`，工人线程在 `pendingWorkers.fetch_sub(1) == 1` 后加锁 `job->doneMutex` 并 `notify_one()`，而调用方线程用无锁 `if (batch.pendingWorkers.load() > 0)` 快路跳过等待并直接从函数返回，在 Apple Silicon ARM64 弱内存序下导致栈上 `pthread_mutex_t` 先于工人 `scoped_lock(job->doneMutex)` 被析构，抛出 `std::system_error: mutex lock failed: Invalid argument`。
- **反模式**:在允许无锁原子快路退出的栈帧结构体中放置工人线程在原子递减后仍需访问的 `std::mutex` / `std::condition_variable`。
- **更优**:将 `pendingWorkers`、`doneMutex` 与 `doneCv` 提升至生命周期长于所有工人的池对象成员中，确保工人执行完 `job->runChunk()` 后不再解引用任何调用方栈指针。

### #94 跨模块调用 `PerfTrace.h`、`ImageFilterSimd.h` 与 `IImageSource.h` 前必须先读精确声明（第 44 条复现）
- **错误**:在 `ScreenshotCapture.cpp`、`ScreenshotCapture_win.cpp` 与 `JxlLosslessRoundtripTest.cpp` 中凭记忆写了不存在的宏 `JANUS_PERF_SCOPE(...)`、10 参数版 `boxBlurStrip3Pass8(...)` 及 `IImageSourceRegistry::findForFile`，导致编译报错。
- **反模式**:未先打开被调用模块头文件（`PerfTrace.h`、`ImageFilterSimd.h`、`IImageSource.h`）核对类/函数签名就凭印象写调用代码。
- **更优**:调用任何跨层内部 API 前先 `read_file` 读其公开头文件精确签名（`janus::base::PerfScope("...")`、`janus::core::boxBlurRgb3Pass`、`IImageSourceRegistry::open()->readFrame(0)`）。

### #95 `ThemeToken` 枚举值与 `QGuiApplication::clipboard()` 前置声明头检查（第 36 / 44 条复现）
- **错误**:在 `ScreenshotLibraryWindow.cpp` 中未包含 `<QClipboard>` 即通过 `QGuiApplication::clipboard()` 调用成员函数报 `C2027`，且误写不存在的枚举项 `ThemeToken::Accent` / `ThemeToken::AccentSoft`（实际为 `ThemeToken::AccentCyan`）。
- **反模式**:参考同目录窗口类时只读其前半段而未读完 `applyTheme()` 的完整令牌名与头文件清单。
- **更优**:复用主题令牌前读完参考窗口的 `applyTheme()` 或 `ThemeTypes.h` 完整枚举定义，并对每个解引用调用的 Qt 类型显式补齐对应 `<Q...>` 头文件。

### #96 `janus::uikit` 公开头禁止新增同名嵌套子命名空间 `topics`（避免 `using namespace` 二义性 `C2872`）
- **错误**:在 `ScreenshotPostPipeline.h` 中定义了 `janus::uikit::topics`，而 `MainWindowDocument.cpp` 同时写了 `using namespace janus::uikit;` 与 `using namespace janus::core;`，导致其中既有的未限定引用 `topics::kDocumentOpened` 与 `janus::core::topics` 发生 `C2872` 符号歧义。
- **反模式**:在跨模块公开头文件中复用 `janus::core` 已占用的短嵌套命名空间名（如 `topics`）。
- **更优**:为子系统事件主题命名空间增加域前缀（如 `janus::uikit::screenshot_topics`），从根源消除多命名空间 `using` 场景下的未限定名称碰撞。

### #97 Qt `QSqlQuery::addBindValue(QString())` 会将默认构造的空串绑定为 `SQL NULL` 并击穿 `TEXT NOT NULL DEFAULT ''`
- **错误**:在 `ScreenshotLibraryStore` 中直接将默认构造的 `QString()`（`isNull() == true`）传入 `QSqlQuery::addBindValue(...)`，Qt `QSQLITE` 驱动将其绑定为 `SQL NULL` 而非空字符串 `""`，触发 `NOT NULL constraint failed: screenshots.thumb_path / ocr_text`。
- **反模式**:假设 C++ 默认构造的 `QString()` 在 `QVariant` / `QSqlQuery` 参数绑定中等价于非 null 空串 `QStringLiteral("")`。
- **更优**:对所有绑定到 SQLite `TEXT NOT NULL` 列的 `QString` 参数统一做 `s.isNull() ? QStringLiteral("") : s` 归一化，且在 `libjxl` Modular `effort=2` 截屏无损编码下显式开启 `KEEP_INVISIBLE=1`、`alpha_premultiplied=JXL_FALSE` 与原生 sRGB 枚举标记 / 非 sRGB ICC 原字节透传。

## 2026-12-30 · 官网顶栏栅格修复与 v1.0.1 独立审计闭环

### #98 官网顶栏三栏等宽 `minmax(0, 1fr) auto minmax(0, 1fr)` 在右侧按钮组宽于左侧品牌栏时引发左溢碰撞，且修改内联 `<style>` 必须同步更新 Nginx CSP SHA-256
- **错误**:①顶栏 `.arch-header-inner.hdr-prism-body` 使用 `minmax(0, 1fr) auto minmax(0, 1fr)` 强制左右侧栏平分剩余宽度，在新增第 6 个导航项 `06 更新纪要` 后侧栏仅剩 `~293px`，小于右侧按钮组固有宽度（`~366px`），导致 `justify-self: end` 的右侧按钮组向左溢出覆盖 `06 更新纪要`；②`januspic.com.conf` 的 `Content-Security-Policy` 对内联 `<style>` 配置了精确 `sha256-...` 白名单，改内联样式若漏同步 CSP 哈希会被浏览器整块拦截。
- **反模式**:在左右内容宽度不对称的三栏顶栏中对侧栏使用允许缩至 0 的 `minmax(0, 1fr)`，或更新 HTML 内联 `<style>`/`<script>` 后忽略 Nginx CSP 哈希与 `.gz` 静态预压缩同步。
- **更优**:三栏居中导航统一采用 `minmax(max-content, 1fr) auto minmax(max-content, 1fr)` 配合窄桌面断点紧凑间距，从数学上杜绝侧栏低于 `max-content` 发生重叠；每次更新内联 `<style>` 同步重算并写入 `januspic.com.conf` 的 `style-src 'sha256-...'` 及 `.gz` 预压缩副本。

### #99 Worker 进程缓存自愈清理（`removeRecursively`）必须施加目录命名空间、父级符号链接与受控根目录三重围栏
- **错误**:`MattingWorkerMain.cpp` 的 CoreML `modelCacheDir` 自愈分支仅校验 `isAbsolute()` 与末级 `!isSymLink()`，未拒绝 `..` 段、未校验中间父目录符号链接，也未限制目录名命名空间与所属受控父根（`jobDirectory` 或 `modelStoreDir`），若传入任意可写目录且会话创建失败会误删目录内既有文件。
- **反模式**:在沙箱 Worker 进程中对外部 JSON 传入的目录路径执行无命名空间和父根白名单约束的递归清理。
- **更优**:入口层拒绝含 `.`/`..` 段的缓存路径；启用与清理前逐级校验非系统根符号链接、强制叶目录名匹配专用缓存前缀（`coreml-cache` / `ort-`）且规范化父目录必须位于 `jobDirectory` 或 `modelStoreDir` 之内，并用 `QLockFile` 串行化自愈清理。

### #100 Shell `grep -c $'\r'` 嵌套替换陷阱与 macOS Bash 3.2 非交互 SSH `exec > >(tee)` 静默退出
- **错误**:①在嵌套 `$(...)` 中使用 `grep -c $'\r'` 会被外层命令替换破坏转义而返回总行数，造成 CRLF 假阳性误报（Windows `core.autocrlf=true` 检出亦会引入工作树伪影）；②macOS 自带 Bash 3.2 在非交互 SSH 下执行 `exec > >(tee ...)` 进程替换会静默退出，且 `set -euo pipefail` 下 `VAR=$(grep ...)` 无匹配返回退出码 1 直接中止脚本。
- **反模式**:用 `grep -c $'\r'` 检测工作树换行符，或在跨端远程 Bash 3.2 脚本中使用进程替换 `>(...)` 与未兜底的 `$(grep ...)`。
- **更优**:核验 Git 仓库真实换行符一律用 `git cat-file -p <rev>:<path> | tr -cd '\r' | wc -c`；远程 macOS 脚本禁用 `exec > >(tee)`，改为调用侧重定向并在 `set -euo pipefail` 下对允许无匹配的 `grep` 显式加 `|| true`。

### #101 无符号偏移校验防回绕、驻留守护进程 Idle-TTL 退出竞态、GPU 着色器顺序中间量更新与延迟转换首帧防击穿
- **错误**:①`ZipCentralDirectory.cpp` 使用加法形式 `z64EocdOff + 56ull > limit` 校验 64 位无符号文件偏移，当 `z64EocdOff ∈ [2^64-56, 2^64-1]` 时发生无符号整数回绕并放行负向越界指针读取；②`JanusAiWorker --daemon` 在 `slot.clear()` 窗口后直接 `_Exit(0)`，若父进程此刻刚向管道写入下一条 `RUN` 请求会产生 `NormalExit(0)` 且 `stdout` 为 0 字节的空响应竞态；③`residency.frag` 移植 `ColorAdjustEngine::toneScalar` 时让 `blacks` 复用了 `shadows` 之前的陈旧 `(1 - v01*gain)^3` 而非更新后的 `(1 - v)^3`；④`ImageView::drawForeground` 在 QRhi 首帧呈现前无条件调用 `ensureCpuDisplayBase()`，同步触发整图 CPU 色彩转换击穿了 GPU 延迟色彩管线。
- **反模式**:用 `offset + size > limit` 校验不可信 64 位偏移；跨进程 Idle-TTL 守护进程无重检与父端重拉起兜底直接 `_Exit(0)`；着色器移植顺序依赖公式时复用修改前的缓存中间量；或在 `QGraphicsView` 前景叠层绘制中无视 GPU 延迟标志强制物化 CPU 位图。
- **更优**:凡无符号偏移边界一律写无溢出减法 `limit >= size && offset <= limit - size`；守护进程 Idle 超时清理会话后立即 `tryPopImmediate` 复检 stdin，并在宿主 `WorkerDaemonManager` 对复用热进程遭遇断管或 `NormalExit(0) && stdout==0` 透明重拉起一次；着色器逐通道曲线每步就地更新中间变量并以像素级渲染回读与 CPU 引擎对账；`drawForeground` 在 `m_displayBaseDeferred` 期间直接跳过光栅前景绘制，等待 QRhi 首帧提交或失败回退。

### #102 WGC 热驻帧池自动复位事件虚假唤醒陈旧帧、CJK 跨字段多关键词检索与非破坏性标注多出口复合哈希契约
- **错误**:①`WgcCaptureEngineWin` 复用热驻 `Direct3D11CaptureFramePool` 时使用单槽 `numberOfBuffers=1` 且未在排空旧帧后调用 `ResetEvent(frameEvent)`，上次 `FrameArrived` 遗留的已置位自动复位事件令 `WaitForSingleObject` 立即虚假返回，导致屏幕突变后二次抓屏返回旧帧；②`ScreenshotLibraryStore::queryRecords` 遇到含中文查询串直接退化为整串 `LIKE '%A B%'`，导致 `"Chrome 报错"` 等跨字段多词查询漏检；③`PngClipboardExporter` 外部拖拽缓存键仅取原图 `sha256.left(16)`，未纳入 `annotation_json` 与多出口合成钩子；④`enforceRetentionPolicy` 误调执行全表缩略图 `QFileInfo::exists()` 磁盘查询的 `storageSummary()`，且 `ScreenshotLibraryWindow` 逐项重复栅格化占位图导致千张刷新耗时放大。
- **反模式**:在 `WaitForSingleObject` 等待新异步帧到达前未排空旧帧并 `ResetEvent`；对 CJK 查询不做空白符分词 `AND` 组合；非破坏性「原图 + 图层 JSON」架构下外部导出缓存键只哈希原图；在高频入库/刷新路径上对全表文件逐行跑磁盘 `stat` 或逐项重绘相同占位图标。
- **更优**:WGC 帧池分配 2 缓冲槽，热复用先排空旧帧再 `ResetEvent` + 二次复检后等待新帧；全文/子串检索统一按空白切分关键词并以 `AND` 连接各词的跨字段匹配子句；所有外部消费出口（看图器/剪贴板/拖拽/导出/缩略图回退）统一经 `PngClipboardExporter::loadCompositedRgba` 合成并以 `SHA-256(origSha256 | annotationJson)` 派生缓存键；配额统计走纯 SQL `SUM(file_size)` 并在网格刷新中缓存 8 态占位 `QIcon` + `setUpdatesEnabled(false)` 批量插入。

### #103 `MainWindow::Impl` 非 `QObject` 作用域的 `QObject::connect` 上下文与 XML `.ts` 跨节点正则边界
- **错误**:①在 `MainWindowDocument.cpp` 的 `MainWindow::Impl::wireBusSubscriptions()` 内直接写 `connect(sender, sig, this, [this]...)`，而 `this` 为非 `QObject` 的 `MainWindow::Impl*`（且内部无 `d` 成员），触发 `C2665`/`C2352`；②用正则 `<message id="([^"]+)">.*?<translation type="unfinished">` 批量回填 `.ts` 时，非贪婪 `.*?` 在 `DOTALL` 下会跨越无 `unfinished` 的前序 `</message>` 边界误匹配；③`PinWindowTest.cpp` 解引用 `ScreenshotLibraryWindow::searchEdit()` 时漏引前置声明的 `<QLineEdit>`（第 39 条复现）。
- **反模式**:在 Pimpl `Impl` 成员函数里把 `this` 当成宿主 `QWidget*` 传给 `QObject::connect`；对多层同名标签 XML 用无闭合锚点守卫的 `.*?`；测试解引用 getter 返回的 Qt 控件指针前漏查本文件 `#include`。
- **更优**:在 `MainWindow::Impl` 内绑定信号一律显式写 `QObject::connect(sender, sig, self.data(), [self]...)`（其中 `self` 为 `QPointer<MainWindow>(q)`）；处理 `.ts` `<message>` 优先用 `xml.etree.ElementTree` 或带 `(?:(?!</message>).)*?` 负向前瞻约束；新增测试调用任意控件 getter 时同步补齐对应 `<Q...>` 头文件。

### #104 内联 `QLineEdit` 回车/Esc 冒泡关闭父浮层、选区环带局部刷新吞画布重绘、栈上 `QMenu(this)` 同步自删与多工人流水线 `jobId` 关联
- **错误**:①`QLineEdit::keyPressEvent` 发出 `returnPressed()`（槽内 `hide()` 编辑器）后仍对 `Key_Return`/`Key_Escape` 调用 `event->ignore()` 向上冒泡，导致父级 `ScreenshotOverlay::keyPressEvent` 见编辑器已隐藏而误触发整场截图提交关闭（或在 `QDialog` 内误点首个 `autoDefault` 按钮）；②`ScreenshotOverlay::refresh()` 沿用 M1 仅刷新选区边框环带的脏区裁剪，在选区固定时绘制内联标注导致 `dirty` 为空（`0` 次 `QEvent::Paint`）；③`PinWindow::contextMenuEvent` 在栈上构造 `QMenu menu(this)` 并同步连接 `closeAllPins()`（内部 `delete pin`），析构父窗口时对栈对象 `&menu` 触发二次释放；④多工人 `ScreenshotPostPipeline` 上用无键 `Qt::SingleShotConnection` 绑定 `archived` 会在并发归档时串绑错误 `recordId`；⑤测试中 `QTimer` 模态驱动器在 `QTest::mouseClick`（内部 `processEvents`）前提前推进状态导致 Debug 慢帧下重入。
- **反模式**:内联子 `QLineEdit` 仅靠 `returnPressed` 隐藏而不拦截消费 `Key_Return`/`Key_Escape`；复用剔除内部的边框脏区函数刷新画布内容；在 `WA_DeleteOnClose` 窗口栈上以 `this` 为父创建 `QMenu` 并同步 `delete this`；对并发异步流水线广播信号用无 `jobId` 的 `SingleShotConnection`；或在 `QTimer` 模态测试驱动器中无重入守卫地调用 `QTest::mouseClick`。
- **更优**:内联 `QLineEdit` 安装 `eventFilter` 直接消费 `Return`/`Enter`/`Escape` 并对宿主对话框旁路按钮显式设 `setAutoDefault(false)`；画布内容变更显式并入选区内部脏区并通过 `QPaintEvent::region()` 单测断言；上下文菜单用无父 `QMenu` + `Qt::QueuedConnection` 触发关闭且挂载 `aboutToQuit` 清理；异步归档返回单调 `jobId` 经 `jobArchived(jobId, ...)` 精确配对；模态测试驱动器一律加 `QScopedValueRollback` 重入锁与显式阶段状态机。

### #105 HiDPI `QImage` 工作缓冲 `QPainter` 二次缩放、独立顶层悬浮工具窗抢焦点与 `ScreenshotOverlay` → `AnnotationDialog` 跨插件无损图层移交
- **错误**:①`ScreenshotDesktop::crop()` 输出的 `QImage` 带有 `devicePixelRatio > 1.0`（如 `2.0`），而矢量几何/`hitTest`/滤镜区域均以物理像素 `[0..width()-1, 0..height()-1]` 存储；`VectorAnnotationDoc::flatten()` 与 `annotation::Document::flatten()` 直接在保留了 `DPR=2.0` 的工作 `QImage` 上开启 `QPainter`，导致绘制坐标被二次放大 `2×` 错位；②`PinWindow` 的独立顶层工具窗 `m_annotationBarHost` 未设 `Qt::WindowDoesNotAcceptFocus` / `Qt::WA_ShowWithoutActivating` 且子色板 `QPushButton` 默认 `Qt::StrongFocus`，点击工具或色板后主贴图窗丢失快捷键焦点；③`ScreenshotOverlay` 内联标注后按 `Enter` / `在看图器中打开` 仅把烧死标注的临时 PNG 交给 `AnnotationPlugin`，丢失净底与矢量图层且未回写异步入库的专栏记录；④在本地跑全量 CTest 时从外层 Shell 强设 `$env:QT_QPA_PLATFORM="offscreen"` 会覆盖原生 `D3D11`/`WGC` 用例所需的 `windows` QPA。
- **反模式**:在物理像素坐标系的工作 `QImage` 上不归零 `devicePixelRatio(1.0)` 即开启 `QPainter`；独立悬浮伴随工具窗允许抢夺宿主画布焦点；跨插件截图工作台流转仅传烧死位图的临时路径而不通过共享层移交净底与异步归档关联；或在外层 Shell 全局覆盖 `QT_QPA_PLATFORM` 跑包含原生 D3D11 套件的构建目录。
- **更优**:工作缓冲进入 `QPainter` 前统一 `setDevicePixelRatio(1.0)` 并在输出图恢复 `origDpr`；悬浮工具窗设 `WindowDoesNotAcceptFocus` + `WA_ShowWithoutActivating` + 子按钮 `Qt::NoFocus` + 按键转发与焦点归还；通过 `ui-kit` 线程安全移交表（按 `jobId` 协调归档已完成/在途双时序）传递净底与矢量 JSON 并在切换后清理临时 PNG；本地跑混合构建目录依赖 `tests/CMakeLists.txt` 的逐用例 `OFFSCREEN` 配置，不在外层全局强设 `QT_QPA_PLATFORM`。

### #106 进程全局移交表与实例局部 `jobId` 碰撞、自定义 `pHYs` DPI 撑破 `QFontMetrics` 背板及 `<=2` LSB 容差误吞微弱标注
- **错误**:①`ScreenshotPostPipeline` 的工作台移交表 `g_handoffs` / `g_completedArchives` 为进程全局静态容器，而 `Private::nextJobId` 却按实例从 `1` 重新计数，导致插件重载或多实例构造后新在途归档任务的 `jobId=1` 误命中旧实例已完成记录，把 `DeferredPendingArchive` 误判为 `SyncedToLibrary` 并丢失在途修改；②`QImage` 若携带高 DPI `pHYs`（如 `300 DPI` / `dotsPerMeter=11811`），`QPainter::drawText` 按工作缓冲 `dotsPerMeter` 放大字号，而无设备参数的 `QFontMetrics(font)` 按默认屏幕逻辑 DPI 度量背板与 `hitTest`，导致文字溢出背板与命中框；③将开窗前的 `<=2` LSB 像素连续性校验复用到关窗后的变更判定，导致暗色底图上的 `#1C2430` 遮挡或 10% 低透明度标注被误判为无变化而丢弃刷新。
- **反模式**:用进程级静态缓存关联实例级自增 ID；在未归一化 `dotsPerMeter` 的 `QImage` 上混用 `QPainter::drawText` 与无设备 `QFontMetrics(font)`；或用容差近似比较判定用户显式提交后的图像是否发生变更。
- **更优**:跨实例关联键一律使用进程级单调 `std::atomic<quint64>` 并在 `qAddPostRoutine` 中于 `QGuiApplication` 析构前清空静态 `QImage` 缓存；`flatten()` 进入 `QPainter` 前同时将 `devicePixelRatio` 与 `dotsPerMeterX/Y` 归一化为默认 `QImage` 基准并在输出恢复原元数据；关窗后刷新判定使用 0 容差预乘字节精确比较，并在归档落定且宿主切离文档后自动回收 `openedInDocument` 临时截屏 PNG。

### #107 Qt 6 头文件中内联解引用前置声明 `QPointer<T>::data()` 触发 `C2440` 与平台辅助函数命名盲写
- **错误**:①在私有头文件 `ScreenshotCapture.h` 中仅前置声明 `class ScrollCaptureController;`，却在类内联定义了 `activeScrollController() const { return m_scrollController.data(); }`，Qt 6 `QPointer<T>::data()` 内部执行 `static_cast<T*>(wp.data())`（要求编译器知晓 `T : QObject` 继承关系），导致未包含 `ScrollCaptureController.h` 的其他编译单元（`ScreenshotSession.cpp`）报 `qpointer.h(75): error C2440`；②在 `ScreenshotCapture_win.cpp` 尾部扩展 `injectMouseWheelAtGlobalPoint` 时凭记忆写出 `isWindowsPlatformActive()`，而该文件顶部匿名命名空间实际函数名为 `isRealWindowsGuiPlatform()`，触发 `C3861`。
- **反模式**:在头文件中对仅前置声明的 `T` 内联调用 `QPointer<T>::data()` / `operator->()` / 构造析构；或在长平台 `.cpp` 文件尾部凭印象引用文件顶部的匿名命名空间辅助函数而不先核对声明。
- **更优**:持有 `QPointer<ForwardDeclaredT>` 的类将析构函数与 `data()` 访问器移至已包含 `T` 完整定义的 `.cpp`（或在私有头直接 `#include` 完整定义）；编辑大型平台 `.cpp` 尾部前先读取文件顶部匿名命名空间核对既有 QPA/DPI 辅助函数精确签名。

### #108 长图分片重叠双边接缝剖分、鲁棒拼接 Huber 损失 vs 分位数截尾、同 `GA_ROOT` 多窗格滚轮误投递、WinRT STA `.get()` 断言与导出类全量重编
- **错误**:①超长截图分片 OCR（`OcrPlugin.cpp`）仅过滤当前片顶部半重叠区（`cy < tileY + overlap/2`），漏掉非末片底部半重叠区（`cy >= tileY + step + overlap/2`），导致 `[tileY + step + overlap/2, tileY + tileH)` 区间文字重复输出两次且跨切边残缺半字被拼入，同时 `height <= width * 2` 漏掉 4K 宽屏（如 `3000×5400`）长图分片；②滚动拼接抗动态 GIF 干扰若使用 35% 分位数硬截尾均值，会把 9–14 px 实心色块 `dy ± 1` 处仅占 ~15% 的上下水平边缘失配行一并截掉，产生 `±1 px` 平移平台退化；③Win32 `injectMouseWheelAtGlobalPoint` 仅按 `GA_ROOT` 相等即调用依赖物理光标位置的 `SendInput(MOUSEEVENTF_WHEEL)`，点击选区下方工具栏后光标停在同一窗口底部输入框/终端格上会滚错窗格；④将 `OcrEngine` 暴露为 `IOcrService` 后，若调用方在 Qt GUI STA 线程调用 `OcrEngine_win.cpp` 的 C++/WinRT `IAsyncOperation::get()`，`RoInitialize(RO_INIT_MULTITHREADED)` 返回 `RPC_E_CHANGED_MODE`，Debug 下直接触发 `WINRT_ASSERT(!is_sta_thread())` 挂起且 Release 存在 STA 封送死锁风险；⑤修改导出类成员布局后在 `build/ci-vs-x64` 只局部编译挑拣测试目标，未重编二进制因旧栈对象 `sizeof` 失配挂死或 `0xc0000409`。
- **反模式**:分片重叠识别只裁单侧接缝；在 1px 亚步长图像配准目标函数上使用无梯度的宽分位数硬截尾；对单 `HWND` 多分区现代应用用 `GA_ROOT` 判定裸发无坐标 `SendInput` 滚轮；在可能处于 COM STA 的线程上直接调用 C++/WinRT 阻塞 `.get()`；或改动导出类头文件成员后在副构建目录只跑挑拣子目标。
- **更优**:重叠分片使用 `kTileHeight = 2800, kTileOverlap = 448`（`step = 2352`），末片短尾锚定满高并结合 `±64 px` 接缝保护带与空间/文本去重，彻底消除 Apple Vision / WinRT 跨分片边界框抖动导致的漏行或重行；2D 条带配准用分层采样 + `horizontalGrad + verticalLumaDiff` 边缘特征与逐行 Huber 截顶损失（`min(rowSad, cap)`）兼顾抗局部动画与 1px 边缘锐利唯一极小值；`SendInput` 仅限光标位于目标 `HWND` 且邻近 ROI 中心时启用，其余统一投递带精确屏幕坐标 `MAKELPARAM(pt.x, pt.y)` 的 `WM_MOUSEWHEEL` 并按 ROI 高度自适应滚轮步幅；WinRT 同步封装检测到 `RoInitialize` 返回 `RPC_E_CHANGED_MODE`（STA）时自动卸载至受控 MTA 工作线程 `join`；云同步元数据变更走 `CASE WHEN sync_state IN (2,3) THEN 1` + 上传收尾 CAS 防并发覆盖；任何导出类头变更后副构建目录必须跑全量构建消除陈旧二进制。

### #109 M1–M3 三端真机审计闭环：FTS5 事务外快照 TOCTOU、Win32 `WM_GETOBJECT` 挂死、macOS 72-DPI 字号混用、长图同步剪贴板阻塞与 `std::function` 自置空 UAF
- **错误**:①`ScreenshotLibraryStore` 的 `updateOcrText`/`setTags` 在事务外调 `recordById` 读快照再整行覆写独立有内容虚表 `screenshots_fts`，并发写时以陈旧字段抹掉另一线程刚提交的 `tags` 或 `ocr_text`；②`UiElementDetector_win.cpp` 仅用 `WM_NULL` 探活，未设 `IUIAutomation2::put_TransactionTimeout` 且未探活 `WM_GETOBJECT`，异进程在 `WM_GETOBJECT` 挂死时 `worker.join()` 阻塞主线程 35s；③`VectorAnnotationDoc.cpp` 物理像素坐标系下文字仍调 `QFont::setPointSize` 且 `QFontMetrics` 未绑定 96-DPI `QImage` 设备，macOS（72 DPI 屏幕 vs 96 DPI `QImage`）包围盒与实际绘制失配；④`PngClipboardExporter::copyRgbaImageToClipboard` 在 GUI 线程同步压缩 `1920×20000` 长图 PNG 阻塞 ~900 ms；⑤测试钩子在 `std::function` 执行体内自赋 `nullptr` 销毁自身捕获表，在 Intel Mac libc++ 下触发堆 UAF `SIGSEGV`；⑥SIMD 强制环境变量实为 `JANUS_FORCE_SIMD_ISA`（非 `JANUS_FORCE_SIMD`）。
- **反模式**:有内容 FTS5 表在事务外读快照回填；无超时上限调用跨进程 `IUIAutomation::ElementFromPoint` 并无条件 `join`；在图像像素坐标系使用依赖系统逻辑 DPI 的 `setPointSize`；GUI 线程同步压缩超大剪贴板 PNG；或在 `std::function` 回调内部自置空。
- **更优**:SQLite WAL 写路径统一用 `BEGIN IMMEDIATE TRANSACTION` 并在同一写锁内用 `INSERT INTO screenshots_fts SELECT ... FROM screenshots WHERE id = ?` 原子同步；UIA 设 `ConnectionTimeout/TransactionTimeout` + `WM_GETOBJECT` 30ms 探活（及时 `ObjectFromLresult` 释放非零返回令牌）+ `shared_ptr` 状态限时析构分离；图像像素坐标标注统一用 `QFont::setPixelSize` + `QImage` 参考设备度量；大图剪贴板用 `QMimeData::retrieveData` 延迟提供 PNG 并由后台单线程池预热编码；回调执行前先拷局部副本并用布尔 `fired` 标志控单次触发。

### #110 双屏/异构多屏截屏适配：Qt 6 Windows 离散逻辑坐标空洞、`WM_DPICHANGED` 跳变、`RECT` 右下开区间跨屏越界与 WGC 4 槽交换链防满池丢帧
- **错误**:①在 Windows `PER_MONITOR_AWARE_V2` 下，Qt 6 各 `QScreen::geometry()` 的 `topLeft()` 采用原生物理像素坐标，而 `size()` 采用逻辑 DIP（如主屏 `3840×2160 @ 175%` 为 `(0,0,2194,1234)`，右侧副屏 `1920×1080 @ 100%` 为 `(3840,0,1920,1080)`，中间存在 `[2194, 3840)` 的 1646 单位逻辑坐标真空带）；直接用单顶层 `QWidget::setGeometry(desktop.geometry)` 铺遮罩会按主屏 DPR 把总宽放大至 `10080 px`、在跨屏移动鼠标触发 `WM_DPICHANGED` 时发生窗口二次缩放跳变，并在副屏出现大片黑洞/裁切偏移、放大镜失灵及副屏裁剪被主屏 `1.75` DPR 强行重采样放大；②将 Win32 半开区间 `RECT` 的右下角 `{rect.right, rect.bottom}` 直接传给 `MonitorFromPoint` 会使主屏最大化窗口（`rect.right == 3840`）命中副屏（`left == 3840`），导致窗口吸附边框错位；同型号双屏仅靠 `QScreen::name()` 匹配可能因 EDID 名称碰撞绑错 `HMONITOR`；③全屏置顶遮罩显示后，`UiElementDetector_win` 直接调 `WindowFromPoint` 命中自身遮罩即提前返回 `false`，导致滚轮子控件探测穿透失效；④`Direct3D11CaptureFramePool::CreateFreeThreaded` 若只配 2 槽且不在 `FrameArrived` 回调内实时排空，空闲期满池会丢弃桌面变更帧，而仅留 2 槽在 `1 帧驻留 + 1 帧回调在途` 时仍会出现 `2 - 1 - 1 = 0` 空闲槽瞬时饥饿（高刷/4K HDR 下约 20% 概率漏掉瞬态窗口变更）。
- **反模式**:在 Windows 多屏下假设 `QScreen::geometry()` 连续并用单一逻辑坐标矩形铺全桌面遮罩；对 Win32 `RECT.right/bottom` 开区间端点调用 `MonitorFromPoint`；在置顶遮罩覆盖下仅用 `WindowFromPoint` 查找底层异进程窗口；或给热驻留 WGC `Direct3D11CaptureFramePool` 配置 `<= 2` 个缓冲槽且不在 `FrameArrived` 中即时回收旧帧。
- **更优**:Windows 截屏后端优先通过 `QNativeInterface::QWindowsScreen::handle()` 精确直绑 `HMONITOR`，同时上报连续物理桌面边界 `rcMonitor`；遮罩在物理虚拟画布模式下用 `SetWindowPos(HWND_TOPMOST, physX, physY, physW, physH)` 覆盖完整物理虚拟桌面，在 `nativeEvent` 中吸收 `WM_DPICHANGED` 并放宽 `WM_GETMINMAXINFO` 跟踪上限，`paintEvent` 以 `scale(1/overlayDpr)` 做 1:1 硬件像素直绘，`cropPhysical` 单屏直拷原生 DPR 子图、跨屏在物理像素空间无缝合成，并锚定所属屏幕做 `physical <-> Qt globalLogical` 双向换算供 `PinWindow` / `ScrollCaptureController`（配合 `QWindow::setScreen` 预绑副屏 DPI）定位；窗口矩形归属统一用 `MonitorFromRect`；`WindowFromPoint` 命中自身进程遮罩时按 Z 序 `EnumWindows` + `ChildWindowFromPointEx` 穿透定位底层窗口并用 MSAA `accHitTest` 取子控件；WGC 热会话使用 **4 槽** `CreateFreeThreaded` 缓冲池配合 `FrameArrived` Ring-of-1 即时置换与 `old.Close()`，保证高刷/4K HDR 与静止 PSR 桌面下零丢帧、零陈旧帧。

### #111 Qt QSS 禁用 `:disabled::menu-arrow` 伪态前置导致按钮正文重影与 `edit_file` 短锚点多处命中
- **错误**:①在 `MainWindowQuickBar.cpp` 使用单行 `if (entry.menu) {` 作为 `edit_file` 的 `Target`，连带命中了紧邻的 `updateModeToolOverflow()` 内同名分支，引用了局部 lambda `sync` 报 `C3861`；②为 `QToolButton::MenuButtonPopup` 分体按钮误加了伪态前置选择器 `QToolButton[...]:disabled::menu-arrow`，Qt QSS 解析器仅接受 `::subcontrol:pseudo-state` 顺序，前置 `:disabled::menu-arrow` 会退化为在 `QToolButton:disabled` 本体居中绘制 `image`，导致禁用态按钮文字「截图」中央叠出第二枚箭头重影（双主题快照复核时抓获）。
- **反模式**:在含多个相似循环的 `.cpp` 文件中用单行条件句做替换锚点；或在 Qt QSS 中将控件伪态写在 `::subcontrol` 之前（`:disabled::menu-arrow`）。
- **更优**:局部编辑 `Target` 必须附带足量上下文行确保文件内唯一；Qt QSS 子控件伪态严格遵循 `Widget::subcontrol:pseudo-state` 语法（如 `::menu-arrow:disabled`），每次改 QSS 后必跑双主题快照核对像素。

### #112 独立窗口捕获融合的遮挡/越界坐标对齐、`PrintWindow` vs `BitBlt` 遮罩自吞、透明 RGBA 贴图双重黑边与 `offscreen` QPA 下 Win32 物理 DPI/UIA 冷加载
- **错误**:①`captureWindowViaPrintWindowFallback` 先调 `BitBlt(..., screenDc, ...)` 再回退 `PrintWindow`，而 `ScreenshotOverlay` 确认完成时尚以 `HWND_TOPMOST` 铺在屏幕上，`BitBlt` 恒返回 `TRUE` 直接把半透明黑遮罩与悬浮工具栏截进窗口图；②吸附被遮挡或部分移出屏幕边缘的顶层窗口并开启 `S`（独立窗口捕获）时，内联 OCR/马赛克仍读冻结遮挡桌面，且越界窗口按裁剪后 `physicalRect.size()` 对称折半平移标注导致 `clipOffset / 2` 像素偏移；③`PinWindow::paintEvent` 对已带 4 通道透明圆角与投影的 RGBA 窗口图仍在 `contentRect()` 内部叠画 5 层半透明黑框阴影与空闲态 1px 白矩形外框；④`UiElementDetectorWin` 工作线程启动即急切 `CoCreateInstance(CUIAutomation8)`（冷加载 `UIAutomationCore.dll` 耗时 ~230 ms 击穿挂死窗口探活预算），且 `QT_QPA_PLATFORM=offscreen` 下进程未置 `PER_MONITOR_AWARE_V2` 导致 200% 4K 屏上 Win32 探针窗口落入虚拟化坐标；⑤替换文件内辅助函数名（`bindTopLevelWidgetToScreenAt`）或新增测试用 `QGuiApplication::clipboard()` 时漏查同文件其余调用点与 `<QClipboard>` 头（第 28 / 95 条复现）。
- **反模式**:在置顶遮罩存活期对 `GetDC(nullptr)` 调 `BitBlt` 充当独立窗口捕获回退；忽略越界窗口 `unclippedRect` 与可见裁剪区之间的 `clipOffset`；在透明 `PinWindow` 的 `contentRect()` 内部不裁剪画填充阴影；在 `WM_NULL` 探活前急切拉起冷 COM `CUIAutomation8`；或重命名文件局部函数前未在整文件搜索全部引用。
- **更优**:窗口句柄回退只走 `PrintWindow(PW_RENDERFULLCONTENT)` 并按 `DWMWA_EXTENDED_FRAME_BOUNDS - GetWindowRect` 裁去隐形缩放边；吸附窗口保留 `unclippedRect` 以 `clipOffset + shadowPad` 精确平移标注，并在像素读取型内联工具（OCR/马赛克/模糊）启用时单次预取复用无遮挡窗口图；`PinWindow` 对 `detectEffectiveAlpha == true` 的 RGBA 图像抑制合成矩形底阴影与空闲白框且按矩形中心/最大重叠绑定所属 `QScreen`；`CUIAutomation8` 延迟到 `!obscuredByOwnWindow && isWindowResponsive` 后惰性创建，并在 `WgcCaptureEngineWin` / UIA 物理探针线程显式置 `PER_MONITOR_AWARE_V2`；重命名任何局部辅助函数前先在同文件搜全引用，新增解引用 Qt 类型必核对顶部 `#include`。

## 2026-12-31 · 主窗口触发截屏 DWM 渐隐白块残留与 DLL 静态单例进程退出 Loader Lock 死锁

### #113 主窗口隐藏触发截屏必须显式关闭 Win32 DWM 过渡动画（`DWMWA_TRANSITIONS_FORCEDISABLED`），且持有 WinRT WGC / 工作线程的 DLL 静态单例必须挂 `qAddPostRoutine` 在 `ExitProcess` 前析构
- **错误**:①从可见的 `MainWindow` 内点击「截图」（`hideOwnerWindow = true`）时，`m_owner->hide()`（`SW_HIDE`）会触发 Windows 10/11 DWM 默认约 `200 ms` 的窗口渐隐过渡动画；`25 ms` 后抓屏正处于动画 ~70% 不透明度帧，导致主窗口 `ImageView` 亮白显示区在截屏底图中央留下一整块半透明白色残影；②`UiKitPlatformRegistry` 在 `janus-ui-kit.dll` 的函数局部 `static` 单例中持有 `Win32ScreenCaptureBackend`（内含 WinRT `Direct3D11CaptureFramePool`/`GraphicsCaptureSession` 与 `UiElementDetectorWin` 后台 COM 线程），进程退出进入 `ExitProcess` 后 Windows 先强杀后台线程并在 NT Loader Lock 下调用 `DLL_PROCESS_DETACH` 析构静态对象，导致 `session.Close()` / 线程回收在 Loader Lock 下永久死锁。
- **反模式**:在 Windows 上对即将立即抓屏的可见宿主窗口裸调 `QWidget::hide()` 而不禁用 DWM 窗口过渡动画；或在动态库静态存储期对象中把 WinRT 会话、D3D11 设备与后台工作线程留到 `main()` 返回后的 `DLL_PROCESS_DETACH` 阶段析构。
- **更优**:宿主隐藏前对宿主、其可见附属顶层子窗口及正在收起的 `QApplication::activePopupWidget()` 置 `DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, TRUE)` 并 `DwmFlush()`，恢复显示后重置为 `FALSE`；所有持有线程、COM/WinRT 会话或 GPU 句柄的 DLL 级服务注册表统一通过 `qAddPostRoutine` 在 `~QCoreApplication()` 阶段（`ExitProcess` 与 Loader Lock 之前）锁外释放。

### #114 Win11 非打包桌面程序 WGC 无黄框权限契约、`Qt::CoarseTimer` 5% 早触发永久泄漏会话与托盘常驻隐式 `show()` 状态同步
- **错误**:①在 Windows 11 非打包（Unpackaged Win32）桌面进程中对 `GraphicsCaptureSession` 调 `IsBorderRequired(false)` 前未先请求 `GraphicsCaptureAccess::RequestAccessAsync(GraphicsCaptureAccessKind::Borderless)`，导致 `put_IsBorderRequired(false)` 抛 `E_ACCESSDENIED` 被 `catch(...)` 静默吞掉，DWM 强制点亮屏幕四周黄色录屏边框；②`grabDesktop()` 拷贝完冻结桌面帧后未关闭活跃 `GraphicsCaptureSession`，且 `Win32ScreenCaptureBackend::scheduleIdleRelease()` 使用默认 `Qt::CoarseTimer`（`±5%` 误差，在 `15250 ms` 上可早触发达 `762 ms`），当定时器在 `14.5 s` 早触发时 `idleElapsedMs() >= 15000` 为假且未重新挂起剩余时间定时器，导致 `GraphicsCaptureSession` 与 DWM 黄框永久残留在屏幕上直至退出进程；③`MainWindow::Impl::enterResidency()` 关闭所有非 `Popup/ToolTip` 顶层窗口误杀桌面置顶 `PinWindow`，且后台截图「在看图器中打开」直接调 `owner->show()` 未清理 `m_resident` 标志会导致下次点击 `×` 被幂等守卫忽略。
- **反模式**:非打包 Win32 程序裸调 `IsBorderRequired(false)` 不请求 `Borderless` 能力且不回读校验；单帧冻结抓屏后长期保留运行态 `GraphicsCaptureSession`；用默认 `Qt::CoarseTimer` 做 `elapsed >= timeout` 单次空闲回收而不处理早触发重排；或在托盘驻留宿主的 `showEvent` 中不兜底同步 `m_resident` 状态。
- **更优**:在受控 MTA 线程单次预请求 `GraphicsCaptureAccess::RequestAccessAsync(GraphicsCaptureAccessKind::Borderless)` 并回读 `!session.IsBorderRequired()`（不支持无框的系统上读帧后立即 `slot.reset()`）；`grabDesktop()` 冻结拷贝完成以及 `finishCapture`/`finishCancelled`/`finishFailed`/滚动截屏收尾时立即 `releaseCaptureSession()` 关闭 `GraphicsCaptureSession`（仅保留轻量 `ID3D11Device` 热缓存）；空闲回收一律使用 `Qt::PreciseTimer` 并在 `elapsed < timeout` 时重排剩余差值；`app/src/main.cpp` 首次启动默认预置 `ui/tray/closeToTray = true`，`PinWindow` 及其伴随工具窗标记 `WA_QuitOnClose=false` + `janusSurvivesTrayResidency=true` 跨托盘驻留存活，`MainWindow::showEvent` 兜底解除隐式驻留态。

## 2027-01-02 · Safari / WebKit 顶部菜单栏消失与伪元素主题变量失步

### #115 Safari `CABackdropLayer` + `clip-path: polygon` 同层遮罩失效、macOS 默认窄窗口 `< 1180px` 菜单栏误隐藏与 WebKit 伪元素 CSS 变量重绘失步
- **错误**:①官网顶栏 `.arch-header-inner.hdr-prism-body` 在同一父容器上叠加 `-webkit-backdrop-filter: blur(20px)`（WebKit `CABackdropLayer`）与 `clip-path: polygon(calc(...))` 八角形遮罩，同时 `html` 设 `overflow-y: scroll` + `.arch-header` 用 `position: sticky`（未与 `<main>` 内 `preserve-3d`/`translateZ` `CATransformLayer` 做 `isolation: isolate` 隔离），在 Safari GPU 合成进程下易触发整条顶栏遮罩丢层不可见；②`@media (max-width: 1179px)` 直接对 `.arch-nav.cyber-nav-track` 设 `display: none` 且无第二行回退，导致 macOS Safari 默认非最大化窗口（通常 `1024px–1150px`）、开启侧边栏或 iPad/iPhone Safari 下整个顶部导航菜单栏完全消失；③将背景拆至 `::before`/`::after` 伪元素并引用 `:root[data-theme="dark"]` CSS 变量后，WebKit 动态切换根属性时不会自动重算仅在伪元素内消费的自定义属性，导致实时点击主题切换后顶栏底色滞留旧主题。
- **反模式**:在同一 DOM 节点（尤其是包含文字与按钮的父容器）上混用 `backdrop-filter` 与 `clip-path: polygon(...)`；在 `1179px` 高阈值直接 `display: none` 隐藏主导航栏而不提供紧凑档与窄屏双行轨道；或仅靠 `:root[data-theme]` 变更期望 WebKit 自动失效重绘 `::before`/`::after` 伪元素背景。
- **更优**:顶栏改用 `position: fixed; z-index: 1000`（`html` 用 `scrollbar-gutter: stable` 替代 `overflow-y: scroll`，`main` 加 `isolation: isolate`），将毛玻璃拆至纯圆角无 `clip-path` 的 `.hdr-prism-shell::before`、八角切角底板拆至 `::after`，保持内容网格与文字按钮零 `clip-path` 祖先；`960px–1179px` 走紧凑单行完整显示 6 项导航，`< 960px` 显式指定 `grid-row: 1 / 2` 转为双行可横向滑动导航轨；对消费主题变量的伪元素补显式 `:root[data-theme="dark"] <selector>::before/::after` 规则强制 WebKit 即时重绘。

## 2027-01-02 · 截屏覆盖层 UI 自动化套件(ScreenshotOverlayUiAutomation)

### #116 在非 void 的辅助函数里用 `QTRY_*` / `QVERIFY`,以及漏包 `<QTest>`
- **错误**:给 UI 自动化套件写 `bool overlayFullyGone(...)` / `QPointer<QWidget> beginRegion(...)` 两个辅助函数,内部用 `QTRY_VERIFY_WITH_TIMEOUT`;宏失败分支是裸 `return;`,MSVC 报一屏 C2561「函数必须返回值」。同一次构建还漏了 `#include <QTest>`,`qWait / mousePress / keyClick` 全部 C2039(第 39 / 52 / 64 条同款,换了个头又犯)。
- **避免**:把 `QTRY_*` / `QVERIFY` 放进有返回值的辅助函数;新建测试文件只凭印象抄 include。
- **更优**:这类辅助函数一律写成 `void`,结果经出参(`QPointer<QWidget>& outOverlay`)带回;新建测试文件第一步先对照同目录既有测试的 include 清单。

### #117 每个 slot 共享的 fixture 计数器被多个 case 累加,以及上一段 case 残留的剪贴板文本让下一段 `QTRY` 假通过
- **错误**:一个 slot 里三个 `{}` case 共用 `init()` 建的假后端,第三个 case 断 `captureWindowCalls == 0`,读到的却是前两个 case 的累计值 1;OCR 场景第二段用 `QTRY` 轮询「Ctrl+A 后剪贴板 == 期望文本」,而第一段留下的同样文本让它在识别完成前立刻通过,随后 Enter 的 `ocrText` 断言挂掉——两处都像产品 Bug,加探针后确认产品路径全对。11 个失败全是测试自身写错,白跑两轮带产品探针的重建。
- **避免**:多 case 共享 fixture 时按绝对值断计数;用剪贴板做异步完成信号时不先清空。
- **更优**:每个 case 开头显式归零计数器(或断言增量);每段轮询剪贴板前先 `clipboard()->clear()`。像素效果类断言要采样在效果可见的位置(马赛克压在纯色带上是无操作,应跨色带边界比整块区域);拖动手柄的期望值按「按下点 + 位移」算而不是手柄中心 + 位移。

### #118 codemode 沙箱没有 Node API(`node:fs` 不可用)
- **错误**:想用 codemode 批量正则改写测试文件,`import("node:fs")` 直接报 `could not load module`。
- **更优**:改文件仍走「Write 写 .py → python 跑」(第 33 / 74 条);codemode 只用来批量调用工具和过滤输出。

## 2027-01-02 · 截屏 UI 自动化套件自审(多屏 / 混合 DPI)

### #119 测试里的坐标镜像必须复刻产品的取整「顺序」,不只是公式
- **错误**:给 `View::toPhys` 写成 `pvTl + qRound(local*d)`,而产品 `localToPhysicalPoint` 是 `qRound(pvTl + local*d)`。单屏原点 (0,0) 时完全一致;副屏原点 (0,-50)、积为 x.5 时 `qRound(-39.5) = -40` 对 `-50 + qRound(10.5) = -39` 差 1 px,跨屏拖拽断言全部错位,一度被当成产品 Bug。`QRect(p1, p2)` 含两端(width = x2-x1+1),而 `normalizedScreenshotRect` 半开(width = x2-x1),同一文件里两种约定混用又错 1 px。
- **避免**:抄产品公式时不连操作数顺序一起抄;用 `QRect(QPoint,QPoint)` 表达「按下点→松开点」。
- **更优**:镜像函数逐字对齐产品实现(含取整位置),并额外断言不变量「往返漂移 ≤ 1 物理像素」而不是只比一个期望值;拖拽矩形统一写成「topLeft = 按下点,bottomRight = 松开点」,期望用 `QRect(a, QSize(b-a))`。

### #120 `QT_SCALE_FACTOR` 让 offscreen 也能跑非 1× DPR —— 此前所有截屏测试的 `m_overlayDpr` 恒为 1
- **错误**:整个仓库没有任何测试让覆盖层的 `devicePixelRatioF() ≠ 1`,`localToPhysicalPoint / physicalToLocalRect / sampleMagnifier` 的 DPR 数学在 CI 里只跑过恒等映射;混合 DPI 桌面恰恰坏在这里。
- **更优**:同一套件注册两个 ctest 条目,第二个 `set_property(TEST … APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_SCALE_FACTOR=set:1.75")`;手动再扫 1.25 / 1.5 / 2 / 2.5 / 3 验证。整数码率时最后一个物理像素对应半逻辑像素(1899/2 = 949.5),`QTest::mouseMove(QPoint)` 发不出,真鼠标可以 —— 包含性断言要允许边缘 1 逻辑像素,不能硬断。

### #121 假桌面必须整体自洽:共享图像生成器改尺寸后,每个 frame 申报的物理尺寸都要跟着核
- **错误**:把单屏假桌面从 400×300 加宽到 1280×800 以容纳 646 px 宽的内联工具条,`makeDesktopImage()` 随之变大,但双屏后端 A 屏仍申报 400×300 —— 产品 `saneDpr` 的兜底 `image.width/geometry.width = 1280/229 = 5.59` 被当成 DPR,断言 `1.75` 挂掉;`makeWindow` 又把逻辑宽高填进 `physW/physH`,吸附 Dialog 截出 69×46 的「逻辑尺寸」图。两处都像产品 Bug,加探针才定位到是 fixture 自相矛盾。
- **避免**:只为「让某个断言过」改一个共享常量而不扫它的全部消费者。
- **更优**:假后端的每个 frame 单独传 `QSize` 构图并断言 `image.size() == physicalGeometry.size()`;窗口 hit rect 的逻辑/物理两组尺寸分开显式传入。

### #122 替换文本里嵌入 `\r\n` 再做 LF→CRLF 转换,文件里留下 `\r\r\n`
- **错误**:patch 脚本的 `new` 字符串里手写 `\r\n`,脚本末尾又 `s.replace("\n", "\r\n")`,两行注释变成 `\r\r\n`;下一轮脚本先 `\r\n→\n` 归一,残留的 `\r` 让锚点匹配失败(报 0 命中)。另外本轮又两次把含 `\\n` 的 Python 塞进 Bash heredoc(第 53 / 75 条)。
- **更优**:patch 脚本开头一律 `.replace("\r\r\n", "\n").replace("\r\n", "\n")`,结尾 `replace("\n","\r\n")` 后断言 `"\r\r\n" not in out`;替换文本永远只写 `\n`;含反斜杠的脚本只走 Write 工具。

### #123 零产品 diff 却有 E2E 由绿变红:先对时间线,再判定是不是 HEAD 自带的契约漂移
- **错误**:`VectorAnnotationJson` 两条 overlay→标注工作台 E2E 在本机失败(等 `annotationDialog` 模态 25 s 后 FAIL,ctest 60 s 超时)。差点当成自己改坏或环境问题。
- **更优**:`build/ci-vs-x64/Testing/Temporary/LastTest.log` 记录该套件最后一次通过是 12-31 10:01,而发布提交 `048ee2f`(12-31 18:10)把 Enter 从 `Annotate` 改成 `Copy`(B4-01)并只更新了 `ScreenshotCaptureTest`,`VectorAnnotationJsonTest` 两条用例仍按旧契约按 Enter 等工作台 —— 是 HEAD 自带的「产品契约改了、测试没跟上」,CI/nightly 在 HEAD 上会红。遇到「我没动产品代码却红了」,先比对最后绿跑时间与最近改产品契约的提交,再 `git show <提交> -- <产品文件>` 找 `-Annotate/+Copy` 这类语义翻转。

## 2027-01-02 · P1-① 覆盖层存活期监听显示器/锁屏变化并安全取消

### #124 同一工作树里有别的会话在并行改代码:先 `git status` 再打补丁,打完只认自己的 hunk
- **错误**:`git diff -- ui-kit/src/ScreenshotCapture.cpp` 里冒出 macOS TCC 权限门(`showCapturePermissionGuidance`、`requestCapturePermission`)等 29 行我从没写过的改动;`git status` 显示 19 个已跟踪文件被改(`UiShellPlatformSpi.h`、`ScreenshotCapture_mac.mm`、`MainWindow*.cpp`…),mtime 集中在 16:46–16:49 —— 用户另一个会话正在同一工作树实现 macOS 录屏权限。差一点把它们当成自己脚本误伤的产物去「修」。
- **避免**:开工时看过一次 diff 为空,就以为整轮都是自己的改动;靠记忆分辨 hunk 归属。
- **更优**:每次 patch 脚本后 `git status --short` + 按关键字把自己的 hunk 与外来 hunk 分开计数;外来改动一律不 revert、不 stash,只在报告里标明「本工作树另含他人未提交改动,验证时已包含在内」;读-改-写脚本一次性读全部文件、末尾统一写回,把覆盖他人写入的窗口压到最短。

### #125 WTS 锁屏消息不能挂在覆盖层 `nativeEvent` 上:滚动长截图阶段覆盖层已析构
- **错误**:契约字面写「覆盖层 nativeEvent 处理 WM_WTSSESSION_CHANGE」,但 `beginScrollCaptureFromOverlay` 后覆盖层被 `close()`,ScrollCaptureController 自己的面板才是顶层窗口 —— 只在覆盖层处理,滚动阶段锁屏就漏掉。
- **更优**:`WTSRegisterSessionNotification` 锚在 **owner 窗口**(覆盖层与滚动两阶段都在)的 HWND 上,用 `QAbstractNativeEventFilter` 进程级接收;过滤器回调里**不能**直接 `finishCancelled`(它会 `removeNativeEventFilter` 并析构过滤器本身,等于在自己调用的栈上释放自己),改为 `QMetaObject::invokeMethod(this, …, Qt::QueuedConnection)` 推到下一轮事件循环。offscreen 没有真 HWND,测试用 `QAbstractEventDispatcher::instance()->filterNativeEvent("windows_generic_MSG", &MSG{…})` 走真实过滤器链验证接线。`wtsapi32` 不在 ui-kit 链接行且 CMake 不在允许改动清单内 → 沿用 `ScreenshotCapture_win.cpp` 的 `GetProcAddress` 先例动态取 `WTSRegisterSessionNotification / WTSUnRegisterSessionNotification`。

### #126 Qt 6.10 没有 `QScreen::devicePixelRatioChanged`
- **错误**:按契约字面去 connect `&QScreen::devicePixelRatioChanged`,编译不过。`QScreen::devicePixelRatio` 是 `Q_PROPERTY`,NOTIFY 是 `physicalDotsPerInchChanged`。
- **更优**:缩放变化 = `geometryChanged`(逻辑尺寸变)+ `physicalDotsPerInchChanged`;两者都接,连同 `QGuiApplication::screenAdded/screenRemoved`。测试里用 `QMetaObject::invokeMethod(screen, "geometryChanged", Q_ARG(QRect, …))` 重发 Qt 自己的信号即可覆盖,进程内没有别的监听者。

### #127 `verify-translations.ps1` 是内容校验,不是 lupdate 逐字比对;lupdate 产物会整份重排
- **错误**:跑 `janus_update_translations` 后 `.ts` 出现 9k 行 diff,差点当成误改回退。
- **更优**:先读脚本再判断 —— 它只查 ≥1000 条、无 unfinished/obsolete、译文非空且无中文、占位符/HTML/CLI 令牌签名一致、术语表、产品源码 `QStringLiteral` 内无中文,并不比对 lupdate 输出。把 HEAD 与工作区各去掉 `<location>`、还原 `&apos;/&quot;` 后 diff,只剩新增条目即为纯序列化差异,按 #69 直接提交 lupdate 产物。lupdate 新增 id 一律 `unfinished`,必须填英文;它还会顺手把别人源码里早已存在却缺译的 id(`看图工作台`)拉进来,也得一起填,否则校验过不了。

### #128 补丁锚点凭「上次读文件」的记忆写,连错四次
- **错误**:`DwmSetWindowAttribute` 那行实际缩进 4 格写成 8 格;`namespace janus::uikit {` 后有空行没算;`&ScreenshotCapture::finishCancelled` 续行 12 格写成 13 格;`g_lastToolbarWidth` 早已被挪到 `kShadowPad` 旁边。四次都是脚本断言拦下、零写入,但每次白跑一轮。
- **更优**:写脚本前用 `grep -n -A3 '<锚点片段>' 文件 | cat -A` 现场取精确文本(缩进、空行、`^M`),不从早先 read 的印象抄。

## 2027-01-02 · P1-③ 覆盖层 chrome 按所在显示器缩放

### #129 `QTest::mouseMove(QWidget*)` 在没按着键时根本不向控件发事件,只 `QCursor::setPos` + `processEvents()`
- **错误**:双屏假后端下把光标移到副屏某点再按 `C`,期望放大镜取到标记色,却在不同缩放率下分别拿到主屏带 0 的颜色、副屏底色、空串 —— 先后猜成「负 global y 不投递」「floor/round 漂移」,各改一轮都没中。
- **避免**:把 `QTest::mouseMove` 当成「一定会触发 `mouseMoveEvent`」;拖拽能过是因为按着键时 QTest 走的是直接 `qApp->notify`,于是误以为所有 move 都直接投递。
- **更优**:读 `qtestmouse.h`:无按键的 Move 只 `QCursor::setPos(mapToGlobal(pos))` 后 `return`,由平台合成,offscreen 的屏幕只有 800×600/dpr,窗口外的点永远不到控件。需要无抓取的 move 时自己构造 `QMouseEvent` + `QSpontaneKeyEvent::setSpontaneous` + `QApplication::sendEvent`(即 QTest 按键时的那条路);坐标用 1.25…3 全能整除的物理点(如 2520、840),`floor(cursor·dpr)` 才不差 1 px。

### #130 `saneDpr` 取「申报值与 实测值 的较大者」:假显示器逻辑尺寸不能恰好等于物理/缩放
- **错误**:把 175% 主屏的 Qt 逻辑尺寸写成 1097×617(1920/1.75 向下取整),1920/1097 = 1.7502 > 1.75,产品 `saneDpr` 正确地取了 1.7504,而断言写死 `== 1.75`。
- **更优**:假帧的逻辑尺寸取使 `phys/log <= dpr` 成立的整数(1098×618),或断言 `qAbs(dpr-1.75) < 0.01` 并说明这是 `saneDpr` 的设计。混合 DPI 的假桌面尺寸要真实(175% 主屏 400×300 连工具条都放不下,「fits 所在屏」断言永远不成立)。

### #131 契约里的「物理高度相等」在混合 DPI 下就是 Bug 本身
- **错误**:`scenarioDualMonitorChromeIsLaidOutInOverlayDpiNotMonitorDpi` 的正向版本若断言两屏工具条**设备像素**高度相等,等于要求 100% 副屏上出现 1.75 倍大的工具条 —— 正是要修的缺陷。
- **更优**:不变量写成「表观尺寸相等」:`设备像素 / 所在屏 DPR ≈ 36`(两屏),再各加「放进所在屏的逻辑宽度」。提交证据时把这一句写明,审计者不会把 63 ≠ 36 当成失败。

### #132 并行会话锁住 `bin/Release` 里的 DLL,构建报 MSB3073 但 `grep error` 只剩一行,误以为已重编
- **错误**:`janus-core` 的 post-build `copy_if_different` 因 `zstd.dll`/`Qt6Sql.dll` 被另一个会话的进程占用而失败,`tUiKitSuite.exe` 没重编;按惯例只看 `vcxproj ->` 与 `error` 行就开跑,结果与上一轮一模一样,白扫一遍。
- **避免**:多目标构建时只 grep `tUiKitSuite.vcxproj ->`;把「测试结果完全没变」当成「修复无效」。
- **更优**:构建后看 `tUiKitSuite.exe` 的 mtime 是否更新;遇到 MSB3073 等 5 秒重试一次(锁通常是瞬态的),不要按映像名杀进程(第 70 条)。

### #133 `replace_function` 用「签名到下一个顶格 `}`」替换,本想「在函数前插入」却把原函数体吞了
- **错误**:想在新场景里插到 `scenarioOverlayBindsToLargestOverlapScreen` 之前,却用 `replace_function(sig, 新场景 + sig)`,原函数体被整段删掉,后续锚点全部 0 命中(好在写盘在末尾,文件没动)。
- **更优**:插入用 `s.replace(sig, new + sig)`;`replace_function` 只用于真正整体替换,且替换后立刻 `grep` 一下被替换函数的下一个锚点是否还在。

## 2027-01-02 · P1 审计驳回返工

### #134 新链路的自动化测试要打到用户可见的最后一环,不能停在信号发出处
- **错误**:① 的测试在 `ScreenshotCapture::cancelNotice` 处就断言完毕;`ScreenshotSession` 的转发与 `ScreenshotPlugin` 里 `connect → hostUi()->showStatusMessage` 这唯一面向用户的一环只靠肉眼检查,被独立审计驳回「每项都有对应自动化测试」。
- **避免**:把「信号发出了」等同于「用户看到了」;跨层(connect 到另一个模块的服务接口)的接线默认靠 code review。
- **更优**:沿链路走到宿主侧可观察点再断言:`tests/ScreenshotPluginTest.cpp` 已有 `ScreenshotPluginTestAccess::deliverFailed` + `FakeHostUiService::statusMessages` 的模式,照样加 `deliverCancelNotice` / `deliverCancelled`,正向断言状态栏文案、负向断言用户 Esc 不产生提示。

### #135 把「缺陷钉子」测试翻成正向时,头注释也要一起翻
- **错误**:`scenarioDualMonitorChromeIsLaidOutInOverlayDpiNotMonitorDpi` 的函数体已改为断言修复后的不变量,顶部仍写着「KNOWN LIMITATION … pins the current behaviour so a fix flips it」,自相矛盾,审计一眼看出。
- **避免**:只改正文不改说明;`grep` 一下旧措辞(KNOWN LIMITATION / pins / 未修复)是否还留在文件里。

### #136 直接裸跑测试 exe 看到「2 failed」先别慌,先补 ctest 的环境再判定
- **错误**:`tScreenshotPluginTests.exe` 不带 `QT_QPA_PLATFORM=offscreen / QT_QPA_FONTDIR / QT_PLUGIN_PATH` 直接跑,`copyAndSave…` 与 `importCapture…` 报「Compared QImages differ」,差点当成新用例引入的回归。
- **更优**:第 65 条的翻版 —— 判定前用 ctest 同款环境重跑一次(`--suite ScreenshotPlugin` 11/11 全过),把两个失败用例名记下来,确认不在本次改动范围内。

## 2027-01-02 · macOS 全量体验修复与原生 Cocoa UI 自动化

### #124 取证根因地图必须对照实际 Qt 版本源码逐项核实
- **错误**:根因地图断言「裸调 startSystemMove 在 Cocoa 不工作」;Qt 6.10 的 QCocoaWindow::startSystemMove 已实现 performWindowDragWithEvent。真实缺陷是:事件过滤器未消费事件、BrandBadge 子 QLabel 吞按压、合成事件无坐标兜底、QWindow::setFlags 绕过 QWidget 缓存失步。
- **更优**:修复前先读 C:/Qt/6.10.1/Src 对应实现;拖拽控制器按「beginSystemMove → startSystemMove → globalPosition 差值手动兜底」三级链路,合成事件可确定性驱动。

### #125 App 级 QSS 使 qApp->style() 变成 QStyleSheetStyle 代理(objectName 为空)
- **错误**:测试与 --self-ui-smoke 直接断言 style()->objectName()=="fusion" 全挂;QStyleSheetStyle::baseStyle() 是私有头且符号未导出,链接失败。
- **更优**:临时 qApp->setStyleSheet("") 露出基础样式审计后恢复;不要链接私有样式类。

### #126 macOS 原生 NSMenu 跟踪循环吞合成 Qt 事件
- **错误**:点击分体按钮箭头进入原生菜单模态跟踪,QTest 事件关不掉 → 用例挂死;CGEventPost 需要辅助功能 TCC,Intel SSH 上静默失败。
- **更优**:QTimer + [NSApp postEvent:] 注入原生 Escape(进程内,无需 TCC);路由断言用 aboutToShow 信号 + 菜单 action 列表,不依赖菜单可见态。

### #127 dmgbuild 第三位置参数是 settings_file 不是 settings
- **错误**:dict 按位置传入被当文件路径 → endswith AttributeError → 回退裸 hdiutil(无 .DS_Store/背景)。
- **更优**:settings= 关键字传参。dmgbuild 写现代 Finder 记录 icvl/pBBk(书签)而非旧式 vstl/BKGD;背景是根目录 .background.tiff(Retina 双图)而非 .background/*.png;E2E 断言需兼容两种约定。

### #128 create-dmg 会删除源目录 .DS_Store
- **错误**:预生成 .DS_Store + create-dmg 路线根本不可行(create-dmg L424-426 显式 rm)。
- **更优**:dmgbuild(ds_store/mac_alias,BSD,活跃维护)全头屏确定性布局;SSH/CI/Aqua 产物一致。

### #129 自定义前缀 Homebrew 是 Tier 3,brew install/reinstall 全失败
- **错误**:「janus-deps is not a valid keg」;brew 路线在这些机器上不可用。
- **更优**:ninja 用 GitHub releases 官方二进制;三方库用 scripts/rebuild-macos-deps-minos13.sh 源码 13.0 重建并原位替换 Cellar dylib(保留 install_name + ad-hoc 重签)。autotools 链需自建 m4→autoconf→automake→libtool(macOS 自带 m4 太旧);ACLOCAL_PATH 指向 pkg.m4。

### #130 x265 源在 GitHub Multicorewareinc 镜像,不在 bitbucket
- **错误**:bitbucket 标签只到 4.2(X265_BUILD 216);用 4.2 构建替换 homebrew 4.4 的 libx265.224.dylib → 导出符号不匹配 → libheif 及所有消费者 dyld abort(OcrPluginUi 崩溃)。
- **更优**:homebrew formula 的 url 指向 github.com/Multicorewareinc/x265 releases;替换 dylib 后必须 nm -gU 验证导出符号(x265_api_get_224)。

### #131 macOS 字号缩放不得破坏 pointSizeF 契约
- **错误**:把 mac app 字体钉死 13px 基准 → MainWindowFontScaleTest「进程原始点字号×percent」断言失败(offscreen 默认 9pt)。
- **更优**:部件像素一致由全局 QSS 13px 基准保证;app 字体保持跨平台点字号缩放契约;72-DPI 修复点在 QSS + 像素感知相对缩放器,不改 app 字体口径。

### #132 早退路径必须复刻正常退出的 teardown 顺序
- **错误**:--self-ui-smoke 提前 return 跳过 browser.reset()/pluginMgr.unloadAll(),插件析构晚于 MainWindow 销毁 → WatermarkPlugin::shutdown 访问悬空父窗 SIGSEGV。
- **更优**:任何早退都复刻 main末尾的显式卸载顺序(插件须在宿主窗口存活时卸载)。

### #133 SSH codesign errSecInternalComponent = 钥匙串 ACL 无法弹窗
- **错误**:非交互 SSH 无法解锁 login keychain 私钥分区列表,签名必败。
- **更优**:scripts/sign-notarize-macos.sh 供用户在本机 Terminal 执行(security unlock-keychain + set-key-partition-list);公证本身走 App Store Connect API key,不依赖钥匙串。

### #134 Qt imageformats 插件缺失造成整片「业务失败」假象
- **错误**:ARM Qt 未装 qtimageformats → tiff/webp 不可写 → QuickSaver/SafeSaver/ConvertEngine/DeepPipelineE2E/AnimationProbe/MainWindowAnimation/ConvertPluginUi 全挂,像业务回归。
- **更优**:诊断业务失败前先查 Qt 插件清单;同版本 universal 插件可从另一台机器直接拷贝。

### #135 venv python 抢 PATH 使 pip --user 包「消失」
- **错误**:~/.ashterm-tools/bin 的 venv python3 看不到系统 python 的 user-site → dmgbuild import 失败 → DMG 静默回退。
- **更优**:build-dmg.sh 解析 DMG_PYTHON:当前 python3 不能 import dmgbuild 时回退 /usr/bin/python3。

### #136 HEAD 自带契约漂移(按红线原样保留并报告)
- 048ee2f 把插件连接 captured→captureRequested,MainWindowUnsavedTest 仍 emit captured;TranslationManagerTest 期望的 id 早已从产品移除;VectorAnnotationJson 的 Enter 契约(#123)。三者在 Windows/ARM/Intel 均失败,与本次改动无关,保留不篡改。

### #137 `notarytool submit` JSON 不含 `statusCode`、`set-key-partition-list -k ""` 空口令失败与 Windows `ssh` 32KB 命令行上限
- **错误**:①`notarize_and_staple()` 仅从 `notarytool submit --output-format json` 输出读取 `statusCode`，但 Apple 在 `status=="Rejected"` 时仅返回 `{"id","message","status"}`，`statusCode: 7000` 与 `issues` 仅存在于 `notarytool log <id>` JSON 中，导致误落入 `exit 5` 中断构建；②`sign-notarize-macos.sh` 对密码保护的 `login.keychain-db` 传 `set-key-partition-list -k ""` 空口令必败且只签本机 `x64` 漏掉 `arm64`；③Windows PowerShell 将 775 行脚本转 Base64 拼入 `ssh.exe "echo '...' ..."` 参数串触发 Win32 `CreateProcess` 32,767 字符上限失败。
- **反模式**:仅解析 `notarytool submit` 输出判断失败原因；对非空密码钥匙串传 `-k ""`；在 Windows 下把 >20 KB 的文件内容拼进 `ssh.exe` 命令行参数。
- **更优**:凡 `status != "Accepted"` 且拿到 `id` 时必先调 `xcrun notarytool log <id>` 合并 `statusCode` 与 `issues`；交互签名脚本一次 `read -r -s` 读取密码同时传给 `unlock-keychain -p` 与 `set-key-partition-list -k` 并自动纳入已暂存的跨架构 `build/macos-arm64-staged`；Windows 传大脚本一律先写 LF 临时文件走 `scp` 或标准输入管道。
