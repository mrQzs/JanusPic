/* ============================================================
   JanusPic · 格式转换 / RAW 冲洗 P22 — 交互
   RGB 直方图 + 溢出灯 · Kelvin 白平衡 · 影调还原实时预览 ·
   下拉菜单(相机配置 / 白平衡 / 色彩空间) · 输出格式与体积估算。
   依赖 plugins.js 暴露的 window.JP。
   ============================================================ */
(function () {
  const { $, $$, toast, wireTheme, wireZoom, wireCompare, wireCollapse, initSliders, sval, paintSlider } = window.JP;
  wireTheme(); wireZoom(); wireCollapse();

  const after = $('#cvAfter');
  const sceneBefore = $('#sceneBefore');

  /* ---------- RGB 直方图(SVG) ---------- */
  function gauss(x, mu, sig, amp) { return amp * Math.exp(-Math.pow((x - mu) / sig, 2)); }
  function buildHisto() {
    const W = 100, H = 100, N = 64;
    // 偏亮的日出场景:中高调为主 + 高光堆积
    const chans = {
      r: x => gauss(x, .54, .18, .72) + gauss(x, .86, .09, .55) + .04,
      g: x => gauss(x, .48, .19, .66) + gauss(x, .82, .10, .34) + .04,
      b: x => gauss(x, .40, .20, .60) + gauss(x, .78, .12, .20) + .05,
    };
    const path = f => {
      let d = `M0 ${H}`;
      for (let i = 0; i <= N; i++) { const x = i / N; d += ` L${(x * W).toFixed(1)} ${(H - Math.min(1, f(x)) * H).toFixed(1)}`; }
      return d + ` L${W} ${H} Z`;
    };
    const cols = { r: '#e8483c', g: '#36b37e', b: '#3b82f6' };
    $('#histo').innerHTML =
      `<svg viewBox="0 0 100 100" preserveAspectRatio="none" style="width:100%;height:100%;display:block;background:#14171e">
        <g stroke="#ffffff" stroke-opacity="0.08" stroke-width="0.5">
          <line x1="25" y1="0" x2="25" y2="100"/><line x1="50" y1="0" x2="50" y2="100"/><line x1="75" y1="0" x2="75" y2="100"/>
        </g>
        ${['r', 'g', 'b'].map(c => `<path d="${path(chans[c])}" fill="${cols[c]}" opacity="0.72" style="mix-blend-mode:screen"/>`).join('')}
      </svg>`;
  }
  buildHisto();

  /* ---------- before = 未冲洗的平 RAW ---------- */
  sceneBefore.style.filter = 'saturate(.42) contrast(.78) brightness(.92) sepia(.04)';

  /* ---------- 实时冲洗预览 ---------- */
  function recompute() {
    const ex = sval('exposure'), co = sval('contrast'), hi = sval('highlights'), sh = sval('shadows'),
      wh = sval('whites'), bl = sval('blacks'), tex = sval('texture'), cl = sval('clarity'),
      dh = sval('dehaze'), vi = sval('vibrance'), sa = sval('saturation'),
      kelvin = sval('temp'), tint = sval('tint');

    const bright = 1 + ex / 130 + sh / 620 - hi / 880 + wh / 1100 - bl / 1500;
    const contrastF = 1 + co / 125 + cl / 560 + dh / 460 + tex / 1400;
    const satF = Math.max(0, 1 + vi / 150 + sa / 125 + dh / 700);
    const tempDelta = (kelvin - 5200) / 5200;           // 暖正冷负
    const sepiaF = Math.max(0, Math.min(.55, tempDelta * 0.42 + dh / 520));
    const hue = (-tempDelta * 8 + tint * 0.16).toFixed(1);

    after.style.filter =
      `brightness(${bright.toFixed(3)}) contrast(${contrastF.toFixed(3)}) saturate(${satF.toFixed(3)}) ` +
      `sepia(${sepiaF.toFixed(3)}) hue-rotate(${hue}deg)`;

    // 直方图溢出灯
    const clipHi = hi > -20 || wh > 30 || ex > 55;
    const clipSh = bl < -40 || sh < -30;
    $('#clipHi').classList.toggle('on', clipHi);
    $('#clipSh').classList.toggle('on', clipSh);

    updateOutput();
  }

  /* ---------- 输出格式 / 体积估算 ---------- */
  let fmt = 'jpg', cs = 'sRGB', bit = '8';
  const FMT_BIT = { jpg: ['8'], heic: ['8', '10'], tiff: ['8', '16'], dng: ['16'] };
  const FMT_NAME = { jpg: 'JPG', heic: 'HEIC', tiff: 'TIFF', dng: 'DNG' };

  function estSize() {
    const q = sval('quality') / 100;
    if (fmt === 'jpg') return 2.0 + q * 9.5;                       // ~2–11 MB
    if (fmt === 'heic') return 1.2 + q * 4.2;                      // ~1.2–5.4 MB
    if (fmt === 'tiff') return bit === '16' ? 137 : 69;           // 无损大
    if (fmt === 'dng') return 51.5;                                // 近原 RAW
    return 6;
  }
  function fmtSize(mb) { return mb >= 100 ? Math.round(mb) + ' MB' : mb.toFixed(1) + ' MB'; }
  function updateOutput() {
    const mb = estSize();
    $('#outSize').textContent = '~' + fmtSize(mb);
    $('#outBar').style.width = Math.max(4, Math.min(100, mb / 150 * 100)) + '%';
    $('#outDesc').textContent = `${FMT_NAME[fmt]} · ${cs} · ${bit}-bit`;
    // 质量条仅对有损格式可用
    const lossy = fmt === 'jpg' || fmt === 'heic';
    $('#qualityCtrl').style.display = lossy ? '' : 'none';
  }

  // 格式卡片
  $$('#fmtRow .fmt-card').forEach(c => c.addEventListener('click', () => {
    $$('#fmtRow .fmt-card').forEach(x => x.classList.remove('on')); c.classList.add('on');
    fmt = c.dataset.f;
    // 自动校正位深
    const allowed = FMT_BIT[fmt];
    if (!allowed.includes(bit)) { bit = allowed[allowed.length - 1]; syncBitSeg(); }
    updateOutput();
  }));
  function syncBitSeg() { $$('#bitSeg button').forEach(b => b.classList.toggle('on', b.dataset.v === bit)); }
  $('#bitSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    if (!FMT_BIT[fmt].includes(b.dataset.v)) { toast(`${FMT_NAME[fmt]} 不支持 ${b.dataset.v}-bit`, 'i-info'); return; }
    bit = b.dataset.v; syncBitSeg(); updateOutput();
  });

  /* ---------- 下拉菜单 ---------- */
  const MENUS = {
    profile: { sel: '#profileSel', items: ['Adobe 标准', '相机风景', '相机人像', '相机中性', '相机鲜艳', '单色'], on: 'Adobe 标准',
      apply: v => { if (v === '单色') { $('.slider[data-key=saturation] input').value = -100; paint('saturation'); $('.slider[data-key=vibrance] input').value = -100; paint('vibrance'); } recompute(); } },
    wb: { sel: '#wbSel', items: ['拍摄设置', '自动', '日光', '阴天', '阴影', '钨丝灯', '荧光灯', '自定义'], on: '拍摄设置',
      kv: { '拍摄设置': [5200, 6], '自动': [5450, 2], '日光': [5500, 8], '阴天': [6500, 10], '阴影': [7500, 12], '钨丝灯': [2850, -2], '荧光灯': [3800, 18], '自定义': [5200, 6] },
      apply: function (v) { const [k, t] = this.kv[v]; $('.slider[data-key=temp] input').value = k; paint('temp'); $('.slider[data-key=tint] input').value = t; paint('tint'); recompute(); } },
    cs: { sel: '#csSel', items: ['sRGB', 'Adobe RGB', 'Display P3', 'ProPhoto RGB'], on: 'sRGB', sub: { 'sRGB': '网页', 'Adobe RGB': '印刷', 'Display P3': '广色域', 'ProPhoto RGB': '存档' },
      apply: v => { cs = v; updateOutput(); } },
  };
  function paint(key) { paintSlider($(`.slider[data-key="${key}"]`)); }

  let openMenu = null;
  function closeMenu() { if (openMenu) { openMenu.el.remove(); $(openMenu.cfg.sel).classList.remove('open'); openMenu = null; } }
  function openMenuFor(name) {
    closeMenu();
    const cfg = MENUS[name];
    const trigger = $(cfg.sel);
    const cur = trigger.firstChild.textContent.trim();
    const menu = document.createElement('div');
    menu.className = 'rawmenu show';
    menu.innerHTML = cfg.items.map(it =>
      `<div class="mi ${it === cur ? 'on' : ''}" data-v="${it}">${it}${cfg.sub && cfg.sub[it] ? `<small>${cfg.sub[it]}</small>` : ''}</div>`).join('');
    document.body.appendChild(menu);
    const r = trigger.getBoundingClientRect();
    menu.style.left = r.left + 'px';
    menu.style.top = (r.bottom + 5) + 'px';
    menu.style.minWidth = r.width + 'px';
    trigger.classList.add('open');
    menu.addEventListener('click', e => {
      const mi = e.target.closest('.mi'); if (!mi) return;
      trigger.firstChild.textContent = mi.dataset.v + ' ';
      cfg.apply.call(cfg, mi.dataset.v);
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
  window.addEventListener('resize', closeMenu);

  /* ---------- 镜头校正开关 ---------- */
  $$('[data-toggle]').forEach(s => s.addEventListener('click', () => s.classList.toggle('on')));

  /* ---------- 段重置 ---------- */
  $$('[data-reset-sec]').forEach(btn => btn.addEventListener('click', () => {
    const sec = btn.closest('.sec');
    $$('.slider', sec).forEach(sl => {
      const i = $('input', sl);
      if (sl.dataset.bip === '1') i.value = 0;
      else if (sl.dataset.reset != null) i.value = sl.dataset.reset;
      else if (sl.dataset.key === 'temp') i.value = 5200;
      paintSlider(sl);
    });
    recompute();
  }));

  /* ---------- 冲洗预设 ---------- */
  const PRESETS = {
    '自动冲洗': { exposure: 35, contrast: 18, highlights: -58, shadows: 44, whites: 10, blacks: -14, texture: 14, clarity: 20, dehaze: 16, vibrance: 28, saturation: 6 },
    '中性': { exposure: 8, contrast: 0, highlights: 0, shadows: 0, whites: 0, blacks: 0, texture: 0, clarity: 0, dehaze: 0, vibrance: 0, saturation: 0 },
    '风光增强': { exposure: 20, contrast: 30, highlights: -70, shadows: 50, whites: 24, blacks: -28, texture: 30, clarity: 42, dehaze: 38, vibrance: 44, saturation: 14 },
    '人像': { exposure: 28, contrast: 8, highlights: -34, shadows: 30, whites: 6, blacks: -8, texture: -12, clarity: -8, dehaze: 4, vibrance: 20, saturation: 4 },
    '高动态': { exposure: 24, contrast: 6, highlights: -88, shadows: 78, whites: 18, blacks: -22, texture: 22, clarity: 30, dehaze: 30, vibrance: 30, saturation: 8 },
    '黑白': { exposure: 22, contrast: 26, highlights: -40, shadows: 36, whites: 14, blacks: -20, texture: 24, clarity: 34, dehaze: 18, vibrance: -100, saturation: -100 },
  };
  $$('.chips[data-group=rawpreset] .chip2').forEach(c => c.addEventListener('click', () => {
    $$('.chips[data-group=rawpreset] .chip2').forEach(x => x.classList.remove('on')); c.classList.add('on');
    const p = PRESETS[c.textContent]; if (!p) return;
    Object.entries(p).forEach(([k, v]) => { const i = $(`.slider[data-key="${k}"] input`); if (i) { i.value = v; paint(k); } });
    recompute();
    toast('已套用冲洗预设 · ' + c.textContent, 'i-enhance');
  }));

  /* ---------- 取色 / 关闭 ---------- */
  $('#wbPick').addEventListener('click', () => toast('点击画布中性灰区域设定白平衡', 'i-pick'));
  $$('.ws-close, #btnCancel').forEach(b => b.addEventListener('click', () => toast('已取消')));

  /* ---------- 底栏 ---------- */
  let undo = 4;
  $('#btnUndo').addEventListener('click', () => { if (undo > 0) { undo--; toast('已撤销', 'i-rotate-ccw'); } });
  $('#btnRedo').addEventListener('click', () => { undo++; toast('已重做', 'i-rotate-cw'); });
  $('#btnReset').addEventListener('click', () => {
    $$('[data-reset-sec]').forEach(b => b.click());
    toast('已重置全部冲洗参数', 'i-rotate-ccw');
  });
  $('#btnApply').addEventListener('click', () => {
    const mb = estSize();
    toast(`冲洗导出 · ${FMT_NAME[fmt]} ${cs} ${bit}-bit · ~${fmtSize(mb)}`, 'i-download');
  });
  $('#btnBatch').addEventListener('click', () => toast('批量冲洗当前文件夹的 RAW…', 'i-grid'));

  /* ---------- init ---------- */
  initSliders(document, recompute);
  wireCompare(recompute);
  syncBitSeg();
  recompute();
})();
