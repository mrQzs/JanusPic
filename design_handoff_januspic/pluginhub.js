/* ============================================================
   JanusPic · 插件中心 — 交互
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  /* ---------- 已安装插件 ---------- */
  // kind: view(青) / edit(品红) / core(灰)
  const INSTALLED = [
    { tier: 'Tier 0 · 体验', id: 'P01', name: '排序筛选', ic: 'i-sort', kind: 'view', ver: '2.1.0', st: 'on',
      author: 'JanusPic 官方', desc: '缩略图栏内嵌排序 / 降序 / 筛选',
      long: '在缩略图栏直接按名称、日期、大小、尺寸、评分排序与降序,并支持按格式 / 收藏 / 标签快速筛选。', dl: '内置', rate: null,
      perm: ['读取文件夹元数据'], log: '2.1.0 · 新增按 EXIF 拍摄时间排序;修复 RAW 缩略图排序错位。' },
    { tier: 'Tier 0 · 体验', id: 'P02', name: '收藏', ic: 'i-favorite', kind: 'view', ver: '1.4.2', st: 'on',
      author: 'JanusPic 官方', desc: '收藏 / 收藏夹 · 列表导出与移除',
      long: '为图片加星标并归入收藏集,支持多收藏集、列表导出与一键放映收藏。', dl: '内置', rate: null,
      perm: ['读写收藏数据库'], log: '1.4.2 · 收藏集支持拖拽排序。' },
    { tier: 'Tier 0 · 体验', id: 'P08', name: '快捷键自定义', ic: 'i-settings', kind: 'view', ver: '1.0.3', st: 'on',
      author: 'JanusPic 官方', desc: '命令 × 快捷键 · 冲突检测 · 预设导入导出',
      long: '将任意命令重新绑定到快捷键,自动检测冲突,并可导入 / 导出预设。', dl: '内置', rate: null,
      perm: ['读写偏好设置'], log: '1.0.3 · 新增 Photoshop / ACDSee 预设。' },
    { tier: 'Tier 0 · 体验', id: 'P21', name: '全屏放大镜', ic: 'i-magnifier', kind: 'view', ver: '1.2.0', st: 'on',
      author: 'JanusPic 官方', desc: '跟随鼠标浮窗 · 圆 / 方',
      long: '全屏看图时跟随鼠标的放大浮窗,可切换圆 / 方形与放大倍率。', dl: '内置', rate: null,
      perm: [], log: '1.2.0 · 支持像素网格模式。' },

    { tier: 'Tier 1 · 编辑基础', id: 'P11', name: '几何变换', ic: 'i-crop', kind: 'edit', ver: '3.0.1', st: 'on',
      author: 'JanusPic 官方', desc: '旋转 / 翻转 / 裁剪 / 无损旋转 JPEG',
      long: '画布圈选裁剪、任意角度旋转、水平 / 垂直翻转,并支持 JPEG 无损旋转。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)'], log: '3.0.1 · 裁剪比例预设可自定义。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P12', name: '缩放', ic: 'i-resize', kind: 'edit', ver: '2.2.0', st: 'on',
      author: 'JanusPic 官方', desc: '像素 / 比例 · 重采样算法 · DPI',
      long: '按像素或百分比缩放,提供 Lanczos / 双三次等重采样算法与 DPI 设置。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)'], log: '2.2.0 · 新增 Lanczos3 重采样。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P13', name: '调色', ic: 'i-adjust', kind: 'edit', ver: '2.5.0', st: 'on', upd: '2.6.0',
      author: 'JanusPic 官方', desc: '8 滑杆 · 分通道直方图 · 预设',
      long: '亮度 / 对比 / 饱和度 / 色温等 8 项滑杆调整,分通道直方图实时反馈,可存为预设。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)'], log: '2.6.0 · 新增 HSL 分区调整与曲线工具。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P14', name: '自动增强', ic: 'i-enhance', kind: 'edit', ver: '1.1.0', st: 'on',
      author: 'JanusPic 官方', desc: '灰世界白平衡 · Retinex / CLAHE',
      long: '一键自动白平衡与对比增强,内置 Retinex 与 CLAHE 两种算法。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)'], log: '1.1.0 · 增强强度可调。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P15', name: '马赛克', ic: 'i-mosaic', kind: 'edit', ver: '1.3.0', st: 'on',
      author: 'JanusPic 官方', desc: '像素块 / 高斯模糊 / 黑块（框选）',
      long: '框选区域应用像素块、高斯模糊或纯黑遮挡,适合隐私打码。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)'], log: '1.3.0 · 支持多区域累加。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P16', name: '水印', ic: 'i-watermark', kind: 'edit', ver: '2.0.0', st: 'on',
      author: 'JanusPic 官方', desc: '文字 · 九宫格 · 平铺 · 描边阴影',
      long: '添加文字水印,支持九宫格定位、平铺、描边与阴影,可保存模板。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)'], log: '2.0.0 · 新增图片水印与批量套用。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P17', name: '画笔标注', ic: 'i-annotate', kind: 'edit', ver: '0.9.0', st: 'off', beta: 1,
      author: '社区 · inkmark', desc: '矩形 / 椭圆 / 箭头 / 直线 / 文字',
      long: '在画布上绘制矩形、椭圆、箭头、直线与文字标注,用于截图圈重点。仍处于 Beta。', dl: '14.2k', rate: 4.7,
      perm: ['修改显示图(非破坏)', '读写剪贴板'], log: '0.9.0 · Beta:基础形状与文字。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P18', name: '加边框', ic: 'i-border', kind: 'edit', ver: '1.5.0', st: 'on',
      author: 'JanusPic 官方', desc: '四边宽度 · 填充 · EXIF 嵌底',
      long: '为图片添加四边边框,可设置颜色填充与 EXIF 参数嵌底卡片。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)', '读取 EXIF'], log: '1.5.0 · 新增多种 EXIF 嵌底版式。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P19', name: '滤镜库', ic: 'i-filter', kind: 'edit', ver: '2.4.1', st: 'on', upd: '2.5.0',
      author: 'JanusPic 官方', desc: '滤镜栅格 · 强度 · .cube LUT 导入',
      long: '内置滤镜栅格预览与强度调节,并支持导入 .cube LUT 文件。', dl: '内置', rate: null,
      perm: ['修改显示图(非破坏)', '读取本地 LUT 文件'], log: '2.5.0 · 新增 12 款胶片 LUT,LUT 缓存提速。' },
    { tier: 'Tier 1 · 编辑基础', id: 'P20', name: '红眼消除', ic: 'i-redeye', kind: 'edit', ver: '1.0.0', st: 'err',
      author: '社区 · viseyes', desc: '框选眼睛 · 自动定位瞳孔',
      long: '框选眼部区域自动定位并消除红眼。当前版本与主程序 1.0 不兼容,加载失败。', dl: '6.1k', rate: 4.1,
      perm: ['修改显示图(非破坏)'], log: '1.0.0 · ⚠ 与主程序 API 不兼容,等待作者更新。' },
  ];

  /* ---------- 市场插件 ---------- */
  const MARKET = [
    { id: 'M-cutout', name: 'AI 抠图去背景', ic: 'i-enhance', kind: 'edit', cat: 'mkt-edit', feature: 1,
      author: '社区 · clipmagic', official: 0, rate: 4.6, dl: '22.4k', ver: '1.3.0',
      desc: '本地运行的智能主体分割,一键移除或替换背景,支持发丝级边缘。',
      long: '基于本地神经网络的主体分割模型,无需联网即可一键抠出人物 / 产品 / 动物主体,移除或替换为纯色 / 透明 / 自定义背景,边缘自动羽化并保留发丝细节。',
      perm: ['修改显示图(非破坏)', '使用本地 GPU 推理', '下载模型文件(约 86 MB)'] },
    { id: 'M-rename', name: '批量重命名', ic: 'i-type', kind: 'view', cat: 'mkt-batch',
      author: 'JanusPic 官方', official: 1, rate: 4.8, dl: '12.0k', ver: '2.0.1',
      desc: '基于序号、EXIF、模板的批量重命名,实时预览,可撤销。',
      long: '用占位符模板({name} {date} {seq} {camera} 等)对整组文件批量重命名,改名前后实时对照预览,一次操作可整体撤销。',
      perm: ['读写文件名'] },
    { id: 'M-convert', name: '批量格式转换', ic: 'i-resize', kind: 'view', cat: 'mkt-batch',
      author: 'JanusPic 官方', official: 1, rate: 4.7, dl: '9.8k', ver: '1.6.0',
      desc: '队列式批量转码 + 缩放 + 压缩,带进度与失败重试。',
      long: '将整个文件夹批量转换为 JPEG / PNG / WebP / AVIF,并可同时缩放与设定质量;任务以队列执行,显示进度并支持失败重试。',
      perm: ['读取源文件', '写入目标文件夹'] },
    { id: 'M-heic', name: 'HEIC / AVIF 编解码', ic: 'i-image', kind: 'view', cat: 'mkt-format',
      author: 'JanusPic 官方', official: 1, rate: 4.9, dl: '30.1k', ver: '3.2.0',
      desc: '为 iPhone HEIC 与新一代 AVIF 提供原生解码与导出。',
      long: '补全对 Apple HEIC / HEIF 与 AVIF 的解码与导出支持,含动态照片首帧提取,解码走硬件加速。',
      perm: ['注册文件格式处理器'] },
    { id: 'M-psd', name: 'PSD 图层预览', ic: 'i-image', kind: 'view', cat: 'mkt-format',
      author: '社区 · layerpeek', official: 0, rate: 4.5, dl: '7.3k', ver: '1.1.0',
      desc: '只读打开 PSD / PSB,浏览图层并导出合成图。',
      long: '无需 Photoshop 即可打开 PSD / PSB,查看图层结构、显隐单层,并导出合成 PNG。仅读取,不修改源文件。',
      perm: ['读取 PSD 文件'] },
    { id: 'M-histogram', name: '直方图与波形', ic: 'i-histogram', kind: 'edit', cat: 'mkt-edit',
      author: '社区 · scopekit', official: 0, rate: 4.4, dl: '5.2k', ver: '1.0.4',
      desc: '专业级直方图 / 波形 / 矢量示波器浮窗。',
      long: '为调色提供 RGB 直方图、亮度波形与矢量示波器浮窗,实时跟随当前显示图更新。',
      perm: ['读取显示图像素'] },
    { id: 'M-annotate2', name: '截图标注增强', ic: 'i-annotate', kind: 'edit', cat: 'mkt-edit',
      author: '社区 · inkmark', official: 0, rate: 4.7, dl: '14.2k', ver: '1.2.0',
      desc: '箭头 / 序号 / 马克笔 / 模糊 + 一键复制到剪贴板。',
      long: '在画布叠加箭头、序号标记、马克笔、聚光与局部模糊,标注完成可一键复制到剪贴板或保存。',
      perm: ['修改显示图(非破坏)', '读写剪贴板'] },
    { id: 'M-palette', name: '色板提取', ic: 'i-pick', kind: 'view', cat: 'mkt-experience',
      author: '社区 · huegrab', official: 0, rate: 4.3, dl: '3.2k', ver: '1.0.2',
      desc: '从图片提取主色板,导出为 HEX / ASE / CSS。',
      long: '对当前图片做主色聚类,生成 5–10 色色板,可复制 HEX 或导出 Adobe ASE / CSS 变量。',
      perm: ['读取显示图像素'] },
    { id: 'M-slide', name: '幻灯片放映 Pro', ic: 'i-fullscreen', kind: 'view', cat: 'mkt-experience',
      author: '社区 · showtime', official: 0, rate: 4.6, dl: '8.0k', ver: '2.1.0',
      desc: '转场效果、背景音乐与 Ken Burns 平移缩放。',
      long: '增强幻灯片放映:多种转场、背景音乐、Ken Burns 平移缩放,并可导出为视频。',
      perm: ['读取文件夹', '播放音频'] },
    { id: 'M-upload', name: '上传到图床', ic: 'i-upload', kind: 'view', cat: 'mkt-external',
      author: '社区 · pushpic', official: 0, rate: 4.2, dl: '6.4k', ver: '1.4.0',
      desc: '一键上传到主流图床,返回直链与 Markdown。',
      long: '将当前图片上传到常见图床服务,自动回填直链、HTML 与 Markdown,可配置多个图床账户。',
      perm: ['访问网络', '读取本地文件', '存储访问令牌'] },
    { id: 'M-cloud', name: '同步到云相册', ic: 'i-folder', kind: 'view', cat: 'mkt-external',
      author: '社区 · cloudsync', official: 0, rate: 4.5, dl: '11.0k', ver: '2.0.0',
      desc: '增量同步本地文件夹到云相册,断点续传。',
      long: '将本地文件夹增量同步到云相册,支持断点续传与冲突合并,后台静默运行。',
      perm: ['访问网络', '读取本地文件夹', '存储访问令牌'] },
    { id: 'M-exif', name: 'EXIF 批量编辑', ic: 'i-info', kind: 'view', cat: 'mkt-batch',
      author: '社区 · metaforge', official: 0, rate: 4.4, dl: '4.0k', ver: '1.1.1',
      desc: '批量改写拍摄时间、版权、GPS 与关键字。',
      long: '对整组文件批量改写 / 清除拍摄时间、作者版权、GPS 坐标与关键字标签,操作前可预览差异。',
      perm: ['读写文件 EXIF'] },
  ];

  const CAT_LABEL = {
    'mkt-experience': '体验增强', 'mkt-edit': '编辑工具', 'mkt-format': '格式支持',
    'mkt-batch': '批处理', 'mkt-external': '外部集成',
  };
  const installedIds = new Set(); // 市场中已安装

  /* ---------- 渲染:已安装行 ---------- */
  function rowHTML(p) {
    const off = p.st !== 'on';
    let badges = '';
    if (p.upd) badges += `<span class="tag-up"><svg class="i" style="width:11px;height:11px"><use href="#i-download"></use></svg>${p.upd}</span>`;
    if (p.beta) badges += `<span class="tag-beta">Beta</span>`;
    const STMAP = { on: ['st-on', '已启用'], off: ['st-off', '已禁用'], err: ['st-err', '加载失败'] };
    const [scls, slbl] = STMAP[p.st];
    return `<div class="plug-row ${off ? 'off' : ''}" data-pid="${p.id}">
      <div class="plug-ic ${p.kind}"><svg class="i"><use href="#${p.ic}"></use></svg></div>
      <div class="plug-main">
        <div class="plug-name">${p.name}<span class="plug-id">${p.id}</span><span class="plug-ver">v${p.ver}</span>${badges}</div>
        <div class="plug-desc">${p.desc}</div>
      </div>
      <div class="plug-status ${scls}"><span class="d"></span>${slbl}</div>
      ${p.st === 'err' ? `<div style="width:40px"></div>` : `<div class="switch ${p.st === 'on' ? 'on' : ''}" data-sw data-pid="${p.id}"></div>`}
      <div class="plug-chev"><svg class="i"><use href="#i-chevron-down"></use></svg></div>
    </div>`;
  }
  function listByTiers(items) {
    const tiers = {};
    items.forEach(p => { (tiers[p.tier] = tiers[p.tier] || []).push(p); });
    let h = '';
    for (const t in tiers) {
      h += `<div class="tier-t">${t}<span class="ln"></span></div>`;
      h += tiers[t].map(rowHTML).join('');
    }
    return h || `<div style="padding:40px;text-align:center;color:var(--text-faint)">没有符合条件的插件</div>`;
  }

  /* ---------- 渲染:市场卡片 ---------- */
  function cardHTML(p) {
    const done = installedIds.has(p.id);
    return `<div class="mcard" data-mid="${p.id}">
      <div class="mc-top">
        <div class="mc-ic ${p.kind}"><svg class="i"><use href="#${p.ic}"></use></svg></div>
        <div style="min-width:0;flex:1">
          <div class="mc-name">${p.name}</div>
          <div class="mc-author">${p.official ? '<span class="off">✓ 官方</span> · ' : ''}${p.author}</div>
        </div>
      </div>
      <div class="mc-desc">${p.desc}</div>
      <div class="mc-foot">
        <span class="mc-stat rate"><svg class="i"><use href="#i-favorite-on"></use></svg>${p.rate}</span>
        <span class="mc-stat"><svg class="i"><use href="#i-download"></use></svg>${p.dl}</span>
        <span class="sp"></span>
        <button class="mc-install ${done ? 'done' : ''}" data-install="${p.id}">${done ? '已安装' : '安装'}</button>
      </div>
    </div>`;
  }
  function gridOf(items) {
    return `<div class="mkt-grid">${items.map(cardHTML).join('')}</div>`;
  }

  /* ---------- 视图 ---------- */
  const TOOLS = (title, sub, extra = '') =>
    `<div class="hub-tools"><div><div class="ht-title">${title}</div>${sub ? `<div class="ht-sub">${sub}</div>` : ''}</div><div class="sp"></div>${extra}</div>`;

  function render(view) {
    const main = $('#hubMain');
    main.scrollTop = 0;
    if (view === 'installed') {
      main.innerHTML = TOOLS('全部已安装', `${INSTALLED.length} 个插件 · 来自官方与社区`,
        `<button class="minibtn ghost"><svg class="i"><use href="#i-folder"></use></svg>插件目录</button>`)
        + `<div class="market-pad" style="padding:0 0 22px">${listByTiers(INSTALLED)}</div>`;
    } else if (view === 'enabled') {
      main.innerHTML = TOOLS('已启用', '当前生效的插件')
        + `<div class="market-pad" style="padding:0 0 22px">${listByTiers(INSTALLED.filter(p => p.st === 'on'))}</div>`;
    } else if (view === 'disabled') {
      main.innerHTML = TOOLS('已禁用 / 异常', '已关闭或加载失败的插件')
        + `<div class="market-pad" style="padding:0 0 22px">${listByTiers(INSTALLED.filter(p => p.st !== 'on'))}</div>`;
    } else if (view === 'updates') {
      const ups = INSTALLED.filter(p => p.upd);
      main.innerHTML = TOOLS('可更新', `${ups.length} 个插件有新版本`,
        `<button class="minibtn accent" id="updateAll"><svg class="i"><use href="#i-download"></use></svg>全部更新</button>`)
        + `<div class="update-banner"><div class="ub-ic"><svg class="i"><use href="#i-download"></use></svg></div>
            <div class="ub-t"><b>有 ${ups.length} 个更新可用</b><div>更新会替换显示组件,不影响已编辑结果与原文件。</div></div></div>`
        + `<div class="market-pad" style="padding:6px 0 22px">${listByTiers(ups)}</div>`;
    } else if (view === 'featured') {
      const f = MARKET.find(m => m.feature);
      const picks = MARKET.filter(m => ['M-rename', 'M-heic', 'M-histogram', 'M-slide', 'M-convert', 'M-palette'].includes(m.id));
      main.innerHTML = TOOLS('插件市场', '精选 · 来自官方与社区')
        + `<div class="market-pad">
            <div class="feature" data-mid="${f.id}">
              <div class="ft-ic"><svg class="i"><use href="#${f.ic}"></use></svg></div>
              <div class="ft-main">
                <div class="ft-eyebrow">本周精选</div>
                <div class="ft-name">${f.name}</div>
                <div class="ft-desc">${f.long}</div>
                <div class="ft-row">
                  <button class="minibtn accent" data-install="${f.id}">${installedIds.has(f.id) ? '已安装' : '安装插件'}</button>
                  <span class="ft-meta rate"><svg class="i"><use href="#i-favorite-on"></use></svg>${f.rate}</span>
                  <span class="ft-meta"><svg class="i"><use href="#i-download"></use></svg>${f.dl} 次安装</span>
                </div>
              </div>
            </div>
            <div class="mkt-cat-t">热门推荐</div>
            ${gridOf(picks)}
          </div>`;
    } else if (view.startsWith('mkt-')) {
      const items = MARKET.filter(m => m.cat === view);
      main.innerHTML = TOOLS(CAT_LABEL[view], `${items.length} 个插件`)
        + `<div class="market-pad">${gridOf(items)}</div>`;
    }
    $$('#hubNav .navitem').forEach(n => n.classList.toggle('on', n.dataset.v === view));
    $$('.demo .pbtn[data-v]').forEach(b => b.classList.toggle('on', b.dataset.v === view));
    applySearch();
  }

  /* ---------- 详情抽屉 ---------- */
  function openDrawer(p, isMarket) {
    const installed = isMarket ? installedIds.has(p.id) : true;
    const STMAP = { on: '已启用', off: '已禁用', err: '加载失败' };
    let metaBits = [`<span><svg class="i"><use href="#i-clock"></use></svg> v${p.ver}</span>`];
    if (p.rate) metaBits.push(`<span class="rate"><svg class="i"><use href="#i-favorite-on"></use></svg> ${p.rate}</span>`);
    if (p.dl) metaBits.push(`<span><svg class="i"><use href="#i-download"></use></svg> ${p.dl}</span>`);

    // 主操作
    let actions = '';
    if (isMarket) {
      actions = `<button class="dw-btn ${p.feature || p.official ? 'accent' : 'primary'} ${installed ? 'is-on' : ''}" data-install="${p.id}">
          <svg class="i"><use href="#${installed ? 'i-check' : 'i-download'}"></use></svg>${installed ? '已安装' : '安装'}</button>
        <button class="dw-btn icon" title="官网"><svg class="i"><use href="#i-link"></use></svg></button>`;
    } else {
      const on = p.st === 'on';
      if (p.st === 'err') {
        actions = `<button class="dw-btn accent" style="background:var(--danger)"><svg class="i"><use href="#i-rotate-cw"></use></svg>重新加载</button>
          <button class="dw-btn icon danger" title="卸载"><svg class="i"><use href="#i-close"></use></svg></button>`;
      } else {
        actions = `<button class="dw-btn primary ${on ? 'is-on' : ''}" data-sw data-pid="${p.id}">
            <svg class="i"><use href="#${on ? 'i-check' : 'i-plugins'}"></use></svg>${on ? '已启用' : '启用'}</button>
          ${p.upd ? `<button class="dw-btn accent" data-update="${p.id}"><svg class="i"><use href="#i-download"></use></svg>更新</button>` : ''}
          <button class="dw-btn icon danger" title="卸载"><svg class="i"><use href="#i-close"></use></svg></button>`;
      }
    }

    $('#dwHead').innerHTML = `
      <button class="dw-x" id="dwClose"><svg class="i"><use href="#i-close"></use></svg></button>
      <div class="dw-top">
        <div class="dw-ic ${p.kind}"><svg class="i"><use href="#${p.ic}"></use></svg></div>
        <div style="min-width:0;flex:1">
          <div class="dw-name">${p.name}${p.beta ? '<span class="tag-beta">Beta</span>' : ''}${p.upd ? `<span class="tag-up">可更新</span>` : ''}</div>
          <div class="dw-meta">${metaBits.join('')}</div>
          <div class="dw-meta" style="margin-top:2px">${p.official ? '<span style="color:var(--accent)">✓ 官方</span>' : p.author}</div>
        </div>
      </div>
      <div class="dw-actions">${actions}</div>`;

    const permHTML = (p.perm && p.perm.length)
      ? p.perm.map(x => `<div class="dw-perm"><svg class="i"><use href="#${/网络|令牌|上传/.test(x) ? 'i-unlock' : 'i-lock'}"></use></svg>${x}</div>`).join('')
      : `<div class="dw-perm"><svg class="i"><use href="#i-lock"></use></svg>无需特殊权限</div>`;

    $('#dwBody').innerHTML = `
      <div class="dw-shots"><div class="dw-shot"></div><div class="dw-shot"></div></div>
      <div class="dw-sec-t">简介</div>
      <div class="dw-text">${p.long}</div>
      <div class="dw-sec-t">权限</div>
      ${permHTML}
      <div class="dw-sec-t">${isMarket ? '版本' : '更新日志'}</div>
      ${isMarket
        ? `<div class="dw-kv"><span class="k">最新版本</span><span class="v">v${p.ver}</span></div>
           <div class="dw-kv"><span class="k">分类</span><span class="v">${CAT_LABEL[p.cat]}</span></div>
           <div class="dw-kv"><span class="k">开发者</span><span class="v">${p.author}</span></div>
           <div class="dw-kv"><span class="k">兼容</span><span class="v">JanusPic 1.0+</span></div>`
        : `<div class="dw-log"><span class="lv">v${p.upd || p.ver}</span><br>${p.log}</div>`}`;

    $('#drawer').classList.add('show');
    $('#drawerScrim').classList.add('show');
    $('#dwClose').addEventListener('click', closeDrawer);
  }
  function closeDrawer() { $('#drawer').classList.remove('show'); $('#drawerScrim').classList.remove('show'); }
  $('#drawerScrim').addEventListener('click', closeDrawer);

  /* ---------- 状态联动 ---------- */
  function setSwitch(pid, on) {
    const p = INSTALLED.find(x => x.id === pid); if (!p) return;
    p.st = on ? 'on' : 'off';
    // 同步主列表行
    $$(`.plug-row[data-pid="${pid}"]`).forEach(row => {
      row.classList.toggle('off', !on);
      const sw = row.querySelector('[data-sw]'); if (sw) sw.classList.toggle('on', on);
      const st = row.querySelector('.plug-status');
      if (st && !st.classList.contains('st-err')) { st.className = 'plug-status ' + (on ? 'st-on' : 'st-off'); st.lastChild.textContent = on ? '已启用' : '已禁用'; }
    });
    // 同步抽屉按钮
    const dbtn = $(`#dwHead [data-sw][data-pid="${pid}"]`);
    if (dbtn) { dbtn.classList.toggle('is-on', on); dbtn.innerHTML = `<svg class="i"><use href="#${on ? 'i-check' : 'i-plugins'}"></use></svg>${on ? '已启用' : '启用'}`; }
    updateFoot();
    updateNavCounts();
  }
  function updateFoot() {
    const on = INSTALLED.filter(p => p.st === 'on').length;
    const up = INSTALLED.filter(p => p.upd).length;
    $('#footStat').textContent = `已扫描 ${INSTALLED.length} 个插件 · ${on} 已启用${up ? ` · ${up} 个可更新` : ''}`;
  }
  function updateNavCounts() {
    const on = INSTALLED.filter(p => p.st === 'on').length;
    const off = INSTALLED.filter(p => p.st !== 'on').length;
    const up = INSTALLED.filter(p => p.upd).length;
    const nav = $('#hubNav');
    nav.querySelector('[data-v="enabled"] .badge').textContent = on;
    nav.querySelector('[data-v="disabled"] .badge').textContent = off;
    const upb = nav.querySelector('[data-v="updates"] .badge');
    upb.textContent = up; upb.style.display = up ? '' : 'none';
  }

  /* ---------- 搜索 ---------- */
  function applySearch() {
    const q = ($('#hubSearch').value || '').trim().toLowerCase();
    if (!q) { $$('#hubMain .plug-row, #hubMain .mcard').forEach(el => el.style.display = ''); $$('#hubMain .tier-t, #hubMain .mkt-cat-t').forEach(el => el.style.display = ''); return; }
    $$('#hubMain .plug-row').forEach(row => {
      const p = INSTALLED.find(x => x.id === row.dataset.pid);
      const hit = p && (p.name + p.id + p.desc + p.author).toLowerCase().includes(q);
      row.style.display = hit ? '' : 'none';
    });
    $$('#hubMain .mcard').forEach(card => {
      const p = MARKET.find(x => x.id === card.dataset.mid);
      const hit = p && (p.name + p.desc + p.author).toLowerCase().includes(q);
      card.style.display = hit ? '' : 'none';
    });
  }
  $('#hubSearch').addEventListener('input', applySearch);

  /* ---------- 事件委托 ---------- */
  $('#hubMain').addEventListener('click', (e) => {
    const sw = e.target.closest('[data-sw]');
    if (sw) { e.stopPropagation(); const on = !sw.classList.contains('on'); setSwitch(sw.dataset.pid, on); return; }
    const inst = e.target.closest('[data-install]');
    if (inst) { e.stopPropagation(); doInstall(inst.dataset.install); return; }
    const row = e.target.closest('.plug-row');
    if (row) { $$('.plug-row').forEach(r => r.classList.toggle('sel', r === row)); openDrawer(INSTALLED.find(p => p.id === row.dataset.pid), false); return; }
    const card = e.target.closest('.mcard, .feature');
    if (card && card.dataset.mid) { openDrawer(MARKET.find(p => p.id === card.dataset.mid), true); return; }
    const upAll = e.target.closest('#updateAll');
    if (upAll) { INSTALLED.forEach(p => p.upd = null); render('updates'); updateFoot(); updateNavCounts(); return; }
  });

  function doInstall(mid) {
    installedIds.add(mid);
    // 更新所有该插件的安装按钮
    $$(`[data-install="${mid}"]`).forEach(b => {
      b.classList.add('done');
      b.textContent = '已安装';
      if (b.classList.contains('dw-btn')) { b.classList.add('is-on'); b.innerHTML = `<svg class="i"><use href="#i-check"></use></svg>已安装`; }
    });
  }

  // 抽屉内的更新/启用
  $('#drawer').addEventListener('click', (e) => {
    const sw = e.target.closest('[data-sw]');
    if (sw) { setSwitch(sw.dataset.pid, !INSTALLED.find(p => p.id === sw.dataset.pid).st.includes('on')); return; }
    const inst = e.target.closest('[data-install]');
    if (inst) { doInstall(inst.dataset.install); return; }
    const up = e.target.closest('[data-update]');
    if (up) { const p = INSTALLED.find(x => x.id === up.dataset.update); if (p) { p.ver = p.upd; p.upd = null; } closeDrawer(); render($('#hubNav .navitem.on').dataset.v); updateFoot(); updateNavCounts(); return; }
  });

  /* ---------- 导航 / 演示 / 主题 ---------- */
  $$('#hubNav .navitem').forEach(b => b.addEventListener('click', () => { closeDrawer(); render(b.dataset.v); }));
  $$('.demo .pbtn[data-v]').forEach(b => b.addEventListener('click', () => { closeDrawer(); render(b.dataset.v); }));
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => {
    document.documentElement.setAttribute('data-theme', b.dataset.t);
    $$('#segTheme button').forEach(x => x.classList.toggle('on', x === b));
  }));

  render('installed');
  updateFoot();
})();
