/* ============================================================
   JanusPic · 信息/管理对话框 — 交互
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  /* ---------- 属性 ---------- */
  const PROP = {
    基本: [['文件名', 'harbour_sunrise_07.jpg'], ['位置', 'D:\\Photos\\2025\\挪威\\', 1],
      ['格式', 'JPEG · Exif 2.32'], ['尺寸', '4000 × 2667（10.7 MP）'],
      ['文件大小', '3.82 MB'], ['色彩空间', 'sRGB IEC61966-2.1'], ['位深', '24 bit（8 / 通道）']],
    相机: [['制造商', 'SONY'], ['型号', 'ILCE-7M4（α7 IV）'], ['序列号', '••••12345', 1]],
    曝光: [['光圈', 'ƒ/8.0', 1], ['快门', '1/250 s', 1], ['ISO', 'ISO 100', 1], ['曝光补偿', '−0.3 EV', 1],
      ['测光', '多重 Matrix'], ['白平衡', '自动'], ['闪光灯', '未闪光']],
    镜头: [['镜头', 'FE 24–70mm F2.8 GM II'], ['焦距', '35 mm', 1], ['等效 35mm', '35 mm', 1], ['最大光圈', 'ƒ/2.8', 1]],
    GPS: [['纬度', '60.4720° N', 1], ['经度', '8.4680° E', 1], ['海拔', '1188 m', 1], ['__map', '']],
    杂项: [['拍摄时间', '2025-04-12 06:18:42', 1], ['修改时间', '2025-04-12 09:02:10', 1],
      ['软件', 'JanusPic 1.0'], ['作者 / 版权', '© 2025 Z.Qiu']],
  };
  const GICON = { 基本: 'i-info', 相机: 'i-aerial', 曝光: 'i-adjust', 镜头: 'i-magnifier', GPS: 'i-aerial', 杂项: 'i-settings' };
  function renderProp() {
    let h = '';
    for (let i = 0; i < 60; i++) {
      const x = i / 59;
      const v = Math.exp(-Math.pow((x - 0.42) * 2.6, 2)) * 0.85 + Math.exp(-Math.pow((x - 0.8) * 5, 2)) * 0.4 + 0.05;
      h += `<div class="hb" style="height:${Math.min(100, v * 100)}%"></div>`;
    }
    let groups = '';
    for (const g in PROP) {
      const rows = PROP[g].map(([k, v, mono]) => {
        if (k === '__map') return `<div class="gps-map"><div class="gps-pin"></div></div>`;
        return `<div class="prow"><span class="k">${k}</span><span class="v ${mono ? 'mono' : ''}">${v}</span></div>`;
      }).join('');
      groups += `<div class="pgroup"><div class="pgroup-t"><svg class="i"><use href="#${GICON[g]}"></use></svg>${g}</div>${rows}</div>`;
    }
    $('#propBody').innerHTML =
      `<div class="prop-wrap"><div class="prop-aside">
        <div class="prop-thumb"></div>
        <div class="prop-name"><svg class="i star"><use href="#i-favorite-on"></use></svg>harbour_sunrise_07.jpg</div>
        <div class="prop-sub">4000 × 2667 · 3.82 MB</div>
        <div class="prop-histlbl">直方图 · RGB</div>
        <div class="prop-histo">${h}</div>
        <div class="prop-tags"><span class="ptag">JPEG</span><span class="ptag">sRGB</span><span class="ptag">★ 收藏</span><span class="ptag">已含 GPS</span></div>
      </div><div class="prop-main">${groups}</div></div>`;
  }

  /* ---------- 浏览历史 ---------- */
  const HIST = {
    今天: [['harbour_sunrise_07.jpg', 'D:\\Photos\\2025\\挪威', '14:22', '3.8 MB', 200],
      ['cliff_path_18.raw', 'D:\\Photos\\2025\\挪威', '14:05', '48 MB', 150],
      ['fjord_pano_03.jpg', 'D:\\Photos\\2025\\挪威', '11:40', '6.1 MB', 220]],
    昨天: [['studio_portrait_44.jpg', 'E:\\选片\\0411', '21:18', '5.2 MB', 350],
      ['city_night_long.jpg', 'E:\\选片\\0411', '20:55', '4.4 MB', 280],
      ['cat_window_09.png', 'C:\\Users\\Z\\Desktop', '19:02', '1.9 MB', 60]],
    本周: [['manga_ch12_001.webp', 'D:\\漫画\\暗夜行', '周二 22:40', '820 KB', 320],
      ['product_shot_back.tiff', 'E:\\电商\\春季', '周一 16:11', '64 MB', 30],
      ['screenshot_ui_v3.png', 'C:\\Users\\Z\\Pictures', '周一 10:30', '2.2 MB', 200]],
    更早: [['wedding_0312_220.jpg', 'F:\\客片\\张先生', '03-31 15:00', '7.0 MB', 350],
      ['old_scan_grandpa.jpg', 'D:\\存档\\家庭', '03-28 09:14', '2.6 MB', 40]],
  };
  function renderHist() {
    let h = '';
    for (const g in HIST) {
      h += `<div class="hist-group-t">${g}</div>`;
      h += HIST[g].map(([n, p, t, s, hue]) =>
        `<div class="hist-row"><div class="hrow-th"><div class="f" style="background-color:oklch(0.74 0.07 ${hue})"></div></div>
          <div class="hrow-main"><div class="hrow-name">${n}</div><div class="hrow-path">${p}</div></div>
          <div class="hrow-meta"><div class="hrow-time">${t}</div><div class="hrow-size">${s}</div></div>
          <button class="hrow-act" title="在文件夹中显示"><svg class="i i-sm"><use href="#i-folder"></use></svg></button></div>`).join('');
    }
    $('#histBody').innerHTML = h;
  }

  /* ---------- 插件管理 ---------- */
  const PLUG = {
    'Tier 0 · 体验': [
      ['排序筛选', 'P01', 'i-sort', '缩略图栏内嵌排序 / 降序 / 筛选', 'on', 1],
      ['收藏', 'P02', 'i-favorite', '收藏 / 收藏夹 · 列表导出与移除', 'on', 1],
      ['快捷键自定义', 'P08', 'i-settings', '命令×快捷键 · 冲突检测 · 预设导入导出', 'on', 1],
      ['全屏放大镜', 'P21', 'i-magnifier', '跟随鼠标浮窗 · 圆 / 方', 'on', 1],
    ],
    'Tier 1 · 编辑基础': [
      ['几何变换', 'P11', 'i-crop', '旋转 / 翻转 / 裁剪 / 无损旋转 JPEG', 'on', 1],
      ['缩放', 'P12', 'i-resize', '像素 / 比例 · 重采样算法 · DPI', 'on', 1],
      ['调色', 'P13', 'i-adjust', '8 滑杆 · 分通道直方图 · 预设', 'on', 1],
      ['自动增强', 'P14', 'i-enhance', '灰世界白平衡 · Retinex / CLAHE', 'on', 1],
      ['马赛克', 'P15', 'i-mosaic', '像素块 / 高斯模糊 / 黑块（框选）', 'on', 1],
      ['水印', 'P16', 'i-watermark', '文字 · 九宫格 · 平铺 · 描边阴影', 'on', 1],
      ['画笔标注', 'P17', 'i-annotate', '矩形 / 椭圆 / 箭头 / 直线 / 文字', 'off', 0],
      ['加边框', 'P18', 'i-border', '四边宽度 · 填充 · EXIF 嵌底', 'on', 1],
      ['滤镜库', 'P19', 'i-filter', '滤镜栅格 · 强度 · .cube LUT 导入', 'on', 1],
      ['红眼消除', 'P20', 'i-redeye', '框选眼睛 · 自动定位瞳孔', 'err', 0],
    ],
  };
  const ST = { on: ['st-on', '已启用'], off: ['st-off', '已禁用'], err: ['st-err', '加载失败'] };
  function renderPlug() {
    let h = '';
    for (const tier in PLUG) {
      h += `<div class="tier-t">${tier}<span class="ln"></span></div>`;
      h += PLUG[tier].map(([n, id, ic, d, st, on]) => {
        const [cls, lbl] = ST[st];
        return `<div class="plug-row ${on ? '' : 'off'}"><div class="plug-ic"><svg class="i"><use href="#${ic}"></use></svg></div>
          <div class="plug-main"><div class="plug-name">${n}<span class="plug-id">${id}</span></div><div class="plug-desc">${d}</div></div>
          <div class="plug-status ${cls}"><span class="d"></span>${lbl}</div>
          <div class="switch ${on ? 'on' : ''}" data-sw></div>
          <button class="plug-more"><svg class="i i-sm"><use href="#i-chevron-down"></use></svg></button></div>`;
      }).join('');
    }
    $('#plugBody').innerHTML = h;
  }

  /* ---------- 收藏夹 ---------- */
  const FAV = [
    ['harbour_sunrise_07', 200], ['fjord_pano_03', 215], ['studio_portrait_44', 350],
    ['city_night_long', 270], ['cat_window_09', 60], ['manga_ch12_001', 320],
    ['wedding_0312_220', 345], ['old_scan_grandpa', 45], ['cliff_path_18', 150],
    ['product_shot_back', 30], ['screenshot_ui_v3', 200], ['flower_macro_22', 350],
  ];
  function renderFav() {
    $('#favBody').innerHTML = `<div class="fav-grid">` + FAV.map(([n, hue]) =>
      `<div class="fav-card"><div class="fav-img"><div class="f" style="background-color:oklch(0.74 0.08 ${hue})"></div>
        <div class="fav-ov"><button title="打开"><svg class="i i-sm"><use href="#i-fullscreen"></use></svg></button>
        <button class="rm" title="移除收藏"><svg class="i i-sm"><use href="#i-close"></use></svg></button></div></div>
        <svg class="i star"><use href="#i-favorite-on"></use></svg>
        <div class="fav-name">${n}.jpg</div></div>`).join('') + `</div>`;
  }

  /* ---------- 切换 ---------- */
  function show(key) {
    $$('.idlg').forEach(d => d.classList.remove('show'));
    $('#dlg-' + key).classList.add('show');
    $$('.demo .pbtn[data-p]').forEach(x => x.classList.toggle('on', x.dataset.p === key));
  }

  renderProp(); renderHist(); renderPlug(); renderFav();
  show('prop');

  $$('.demo .pbtn[data-p]').forEach(b => b.addEventListener('click', () => show(b.dataset.p)));
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => {
    document.documentElement.setAttribute('data-theme', b.dataset.t);
    $$('#segTheme button').forEach(x => x.classList.toggle('on', x === b));
  }));

  /* 交互：开关、tab、关闭 */
  document.addEventListener('click', (e) => {
    const sw = e.target.closest('[data-sw]'); if (sw) { sw.classList.toggle('on'); const row = sw.closest('.plug-row'); if (row) { row.classList.toggle('off', !sw.classList.contains('on')); const stt = row.querySelector('.plug-status'); if (stt && !stt.classList.contains('st-err')) { const on = sw.classList.contains('on'); stt.className = 'plug-status ' + (on ? 'st-on' : 'st-off'); stt.lastChild.textContent = on ? '已启用' : '已禁用'; } } return; }
    const tab = e.target.closest('.fav-tabs button'); if (tab) { $$('.fav-tabs button').forEach(x => x.classList.remove('on')); tab.classList.add('on'); return; }
    const seg = e.target.closest('.id-seg button'); if (seg) { $$('button', seg.parentElement).forEach(x => x.classList.remove('on')); seg.classList.add('on'); return; }
    const x = e.target.closest('.id-x'); if (x) { /* demo: keep open */ }
  });
})();
