/* ============================================================
   JanusPic · 主界面交互（演示用）
   ============================================================ */
(function () {
  const app = document.getElementById('app');

  /* ---------- 缩略图栏：生成示例缩略图 ---------- */
  const strip = document.getElementById('strip');
  const tints = [200, 350, 150, 60, 280, 200, 350, 110, 30, 220, 340, 180, 90, 260, 200, 350, 140, 40];
  const stars = { 0: 1, 2: 1, 5: 1, 9: 1 };
  tints.forEach((h, i) => {
    const t = document.createElement('div');
    t.className = 'thumb' + (i === 6 ? ' active' : '');
    t.innerHTML =
      `<div class="t-fill" style="background-image:repeating-linear-gradient(135deg,oklch(0.62 0.04 250/.16) 0 2px,transparent 2px 9px),linear-gradient(120deg,oklch(0.66 0.07 ${h}/.30),oklch(0.64 0.05 ${(h + 40) % 360}/.22))"></div>` +
      `<span class="t-no">${String(i + 1).padStart(2, '0')}</span>` +
      (stars[i] ? `<svg class="i star"><use href="#i-favorite-on"></use></svg>` : '');
    t.addEventListener('click', () => {
      strip.querySelectorAll('.thumb').forEach(x => x.classList.remove('active'));
      t.classList.add('active');
    });
    strip.appendChild(t);
  });
  // 把激活项滚动到可见范围（不使用 scrollIntoView）
  requestAnimationFrame(() => { strip.scrollLeft = 96 * 3; });

  /* ---------- 菜单数据 ---------- */
  const M = {
    file: [
      { cap: '文件' },
      { i: 'i-open', l: '打开…', k: 'Ctrl+O' },
      { i: 'i-folder', l: '打开文件夹…', k: 'Ctrl+Shift+O' },
      { l: '最近文件', sub: true },
      { l: '浏览历史…', k: 'Ctrl+Shift+H' },
      { sep: 1 },
      { i: 'i-info', l: '属性', k: 'Alt+Enter' },
      { l: '安全另存为…', k: 'Ctrl+E' },
      { l: '快速另存为', sub: true, k: 'Ctrl+Q' },
      { sep: 1 },
      { l: '退出', k: 'Alt+F4' },
    ],
    view: [
      { cap: '缩放与视图' },
      { i: 'i-fit', l: '适应窗口', k: 'Ctrl+0' },
      { i: 'i-actual', l: '实际大小', k: 'Ctrl+1' },
      { i: 'i-zoom-in', l: '放大', k: 'Ctrl +' },
      { i: 'i-zoom-out', l: '缩小', k: 'Ctrl −' },
      { sep: 1 },
      { i: 'i-rotate-cw', l: '向右旋转 90°' },
      { i: 'i-rotate-ccw', l: '向左旋转 90°' },
      { i: 'i-flip-h', l: '水平翻转' },
      { i: 'i-flip-v', l: '垂直翻转' },
      { sep: 1 },
      { i: 'i-first', l: '第一张', k: 'Home' },
      { i: 'i-next', l: '下一张', k: '→' },
      { i: 'i-thumbnails', l: '缩略图栏', k: 'Ctrl+T', on: 1 },
      { i: 'i-info', l: '图像信息 HUD', k: 'Ctrl+H', on: 1 },
      { i: 'i-pick', l: '颜色拾取', k: 'Ctrl+P' },
      { i: 'i-aerial', l: '鸟瞰图', k: 'Ctrl+B', on: 1 },
      { i: 'i-fullscreen', l: '全屏', k: 'F11' },
    ],
    plugins: [
      { cap: '插件' },
      { i: 'i-plugins', l: '插件管理…' },
      { sep: 1 },
      { cap: '调整 · adjust' },
      { i: 'i-adjust', l: '调色…', k: 'Ctrl+Alt+C', bd: 'P13' },
      { i: 'i-filter', l: '滤镜库…', k: 'Ctrl+Alt+L', bd: 'P19' },
      { i: 'i-enhance', l: '自动增强 (Retinex/CLAHE)', bd: 'P14' },
      { i: 'i-resize', l: '缩放尺寸…', k: 'Ctrl+Alt+R', bd: 'P12' },
      { sep: 1 },
      { cap: '标注与修饰 · annotate' },
      { i: 'i-crop', l: '裁剪', sub: true, bd: 'P11' },
      { i: 'i-watermark', l: '添加水印…', k: 'Ctrl+Alt+W', bd: 'P16' },
      { i: 'i-border', l: '加边框…', bd: 'P18' },
      { i: 'i-mosaic', l: '马赛克', sub: true, bd: 'P15' },
      { i: 'i-annotate', l: '画笔标注', sub: true, bd: 'P17' },
      { i: 'i-redeye', l: '红眼消除（框选眼睛）', bd: 'P20' },
      { sep: 1 },
      { cap: '工具 · tools' },
      { i: 'i-favorite', l: '收藏 / 收藏夹…', k: 'F', bd: 'P02' },
      { i: 'i-settings', l: '快捷键管理器…', k: 'K', bd: 'P08' },
      { i: 'i-magnifier', l: '全屏放大镜', k: 'M', bd: 'P21' },
    ],
    settings: [
      { cap: '设置' },
      { l: '内存优化设置…' },
      { l: '安全另存策略', sub: true },
      { sep: 1 },
      { i: 'i-sun', l: '浅色主题', on: 1, theme: 'light' },
      { i: 'i-moon', l: '深色主题', theme: 'dark' },
    ],
    help: [
      { cap: '帮助' },
      { i: 'i-info', l: '关于 JanusPic' },
    ],
  };

  /* ---------- 渲染下拉菜单 ---------- */
  const menubar = document.querySelector('.menubar');
  let openPop = null;
  function closePop() {
    if (openPop) { openPop.remove(); openPop = null; }
    document.querySelectorAll('.menu-item.open').forEach(m => m.classList.remove('open'));
  }
  function buildPop(key, anchor) {
    const pop = document.createElement('div');
    pop.className = 'menu-pop open';
    M[key].forEach(row => {
      if (row.cap) { const c = document.createElement('div'); c.className = 'menu-cap'; c.textContent = row.cap; pop.appendChild(c); return; }
      if (row.sep) { const s = document.createElement('div'); s.className = 'menu-sep'; pop.appendChild(s); return; }
      const r = document.createElement('div');
      r.className = 'menu-row';
      const icon = row.i ? `<svg class="i i-sm"><use href="#${row.i}"></use></svg>` : `<span style="width:15px"></span>`;
      let right = '';
      if (row.on) right += `<svg class="i i-sm chev" style="color:var(--accent)"><use href="#i-check"></use></svg>`;
      if (row.bd) right += `<span class="badge">${row.bd}</span>`;
      if (row.k) right += `<span class="key">${row.k}</span>`;
      if (row.sub) right += `<svg class="i i-sm chev"><use href="#i-next"></use></svg>`;
      r.innerHTML = `${icon}<span class="lbl">${row.l}</span>${right}`;
      if (row.theme) r.addEventListener('click', () => { setTheme(row.theme); closePop(); });
      pop.appendChild(r);
    });
    menubar.appendChild(pop);
    const rect = anchor.getBoundingClientRect();
    pop.style.left = rect.left + 'px';
    return pop;
  }
  document.querySelectorAll('.menu-item').forEach(item => {
    item.addEventListener('click', (e) => {
      e.stopPropagation();
      const key = item.dataset.menu;
      const wasOpen = item.classList.contains('open');
      closePop();
      if (!wasOpen) { item.classList.add('open'); openPop = buildPop(key, item); }
    });
    item.addEventListener('mouseenter', () => {
      if (openPop && !item.classList.contains('open')) {
        const key = item.dataset.menu; closePop(); item.classList.add('open'); openPop = buildPop(key, item);
      }
    });
  });
  document.addEventListener('click', closePop);

  /* ---------- 主题切换 ---------- */
  function setTheme(t) {
    document.documentElement.setAttribute('data-theme', t);
    localStorage.setItem('janus-theme', t);
    document.getElementById('btn-theme').querySelector('use').setAttribute('href', t === 'dark' ? '#i-sun' : '#i-moon');
    document.querySelectorAll('#seg-theme button').forEach(b => {
      const on = b.dataset.themeVal === t; b.classList.toggle('on', on); b.classList.toggle('cyan', on);
    });
  }
  const savedTheme = localStorage.getItem('janus-theme') || 'light';
  setTheme(savedTheme);
  document.getElementById('btn-theme').addEventListener('click', () =>
    setTheme(document.documentElement.getAttribute('data-theme') === 'dark' ? 'light' : 'dark'));
  document.querySelectorAll('#seg-theme button').forEach(b =>
    b.addEventListener('click', () => setTheme(b.dataset.themeVal)));

  /* ---------- 全屏态 ---------- */
  function setState(s) {
    app.classList.toggle('fs', s === 'fs');
    document.querySelectorAll('#seg-state button').forEach(b => {
      const on = b.dataset.state === s; b.classList.toggle('on', on); b.classList.toggle('cyan', on);
    });
    document.getElementById('btn-fs').querySelector('use').setAttribute('href', s === 'fs' ? '#i-fullscreen-exit' : '#i-fullscreen');
  }
  document.getElementById('btn-fs').addEventListener('click', () =>
    setState(app.classList.contains('fs') ? 'default' : 'fs'));
  document.getElementById('btn-fs-exit').addEventListener('click', () => setState('default'));
  document.querySelectorAll('#seg-state button').forEach(b =>
    b.addEventListener('click', () => setState(b.dataset.state)));
  document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape' && app.classList.contains('fs')) setState('default');
    if (e.key === 'F11') { e.preventDefault(); setState(app.classList.contains('fs') ? 'default' : 'fs'); }
  });

  /* ---------- 叠加层开关 ---------- */
  function applyOverlay(name, on) {
    document.querySelectorAll(`.overlay[data-ov="${name}"]`).forEach(el => { el.style.display = on ? '' : 'none'; });
  }
  document.querySelectorAll('#ovs .d-tog').forEach(tog => {
    applyOverlay(tog.dataset.ov, tog.classList.contains('on'));
    tog.addEventListener('click', () => {
      tog.classList.toggle('on');
      applyOverlay(tog.dataset.ov, tog.classList.contains('on'));
    });
  });

  /* ---------- 查找工具条 ---------- */
  const findbar = document.getElementById('findbar');
  function toggleFind(show) {
    findbar.classList.toggle('show', show);
    if (show) findbar.querySelector('input').focus();
  }
  document.getElementById('btn-find').addEventListener('click', () => toggleFind(!findbar.classList.contains('show')));
  document.getElementById('btn-find-close').addEventListener('click', () => toggleFind(false));
  document.addEventListener('keydown', (e) => {
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'f') { e.preventDefault(); toggleFind(true); }
  });

  /* ---------- 降序 checkbox ---------- */
  document.getElementById('chk-desc').addEventListener('click', function () { this.classList.toggle('on'); });

  /* ---------- 缩略图栏显示/隐藏 ---------- */
  (function () {
    const dock = document.getElementById('dock');
    const key = 'janus-dock-collapsed';
    if (localStorage.getItem(key) === '1') dock.classList.add('collapsed');
    document.getElementById('dock-toggle').addEventListener('click', () => {
      const c = dock.classList.toggle('collapsed');
      localStorage.setItem(key, c ? '1' : '0');
    });
  })();

  /* ---------- 演示面板折叠 ---------- */
  document.getElementById('demo-collapse').addEventListener('click', () => {
    const d = document.getElementById('demo'); d.classList.toggle('collapsed');
    d.querySelector('#demo-collapse use').setAttribute('href', d.classList.contains('collapsed') ? '#i-chevron-down' : '#i-chevron-down');
  });
})();
