/* ============================================================
   JanusPic · 命令面板 — 交互
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  const CATS = {
    '文件': 'i-folder', '视图': 'i-fit', '几何变换': 'i-crop', '调整': 'i-adjust',
    '标注 · 修饰': 'i-annotate', '工具': 'i-magnifier', '设置': 'i-settings',
  };
  // [name, cat, icon, plugin, key, kw]
  const CMDS = [
    // 文件
    ['打开…', '文件', 'i-open', '', 'Ctrl+O', 'open file dakai'],
    ['打开文件夹…', '文件', 'i-folder', '', 'Ctrl+Shift+O', 'open folder wenjianjia'],
    ['浏览历史…', '文件', 'i-clock', '', 'Ctrl+Shift+H', 'history lishi recent'],
    ['属性', '文件', 'i-info', '', 'Alt+Enter', 'properties exif shuxing'],
    ['安全另存为…', '文件', 'i-download', '', 'Ctrl+E', 'save export anquan lingcun'],
    ['快速另存为 PNG', '文件', 'i-image', '', '', 'save png kuaisu'],
    ['快速另存为 JPG', '文件', 'i-image', '', '', 'save jpg kuaisu'],
    // 视图
    ['适应窗口', '视图', 'i-fit', '', 'Ctrl+0', 'fit shiying'],
    ['实际大小', '视图', 'i-actual', '', 'Ctrl+1', 'actual shiji 100'],
    ['放大', '视图', 'i-zoom-in', '', 'Ctrl +', 'zoom in fangda'],
    ['缩小', '视图', 'i-zoom-out', '', 'Ctrl −', 'zoom out suoxiao'],
    ['向右旋转 90°', '视图', 'i-rotate-cw', '', '', 'rotate right xuanzhuan'],
    ['向左旋转 90°', '视图', 'i-rotate-ccw', '', '', 'rotate left xuanzhuan'],
    ['水平翻转', '视图', 'i-flip-h', '', '', 'flip horizontal fanzhuan'],
    ['垂直翻转', '视图', 'i-flip-v', '', '', 'flip vertical fanzhuan'],
    ['上一张', '视图', 'i-prev', '', '←', 'previous shangyizhang'],
    ['下一张', '视图', 'i-next', '', '→', 'next xiayizhang'],
    ['缩略图栏', '视图', 'i-thumbnails', '', 'Ctrl+T', 'thumbnails suolvetu'],
    ['图像信息 HUD', '视图', 'i-info', '', 'Ctrl+H', 'hud info tuxiang xinxi'],
    ['颜色拾取', '视图', 'i-pick', '', 'Ctrl+P', 'color picker quse'],
    ['鸟瞰图', '视图', 'i-aerial', '', 'Ctrl+B', 'aerial navigator niaokan'],
    ['全屏', '视图', 'i-fullscreen', '', 'F11', 'fullscreen quanping'],
    ['查找文件名…', '视图', 'i-search', '', 'Ctrl+F', 'find search chazhao'],
    // 几何变换 P11
    ['旋转 180°', '几何变换', 'i-rotate-cw', 'P11', '', 'rotate 180'],
    ['任意角度旋转…', '几何变换', 'i-rotate-cw', 'P11', '', 'rotate angle renyi'],
    ['裁剪（自由）', '几何变换', 'i-crop', 'P11', '', 'crop free caijian'],
    ['裁剪 1:1', '几何变换', 'i-crop', 'P11', '', 'crop 1:1 square caijian'],
    ['裁剪 16:9', '几何变换', 'i-crop', 'P11', '', 'crop 16:9 caijian'],
    ['无损旋转 JPEG', '几何变换', 'i-rotate-cw', 'P11', '', 'lossless rotate wusun jpeg'],
    // 调整
    ['调色…', '调整', 'i-adjust', 'P13', 'Ctrl+Alt+C', 'color adjust tiaose curves'],
    ['缩放尺寸…', '调整', 'i-resize', 'P12', 'Ctrl+Alt+R', 'resize scale suofang chicun'],
    ['滤镜库…', '调整', 'i-filter', 'P19', 'Ctrl+Alt+L', 'filter lut lvjing cube'],
    ['自动白平衡（灰世界）', '调整', 'i-enhance', 'P14', '', 'auto white balance baipingheng'],
    ['自动增强（Retinex / CLAHE）', '调整', 'i-enhance', 'P14', '', 'auto enhance zengqiang retinex clahe'],
    // 标注修饰
    ['马赛克：像素块', '标注 · 修饰', 'i-mosaic', 'P15', '', 'mosaic pixel masaike'],
    ['马赛克：高斯模糊', '标注 · 修饰', 'i-mosaic', 'P15', '', 'mosaic blur gaussian masaike'],
    ['马赛克：黑块', '标注 · 修饰', 'i-mosaic', 'P15', '', 'mosaic black masaike'],
    ['添加水印…', '标注 · 修饰', 'i-watermark', 'P16', 'Ctrl+Alt+W', 'watermark shuiyin'],
    ['加边框…', '标注 · 修饰', 'i-border', 'P18', '', 'border frame biankuang'],
    ['标注：矩形', '标注 · 修饰', 'i-annotate', 'P17', '', 'annotate rect biaozhu'],
    ['标注：箭头', '标注 · 修饰', 'i-annotate', 'P17', '', 'annotate arrow biaozhu'],
    ['标注：文字', '标注 · 修饰', 'i-annotate', 'P17', '', 'annotate text biaozhu'],
    ['红眼消除', '标注 · 修饰', 'i-redeye', 'P20', '', 'red eye hongyan'],
    // 工具
    ['收藏 / 取消收藏', '工具', 'i-favorite', 'P02', 'F', 'favorite star shoucang'],
    ['收藏夹…', '工具', 'i-favorite', 'P02', 'B', 'favorites shoucangjia'],
    ['快捷键管理器…', '工具', 'i-settings', 'P08', 'K', 'shortcut keymap kuaijiejian'],
    ['全屏放大镜', '工具', 'i-magnifier', 'P21', 'M', 'magnifier loupe fangdajing'],
    ['排序：名称', '工具', 'i-sort', 'P01', '', 'sort name paixu'],
    ['排序：时间', '工具', 'i-sort', 'P01', '', 'sort time paixu'],
    ['筛选缩略图…', '工具', 'i-filter', 'P01', '', 'filter shaixuan'],
    // 设置
    ['内存优化设置…', '设置', 'i-settings', '', '', 'memory neicun settings'],
    ['插件管理…', '设置', 'i-plugins', '', '', 'plugin manager chajian'],
    ['切换深 / 浅主题', '设置', 'i-moon', '', '', 'theme dark light zhuti qiehuan'],
    ['关于 JanusPic', '设置', 'i-info', '', '', 'about guanyu'],
  ];
  const RECENT = ['调色…', '添加水印…', '适应窗口', '收藏夹…'];

  /* ---- fuzzy ---- */
  function score(q, name, kw) {
    if (!q) return 0;
    const hay = (name + ' ' + kw).toLowerCase();
    const nlow = name.toLowerCase();
    if (nlow.startsWith(q)) return 1000;
    let idx = nlow.indexOf(q); if (idx >= 0) return 800 - idx;
    idx = hay.indexOf(q); if (idx >= 0) return 500 - idx;
    // subsequence
    let qi = 0; for (let i = 0; i < hay.length && qi < q.length; i++) if (hay[i] === q[qi]) qi++;
    return qi === q.length ? 200 : -1;
  }
  function hilite(name, q) {
    if (!q) return esc(name);
    const i = name.toLowerCase().indexOf(q);
    if (i < 0) return esc(name);
    return esc(name.slice(0, i)) + '<mark>' + esc(name.slice(i, i + q.length)) + '</mark>' + esc(name.slice(i + q.length));
  }
  function esc(s) { return s.replace(/[&<>]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;' }[c])); }
  function keys(k) { return k ? `<div class="keys">${k.split(/\s*\+\s*|\s+/).filter(Boolean).map(x => `<kbd>${esc(x)}</kbd>`).join('')}</div>` : ''; }

  let rows = [];      // flat list of {cmd} in display order
  let sel = 0;

  function rowHTML(c, q) {
    return `<div class="pal-row" data-name="${esc(c[0])}"><div class="ic"><svg class="i"><use href="#${c[2]}"></use></svg></div>
      <span class="nm">${hilite(c[0], q)}</span>${c[3] ? `<span class="pl">${c[3]}</span>` : ''}${keys(c[4])}</div>`;
  }

  function render() {
    const q = $('#palInput').value.trim().toLowerCase();
    const list = $('#palList');
    rows = [];
    let html = '';

    if (!q) {
      // 最近执行
      const rec = RECENT.map(n => CMDS.find(c => c[0] === n)).filter(Boolean);
      html += `<div class="pal-group"><svg class="i"><use href="#i-clock"></use></svg>最近执行</div>`;
      rec.forEach(c => { html += rowHTML(c, ''); rows.push(c); });
      // 全部 by category
      for (const cat in CATS) {
        const items = CMDS.filter(c => c[1] === cat);
        if (!items.length) continue;
        html += `<div class="pal-group"><svg class="i"><use href="#${CATS[cat]}"></use></svg>${cat}</div>`;
        items.forEach(c => { html += rowHTML(c, ''); rows.push(c); });
      }
    } else {
      const scored = CMDS.map(c => [c, score(q, c[0], c[5])]).filter(x => x[1] >= 0).sort((a, b) => b[1] - a[1]);
      if (!scored.length) {
        list.innerHTML = `<div class="pal-empty"><svg class="i"><use href="#i-search"></use></svg><div>没有匹配「${esc(q)}」的命令</div></div>`;
        $('#palCnt').textContent = '0 条结果'; return;
      }
      html += `<div class="pal-group"><svg class="i"><use href="#i-plugins"></use></svg>命令结果</div>`;
      scored.forEach(([c]) => { html += rowHTML(c, q); rows.push(c); });
    }
    list.innerHTML = html;
    sel = 0;
    paintSel();
    $('#palCnt').textContent = rows.length + ' 条命令';
    bindRows();
  }

  function bindRows() {
    const els = $$('.pal-row');
    els.forEach((el, i) => {
      el.addEventListener('mousemove', () => { if (sel !== i) { sel = i; paintSel(false); } });
      el.addEventListener('click', () => { sel = i; exec(); });
    });
  }
  function paintSel(scroll = true) {
    const els = $$('.pal-row');
    els.forEach((el, i) => el.classList.toggle('sel', i === sel));
    if (scroll && els[sel]) { const el = els[sel]; const list = $('#palList');
      const r = el.offsetTop, h = el.offsetHeight, st = list.scrollTop, ch = list.clientHeight;
      if (r < st) list.scrollTop = r - 6; else if (r + h > st + ch) list.scrollTop = r + h - ch + 6; }
  }
  function move(d) { if (!rows.length) return; sel = (sel + d + rows.length) % rows.length; paintSel(); }
  function exec() {
    const c = rows[sel]; if (!c) return;
    const t = $('#toast'); t.querySelector('.tn').textContent = c[0].replace(/…$/, '');
    t.classList.add('show'); clearTimeout(exec._t); exec._t = setTimeout(() => t.classList.remove('show'), 1800);
    $('#palInput').value = ''; // 命令执行后清空（模拟）
  }

  /* ---- input + keyboard ---- */
  const input = $('#palInput');
  input.addEventListener('input', render);
  document.addEventListener('keydown', (e) => {
    if (e.key === 'ArrowDown') { e.preventDefault(); move(1); }
    else if (e.key === 'ArrowUp') { e.preventDefault(); move(-1); }
    else if (e.key === 'Enter') { e.preventDefault(); exec(); }
    else if (e.key === 'Escape') { input.value = ''; render(); input.blur(); }
  });

  // theme
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => {
    document.documentElement.setAttribute('data-theme', b.dataset.t);
    $$('#segTheme button').forEach(x => x.classList.toggle('on', x === b));
  }));

  render();
  setTimeout(() => input.focus(), 100);
})();
