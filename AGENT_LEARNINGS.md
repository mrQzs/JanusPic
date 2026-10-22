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
