/* ============================================================
   JanusPic · 打印预览 P23 — 交互
   纸张/方向 · 版式(单张 / 多版 N-up / 联系表) · 缩放 · 页边距 ·
   份数 · 色彩管理 · 页面标记 · 输出摘要 + 实时纸张台面渲染。
   依赖 plugins.js 暴露的 window.JP。
   ============================================================ */
(function () {
  const { $, $$, toast, wireTheme, wireCollapse, initSliders, sval, paintSlider } = window.JP;
  wireTheme(); wireCollapse();

  /* ---------- 数据 ---------- */
  const COUNT = 24;                 // 已选照片数
  const IMG_ASPECT = 3 / 2;         // 横向 3:2
  const PAPERS = {                  // [宽mm, 高mm, 显示名]
    A2: [420, 594, 'A2'], A3: [297, 420, 'A3'], A4: [210, 297, 'A4'], A5: [148, 210, 'A5'],
    Letter: [215.9, 279.4, 'Letter'], Legal: [215.9, 355.6, 'Legal'],
    '4x6': [101.6, 152.4, '4×6″'], '5x7': [127, 177.8, '5×7″'],
  };
  function paperLabel(k) {
    const p = PAPERS[k];
    if (k === '4x6' || k === '5x7') return `${p[2]} (${k === '4x6' ? '102×152' : '127×178'} mm)`;
    return `${p[2]} (${p[0]} × ${p[1]} mm)`;
  }
  // 多版网格(纵向纸张时的 列×行)
  const NUP_GRID = { 2: [1, 2], 4: [2, 2], 6: [2, 3], 9: [3, 3], 16: [4, 4] };

  /* ---------- 状态 ---------- */
  const S = {
    paper: 'A4', orient: 'portrait', borderless: false,
    layout: 'single', nup: 4,
    gutter: 3, rotateFit: true,
    scale: 'fit', center: true,
    mT: 12, mR: 12, mB: 12, mL: 12, marginLink: true,
    copies: 1, color: 'color',
    cropMarks: false, showName: false, showNum: false,
    page: 1,
  };
  let zoomK = 1, perPage = 1, pagesPerCopy = 1, lastRows = 1, lastCols = 1;

  /* ---------- 占位场景(港口日出,复用全站合成图) ---------- */
  const SCENE = `<div class="scene"><div class="sky-sun"></div><div class="skyline"></div>
    <span class="post" style="left:24%;height:14%"></span><span class="post" style="left:25.2%;height:11%"></span>
    <span class="post" style="left:71%;height:16%"></span><span class="post" style="left:72.4%;height:12%;width:3px"></span></div>`;

  const stage = $('#stage'), sheet = $('#sheet'), marginEl = $('#sheetMargin'), layoutEl = $('#layout');
  layoutEl.style.overflow = 'hidden';

  /* ---------- 主渲染 ---------- */
  function render() {
    // 纸张尺寸(mm)
    let [pw, ph] = PAPERS[S.paper];
    if (S.orient === 'landscape') [pw, ph] = [ph, pw];

    // 适应台面
    const padW = 90, padH = 130;   // 含上下浮标留白
    const availW = Math.max(120, stage.clientWidth - padW);
    const availH = Math.max(120, stage.clientHeight - padH);
    const sFit = Math.min(availW / pw, availH / ph);
    const px = sFit * zoomK;        // px / mm

    const sheetW = pw * px, sheetH = ph * px;
    sheet.style.width = sheetW + 'px';
    sheet.style.height = sheetH + 'px';

    // 边距(borderless → 0)
    const m = S.borderless ? { t: 0, r: 0, b: 0, l: 0 } : { t: S.mT, r: S.mR, b: S.mB, l: S.mL };
    const mTp = m.t * px, mRp = m.r * px, mBp = m.b * px, mLp = m.l * px;
    sheet.classList.toggle('borderless', S.borderless);
    marginEl.style.top = mTp + 'px'; marginEl.style.left = mLp + 'px';
    marginEl.style.right = mRp + 'px'; marginEl.style.bottom = mBp + 'px';

    // 可打印区(相对纸张)
    const printX = mLp, printY = mTp;
    const printW = sheetW - mLp - mRp, printH = sheetH - mTp - mBp;

    // 版式 → 列/行
    let cols, rows;
    if (S.layout === 'single') { cols = 1; rows = 1; }
    else if (S.layout === 'nup') {
      let [c, r] = NUP_GRID[S.nup];
      if (S.orient === 'landscape') [c, r] = [r, c];
      cols = c; rows = r;
    } else { // contact
      cols = S.cols;
      const gpx0 = S.gutter * px;
      const cw = (printW - (cols - 1) * gpx0) / cols;
      const targetH = cw / IMG_ASPECT;
      rows = Math.max(1, Math.floor((printH + gpx0) / (targetH + gpx0)));
    }
    lastCols = cols; lastRows = rows;
    perPage = S.layout === 'single' ? 1 : cols * rows;

    // 分页
    pagesPerCopy = Math.max(1, Math.ceil(COUNT / perPage));
    if (S.page > pagesPerCopy) S.page = pagesPerCopy;

    // 网格容器
    const gpx = (S.layout === 'single') ? 0 : S.gutter * px;
    layoutEl.style.left = printX + 'px'; layoutEl.style.top = printY + 'px';
    layoutEl.style.width = printW + 'px'; layoutEl.style.height = printH + 'px';
    layoutEl.style.gridTemplateColumns = `repeat(${cols}, 1fr)`;
    layoutEl.style.gridTemplateRows = `repeat(${rows}, 1fr)`;
    layoutEl.style.gap = gpx + 'px';

    // 单元尺寸(px)
    const cellW = (printW - (cols - 1) * gpx) / cols;
    const cellH = (printH - (rows - 1) * gpx) / rows;

    // 重建单元
    layoutEl.innerHTML = '';
    const start = (S.page - 1) * perPage;
    for (let i = 0; i < cols * rows; i++) {
      const cell = document.createElement('div');
      cell.className = 'cell';
      const idx = start + i;            // 0-based 图序
      if (idx >= COUNT && S.layout !== 'single') {
        // 多版/联系表的尾页空位
        layoutEl.appendChild(cell);
        continue;
      }
      // 计算图像框
      const box = imgBox(cellW, cellH);
      const img = document.createElement('div');
      img.className = 'cell-img';
      img.style.width = box.w + 'px';
      img.style.height = box.h + 'px';
      img.innerHTML = SCENE +
        `<span class="cell-num">${String((idx % COUNT) + 1).padStart(2, '0')}</span>` +
        `<span class="cell-name">harbor_${String((idx % COUNT) + 1).padStart(2, '0')}.jpg</span>`;
      // 居中 / 左上(仅单张 fit 系列有意义)
      if (S.layout === 'single' && !S.center && S.scale !== 'fill') {
        cell.style.placeItems = 'start';
      }
      cell.appendChild(img);
      layoutEl.appendChild(cell);
    }

    // 灰度
    sheet.classList.toggle('gray', S.color === 'gray');
    // 标记
    sheet.classList.toggle('show-crop', S.cropMarks && !S.borderless);
    sheet.classList.toggle('show-name', S.showName);
    sheet.classList.toggle('show-num', S.showNum);
    positionCrops(sheetW, sheetH, mTp, mRp, mBp, mLp);

    // 浮标 / 摘要 / 分页 UI
    updateChips(pw, ph);
    updatePageUI();
    updateSummary();
  }

  // 图像框:依缩放模式在单元内定位
  function imgBox(cw, ch) {
    if (S.layout === 'single') {
      if (S.scale === 'fill' || S.borderless) {           // 满版裁切
        return { w: cw, h: ch };
      }
      if (S.scale === 'actual') {                          // 100%,通常超出可打印区
        const w = cw * 1.4; return { w, h: w / IMG_ASPECT };
      }
      // fit / custom
      let w = Math.min(cw, ch * IMG_ASPECT);
      let h = w / IMG_ASPECT;
      if (S.scale === 'custom') { const k = S.scalepct / 100; w *= k; h *= k; }
      return { w, h };
    }
    // 多版 / 联系表:单元内 contain,可旋转适应
    let asp = IMG_ASPECT;
    if (S.rotateFit && ch > cw) asp = 1 / IMG_ASPECT;      // 竖单元 → 转向竖图
    if (S.scale === 'fill') return { w: cw, h: ch };
    let w = Math.min(cw, ch * asp);
    let h = w / asp;
    return { w, h };
  }

  function positionCrops(sw, sh, t, r, b, l) {
    const set = (sel, x, y) => { const e = $(sel); e.style.left = x + 'px'; e.style.top = y + 'px'; e.style.right = 'auto'; e.style.bottom = 'auto'; };
    set('.cropmark.tl', l - 13, t - 13);
    set('.cropmark.tr', sw - r, t - 13);
    set('.cropmark.bl', l - 13, sh - b);
    set('.cropmark.br', sw - r, sh - b);
  }

  function updateChips(pw, ph) {
    $('#chipName').textContent = PAPERS[S.paper][2];
    const isInch = S.paper === '4x6' || S.paper === '5x7';
    $('#chipDim').textContent = isInch
      ? (S.paper === '4x6' ? '102 × 152 mm' : '127 × 178 mm')
      : `${Math.round(pw)} × ${Math.round(ph)} mm`;
    $('#chipOri').textContent = S.orient === 'portrait' ? '纵向' : '横向';
  }

  function updatePageUI() {
    $('#pgLbl').textContent = `第 ${S.page} 页 / 共 ${pagesPerCopy} 页`;
    $('#pgFirst').disabled = $('#pgPrev').disabled = S.page <= 1;
    $('#pgNext').disabled = $('#pgLast').disabled = S.page >= pagesPerCopy;
  }

  function updateSummary() {
    const [pw, ph] = PAPERS[S.paper];
    $('#sumPaper').textContent = `${PAPERS[S.paper][2]} · ${Math.round(S.orient === 'portrait' ? pw : ph)}×${Math.round(S.orient === 'portrait' ? ph : pw)}mm`;
    let lay;
    if (S.layout === 'single') lay = '单张 · 1 图/页';
    else if (S.layout === 'nup') lay = `多版 ${S.nup} 合 1 · ${perPage} 图/页`;
    else lay = `联系表 ${lastCols}×${lastRows} · ${perPage} 图/页`;
    $('#sumLayout').textContent = lay;

    const totalPages = pagesPerCopy * S.copies;
    const paperName = S.borderless ? '无边照片纸' : '光面照片纸';
    $('#sumSheets').textContent = `${totalPages} 张 ${paperName}`;
    // 耗时估算:照片纸约 28s/页,联系表略快
    const sec = (S.layout === 'contact' ? 22 : 30) * totalPages;
    $('#sumTime').textContent = sec < 90 ? `~${sec} 秒` : `~${Math.round(sec / 60)} 分`;
    $('#sumPages').textContent = totalPages;
    $('#srcFile').textContent = `已选 ${COUNT} 张 · 港口日出辑`;
  }

  /* ---------- 缩放 HUD(纸张台面) ---------- */
  const Z = [0.5, 0.66, 0.8, 1, 1.25, 1.5, 2];
  function zlabel() { $('.zoom .z').textContent = zoomK === 1 ? '适应' : Math.round(zoomK * 100) + '%'; }
  $('[data-z="in"]').addEventListener('click', () => { zoomK = Z[Math.min(Z.length - 1, Z.indexOf(zoomK) + 1)] || 1; zlabel(); render(); });
  $('[data-z="out"]').addEventListener('click', () => { zoomK = Z[Math.max(0, Z.indexOf(zoomK) - 1)]; zlabel(); render(); });
  $('[data-z="fit"]').addEventListener('click', () => { zoomK = 1; zlabel(); render(); toast('适应窗口', 'i-fit'); });

  /* ---------- 下拉菜单 ---------- */
  const MENUS = {
    printer: { sel: '#printerSel', items: [
        { v: 'EPSON SureColor P700' }, { v: 'Canon PIXMA PRO-200' }, { v: 'HP DesignJet Z9+', sub: '大幅面' },
        { v: '存为 PDF', sub: '虚拟' }, { v: '系统默认打印机' }],
      apply(v) { const pdf = v === '存为 PDF'; $('#prnState').textContent = pdf ? '虚拟设备' : '就绪'; } },
    paper: { sel: '#paperSel', items: Object.keys(PAPERS).map(k => ({ v: k, label: paperLabel(k) })),
      apply(v) { S.paper = v; render(); } },
    cms: { sel: '#cmsSel', items: [{ v: '由 JanusPic 管理' }, { v: '由打印机管理' }, { v: '无色彩管理', sub: '关' }],
      apply(v) { const off = v === '由打印机管理' || v === '无色彩管理'; $('#iccSel').style.opacity = off ? '.5' : '1'; } },
    icc: { sel: '#iccSel', items: [{ v: 'SC-P700 Glossy Photo' }, { v: 'SC-P700 Luster' }, { v: 'SC-P700 Matte' }, { v: 'sRGB IEC61966-2.1' }, { v: 'Adobe RGB (1998)' }] },
    intent: { sel: '#intentSel', items: [{ v: '可感知', sub: '推荐' }, { v: '相对比色' }, { v: '饱和度' }, { v: '绝对比色' }] },
  };
  let openMenu = null;
  function closeMenu() { if (openMenu) { openMenu.el.remove(); $(openMenu.cfg.sel).classList.remove('open'); openMenu = null; } }
  function openMenuFor(name) {
    closeMenu();
    const cfg = MENUS[name], trigger = $(cfg.sel);
    const cur = trigger.firstChild.textContent.trim();
    const menu = document.createElement('div');
    menu.className = 'rawmenu show';
    menu.innerHTML = cfg.items.map(it => {
      const label = it.label || it.v;
      return `<div class="mi ${label === cur ? 'on' : ''}" data-v="${it.v}" data-label="${label}">${label}${it.sub ? `<small>${it.sub}</small>` : ''}</div>`;
    }).join('');
    document.body.appendChild(menu);
    const r = trigger.getBoundingClientRect();
    menu.style.left = r.left + 'px';
    menu.style.top = (r.bottom + 5) + 'px';
    menu.style.minWidth = r.width + 'px';
    trigger.classList.add('open');
    menu.addEventListener('click', e => {
      const mi = e.target.closest('.mi'); if (!mi) return;
      trigger.firstChild.textContent = mi.dataset.label + ' ';
      cfg.apply && cfg.apply(mi.dataset.v);
      closeMenu();
    });
    openMenu = { el: menu, cfg };
  }
  $$('[data-menu]').forEach(t => t.addEventListener('click', e => {
    e.stopPropagation();
    const name = t.dataset.menu;
    if (openMenu && openMenu.cfg === MENUS[name]) { closeMenu(); return; }
    openMenuFor(name);
  }));
  document.addEventListener('click', closeMenu);
  window.addEventListener('resize', () => { closeMenu(); render(); });

  /* ---------- 方向 ---------- */
  $('#oriSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    $$('#oriSeg button').forEach(x => x.classList.toggle('on', x === b));
    S.orient = b.dataset.v; render();
  });

  /* ---------- 版式 ---------- */
  function syncLayoutSubs() {
    $('#subNup').style.display = S.layout === 'nup' ? '' : 'none';
    $('#subContact').style.display = S.layout === 'contact' ? '' : 'none';
    $('#subGutter').style.display = S.layout === 'single' ? 'none' : '';
  }
  $$('#layCards .lay-card').forEach(c => c.addEventListener('click', () => {
    $$('#layCards .lay-card').forEach(x => x.classList.toggle('on', x === c));
    S.layout = c.dataset.l; S.page = 1; syncLayoutSubs(); render();
  }));
  $('#nupSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    $$('#nupSeg button').forEach(x => x.classList.toggle('on', x === b));
    S.nup = +b.dataset.v; S.page = 1; render();
  });

  /* ---------- 缩放 ---------- */
  function syncScaleSubs() {
    $('#subScale').style.display = S.scale === 'custom' ? '' : 'none';
    $('#centerRow').style.display = (S.scale === 'fill') ? 'none' : '';
  }
  $('#scaleSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    $$('#scaleSeg button').forEach(x => x.classList.toggle('on', x === b));
    S.scale = b.dataset.v; syncScaleSubs(); render();
  });

  /* ---------- 页边距 ---------- */
  const MF = { mT: $('#mT'), mR: $('#mR'), mB: $('#mB'), mL: $('#mL') };
  function readMargins() { ['mT', 'mR', 'mB', 'mL'].forEach(k => { S[k] = Math.max(0, Math.min(60, +MF[k].value || 0)); }); }
  function writeMargins() { ['mT', 'mR', 'mB', 'mL'].forEach(k => MF[k].value = S[k]); }
  Object.entries(MF).forEach(([k, inp]) => inp.addEventListener('input', () => {
    let v = Math.max(0, Math.min(60, +inp.value || 0));
    if (S.marginLink) { S.mT = S.mR = S.mB = S.mL = v; writeMargins(); }
    else S[k] = v;
    $$('.chips[data-group=marginpreset] .chip2').forEach(x => x.classList.remove('on'));
    render();
  }));
  $('#mLock').addEventListener('click', () => {
    S.marginLink = !S.marginLink;
    $('#mLock').classList.toggle('on', S.marginLink);
    $('#mLock use').setAttribute('href', S.marginLink ? '#i-link' : '#i-unlock');
    if (S.marginLink) { S.mR = S.mB = S.mL = S.mT; writeMargins(); render(); }
  });
  const MARGIN_PRE = { '无': 0, '默认': 12, '窄': 6, '宽': 24 };
  $$('.chips[data-group=marginpreset] .chip2').forEach(c => c.addEventListener('click', () => {
    $$('.chips[data-group=marginpreset] .chip2').forEach(x => x.classList.remove('on')); c.classList.add('on');
    const v = MARGIN_PRE[c.textContent]; S.mT = S.mR = S.mB = S.mL = v; writeMargins(); render();
  }));
  $('#marginReset').addEventListener('click', () => {
    S.mT = S.mR = S.mB = S.mL = 12; writeMargins();
    $$('.chips[data-group=marginpreset] .chip2').forEach(x => x.classList.toggle('on', x.textContent === '默认'));
    render();
  });

  /* ---------- 份数 ---------- */
  const copInp = $('#copies');
  function setCopies(n) { S.copies = Math.max(1, Math.min(99, n | 0)); copInp.value = S.copies; render(); }
  $('#copMinus').addEventListener('click', () => setCopies(S.copies - 1));
  $('#copPlus').addEventListener('click', () => setCopies(S.copies + 1));
  copInp.addEventListener('input', () => setCopies(+copInp.value || 1));

  /* ---------- 输出 / 色彩 ---------- */
  $('#colorSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    $$('#colorSeg button').forEach(x => x.classList.toggle('on', x === b));
    S.color = b.dataset.v; render();
  });
  $$('#sharpSeg button').forEach(b => b.addEventListener('click', () => {
    $$('#sharpSeg button').forEach(x => x.classList.toggle('on', x === b));
  }));

  /* ---------- 通用开关 ---------- */
  const TOGGLES = {
    tBorderless: v => { S.borderless = v; },
    tRotate: v => { S.rotateFit = v; },
    tCenter: v => { S.center = v; },
    tCollate: () => {},
    tReverse: () => {},
    tCrop: v => { S.cropMarks = v; },
    tName: v => { S.showName = v; },
    tNum: v => { S.showNum = v; },
  };
  Object.entries(TOGGLES).forEach(([id, fn]) => {
    const el = $('#' + id); if (!el) return;
    el.addEventListener('click', () => { el.classList.toggle('on'); fn(el.classList.contains('on')); render(); });
  });

  /* ---------- 分页 ---------- */
  $('#pgFirst').addEventListener('click', () => { S.page = 1; render(); });
  $('#pgPrev').addEventListener('click', () => { S.page = Math.max(1, S.page - 1); render(); });
  $('#pgNext').addEventListener('click', () => { S.page = Math.min(pagesPerCopy, S.page + 1); render(); });
  $('#pgLast').addEventListener('click', () => { S.page = pagesPerCopy; render(); });

  /* ---------- 底栏 ---------- */
  $('#btnReset').addEventListener('click', () => { toast('已恢复默认打印设置', 'i-rotate-ccw'); });
  $$('.ws-close, #btnCancel').forEach(b => b.addEventListener('click', () => toast('已取消')));
  $('#btnPrint').addEventListener('click', () => {
    toast(`发送至打印机 · 共 ${pagesPerCopy * S.copies} 页`, 'i-print');
  });
  $('#btnPrintMore').addEventListener('click', e => { e.stopPropagation(); toast('存为 PDF / 打印到文件…', 'i-download'); });

  /* ---------- init ---------- */
  initSliders(document, (sl) => {
    const k = sl.dataset.key;
    if (k === 'cols') S.cols = sval('cols');
    else if (k === 'gutter') S.gutter = sval('gutter');
    else if (k === 'scalepct') S.scalepct = sval('scalepct');
    render();
  });
  S.cols = sval('cols') || 5;
  S.gutter = sval('gutter');
  S.scalepct = sval('scalepct') || 100;
  syncLayoutSubs(); syncScaleSubs(); zlabel();
  // 首帧:直接渲染 + 多重兜底(隐藏/零尺寸 iframe 冷加载)
  render();
  requestAnimationFrame(render);
  window.addEventListener('load', render);
  setTimeout(render, 120);
  if (window.ResizeObserver) {
    let seen = false;
    new ResizeObserver(() => { if (stage.clientWidth && stage.clientHeight) { render(); if (!seen) seen = true; } }).observe(stage);
  }
})();
