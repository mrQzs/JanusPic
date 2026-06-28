/* ============================================================
   JanusPic · 调色 P13 — 交互
   直方图(RGB) · 白平衡(吸管/预设) · 基础影调 · 色调曲线(可拖) · HSL
   ============================================================ */
(function () {
  const { $, $$, toast, sval } = window.JP;
  const after = $('#cvAfter');

  /* ---------- 通用初始化（在所有定义之后，见文件底部 boot()） ---------- */

  /* ---------- 直方图 RGB ---------- */
  function gauss(x, mu, sig, amp) { return amp * Math.exp(-Math.pow((x - mu) / sig, 2)); }
  function buildHisto() {
    const N = 64, W = 100, H = 100;
    const chans = {
      r: x => gauss(x, .52, .16, .85) + gauss(x, .82, .07, .5) + .05,
      g: x => gauss(x, .46, .18, .80) + gauss(x, .70, .10, .35) + .05,
      b: x => gauss(x, .38, .20, .72) + gauss(x, .60, .12, .30) + .06,
    };
    const cols = { r: 'oklch(0.62 0.20 25)', g: 'oklch(0.66 0.16 150)', b: 'oklch(0.62 0.15 255)' };
    function path(fn) {
      let d = `M 0 ${H} `;
      for (let i = 0; i <= N; i++) { const x = i / N; d += `L ${(x * W).toFixed(2)} ${(H - Math.min(1, fn(x)) * H).toFixed(2)} `; }
      d += `L ${W} ${H} Z`; return d;
    }
    const svg = `<svg viewBox="0 0 ${W} ${H}" preserveAspectRatio="none" style="width:100%;height:100%;display:block">
      <rect x="0" y="0" width="${W}" height="${H}" fill="oklch(0.20 0.02 250)"/>
      <g class="hgrid" stroke="oklch(1 0 0 / 0.08)" stroke-width="0.5">
        <line x1="25" y1="0" x2="25" y2="100"/><line x1="50" y1="0" x2="50" y2="100"/><line x1="75" y1="0" x2="75" y2="100"/>
      </g>
      ${['r', 'g', 'b'].map(c => `<path d="${path(chans[c])}" fill="${cols[c]}" opacity="0.62" style="mix-blend-mode:screen"/>`).join('')}
    </svg>`;
    $('#histo').innerHTML = svg;
  }
  buildHisto();

  /* ---------- 色调曲线 ---------- */
  const CURVE_COL = { rgb: 'var(--text)', r: 'oklch(0.62 0.20 25)', g: 'oklch(0.62 0.16 150)', b: 'oklch(0.60 0.15 255)' };
  const curves = { rgb: idCurve(), r: idLine(), g: idLine(), b: idLine() };
  function idLine() { return [{ x: 0, y: 0 }, { x: 1, y: 1 }]; }
  function idCurve() { return [{ x: 0, y: 0 }, { x: 0.28, y: 0.22 }, { x: 0.75, y: 0.82 }, { x: 1, y: 1 }]; }
  let chan = 'rgb';

  const box = $('#curveBox');
  const NS = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(NS, 'svg');
  svg.setAttribute('viewBox', '0 0 100 100');
  svg.setAttribute('preserveAspectRatio', 'none');
  box.appendChild(svg);

  function evalCurve(pts, x) {
    const p = [...pts].sort((a, b) => a.x - b.x);
    if (x <= p[0].x) return p[0].y;
    if (x >= p[p.length - 1].x) return p[p.length - 1].y;
    for (let i = 0; i < p.length - 1; i++) {
      if (x >= p[i].x && x <= p[i + 1].x) {
        const t = (x - p[i].x) / (p[i + 1].x - p[i].x);
        const tt = t * t * (3 - 2 * t); // smoothstep
        return p[i].y + (p[i + 1].y - p[i].y) * tt;
      }
    }
    return x;
  }
  function smoothPath(pts) {
    const p = [...pts].sort((a, b) => a.x - b.x).map(q => ({ x: q.x * 100, y: (1 - q.y) * 100 }));
    if (p.length < 2) return '';
    let d = `M ${p[0].x} ${p[0].y}`;
    for (let i = 0; i < p.length - 1; i++) {
      const p0 = p[i - 1] || p[i], p1 = p[i], p2 = p[i + 1], p3 = p[i + 2] || p[i + 1];
      const c1x = p1.x + (p2.x - p0.x) / 6, c1y = p1.y + (p2.y - p0.y) / 6;
      const c2x = p2.x - (p3.x - p1.x) / 6, c2y = p2.y - (p3.y - p1.y) / 6;
      d += ` C ${c1x.toFixed(2)} ${c1y.toFixed(2)}, ${c2x.toFixed(2)} ${c2y.toFixed(2)}, ${p2.x.toFixed(2)} ${p2.y.toFixed(2)}`;
    }
    return d;
  }
  function drawCurve() {
    const pts = curves[chan];
    let html = `<g class="curve-grid">`;
    for (let i = 1; i < 4; i++) { const v = i * 25; html += `<line x1="${v}" y1="0" x2="${v}" y2="100"/><line x1="0" y1="${v}" x2="100" y2="${v}"/>`; }
    html += `</g>`;
    // mini histogram backdrop
    html += `<path class="curve-hist" d="M0 100 C 30 100, 35 30, 52 34 S 78 96, 100 96 L 100 100 Z"/>`;
    html += `<line class="curve-diag" x1="0" y1="100" x2="100" y2="0"/>`;
    html += `<path class="curve-path" d="${smoothPath(pts)}" stroke="${CURVE_COL[chan]}"/>`;
    pts.forEach((pt, i) => {
      html += `<circle class="curve-pt" data-i="${i}" cx="${(pt.x * 100).toFixed(2)}" cy="${((1 - pt.y) * 100).toFixed(2)}" r="3.4" stroke="${CURVE_COL[chan]}"/>`;
    });
    svg.innerHTML = html;
    bindPoints();
  }
  function bindPoints() {
    $$('.curve-pt', svg).forEach(c => {
      c.addEventListener('pointerdown', startDrag);
      c.addEventListener('dblclick', e => {
        const i = +c.dataset.i, pts = curves[chan];
        if (i > 0 && i < pts.length - 1) { pts.splice(i, 1); drawCurve(); recompute(); }
      });
    });
  }
  let dragI = -1;
  function startDrag(e) {
    dragI = +e.target.dataset.i; e.target.setPointerCapture(e.pointerId);
    e.target.addEventListener('pointermove', onDrag);
    e.target.addEventListener('pointerup', () => { dragI = -1; e.target.removeEventListener('pointermove', onDrag); });
  }
  function onDrag(e) {
    if (dragI < 0) return;
    const r = box.getBoundingClientRect();
    let x = (e.clientX - r.left) / r.width, y = 1 - (e.clientY - r.top) / r.height;
    x = Math.max(0, Math.min(1, x)); y = Math.max(0, Math.min(1, y));
    const pts = curves[chan];
    if (dragI === 0) x = 0; else if (dragI === pts.length - 1) x = 1;
    else x = Math.max(pts[dragI - 1].x + 0.02, Math.min(pts[dragI + 1].x - 0.02, x));
    pts[dragI] = { x, y };
    drawCurve(); recompute();
  }
  // click on svg to add point
  svg.addEventListener('pointerdown', e => {
    if (e.target.classList.contains('curve-pt')) return;
    const r = box.getBoundingClientRect();
    const x = Math.max(0.02, Math.min(0.98, (e.clientX - r.left) / r.width));
    const y = 1 - (e.clientY - r.top) / r.height;
    const pts = curves[chan];
    pts.push({ x, y }); pts.sort((a, b) => a.x - b.x);
    drawCurve(); recompute();
  });
  $$('#curveChan button').forEach(b => b.addEventListener('click', () => {
    $$('#curveChan button').forEach(x => x.classList.remove('on')); b.classList.add('on');
    chan = b.dataset.ch; drawCurve();
  }));
  $('#curveReset').addEventListener('click', e => { e.stopPropagation(); curves[chan] = chan === 'rgb' ? idCurve() : idLine(); drawCurve(); recompute(); });

  /* ---------- HSL ---------- */
  const HSL = [
    { k: '红', c: 'oklch(0.60 0.21 25)' }, { k: '橙', c: 'oklch(0.72 0.16 55)' },
    { k: '黄', c: 'oklch(0.85 0.16 95)' }, { k: '绿', c: 'oklch(0.66 0.16 150)' },
    { k: '青', c: 'oklch(0.70 0.11 200)' }, { k: '蓝', c: 'oklch(0.58 0.15 255)' },
    { k: '紫', c: 'oklch(0.55 0.16 300)' }, { k: '品红', c: 'oklch(0.60 0.18 350)' },
  ];
  const hslState = HSL.map(() => ({ h: 0, s: 0, l: 0 }));
  let hslSel = 0;
  $('#hslChannels').innerHTML = HSL.map((c, i) => `<span class="hsl-dot ${i === 0 ? 'on' : ''}" data-i="${i}" style="background:${c.c}"></span>`).join('');
  $$('#hslChannels .hsl-dot').forEach(d => d.addEventListener('click', () => {
    $$('#hslChannels .hsl-dot').forEach(x => x.classList.remove('on')); d.classList.add('on');
    hslSel = +d.dataset.i; loadHsl();
  }));
  function loadHsl() {
    $('#hslReadout').textContent = HSL[hslSel].k + '色通道';
    const st = hslState[hslSel];
    [['hsl_h', st.h], ['hsl_s', st.s], ['hsl_l', st.l]].forEach(([k, v]) => {
      const inp = $(`.slider[data-key="${k}"] input`); inp.value = v; JP.paintSlider(inp.closest('.slider'));
    });
  }
  ['hsl_h', 'hsl_s', 'hsl_l'].forEach(k => {
    const inp = $(`.slider[data-key="${k}"] input`);
    inp.addEventListener('input', () => {
      const st = hslState[hslSel];
      st[k.split('_')[1]] = +inp.value;
      recompute();
    });
  });

  /* ---------- 白平衡 吸管 / 预设 ---------- */
  const wbPresets = [['自动', 8, 0], ['日光', 12, 2], ['阴天', 24, 4], ['钨丝灯', -42, 6], ['荧光灯', -18, 18], ['闪光灯', 16, -2], ['自定义', null, null]];
  let wbIdx = 0;
  $('#wbPreset').addEventListener('click', () => {
    wbIdx = (wbIdx + 1) % wbPresets.length;
    const [name, t, ti] = wbPresets[wbIdx];
    $('#wbPreset').firstChild.textContent = name + ' ';
    if (t != null) { setSlider('temp', t); setSlider('tint', ti); recompute(); }
  });
  let pickOn = false;
  $('#wbPick').addEventListener('click', () => {
    pickOn = !pickOn;
    $('#wbPick').classList.toggle('on', pickOn);
    $('.ws-canvas').style.cursor = pickOn ? 'crosshair' : '';
    if (pickOn) toast('点击画布中性灰区域取样', 'i-pick');
  });
  $('.ws-canvas').addEventListener('click', e => {
    if (!pickOn) return;
    pickOn = false; $('#wbPick').classList.remove('on'); $('.ws-canvas').style.cursor = '';
    setSlider('temp', -6); setSlider('tint', 3); recompute();
    toast('已取样中性灰 · 自动白平衡', 'i-check');
  });

  /* ---------- 预设 ---------- */
  const PRESETS = {
    '自动': { exposure: 12, contrast: 10, highlights: -28, shadows: 22, blacks: -6, clarity: 16, vibrance: 20, saturation: 6, temp: 8, tint: 0 },
    '原始': { exposure: 0, contrast: 0, highlights: 0, shadows: 0, whites: 0, blacks: 0, clarity: 0, vibrance: 0, saturation: 0, temp: 0, tint: 0 },
    '人像': { exposure: 8, contrast: 4, highlights: -14, shadows: 16, clarity: -10, vibrance: 14, saturation: 0, temp: 6, tint: 4 },
    '风景': { exposure: 6, contrast: 18, highlights: -22, shadows: 14, clarity: 28, vibrance: 32, saturation: 10, temp: 2, tint: 0 },
    '胶片': { exposure: 4, contrast: -8, highlights: -10, shadows: 28, clarity: 6, vibrance: 8, saturation: -6, temp: 10, tint: 6 },
    '黑白': { exposure: 6, contrast: 22, highlights: -16, shadows: 18, clarity: 24, vibrance: -100, saturation: -100, temp: 0, tint: 0 },
    '青橙': { exposure: 6, contrast: 16, highlights: -18, shadows: 20, clarity: 14, vibrance: 24, saturation: 8, temp: 14, tint: -6 },
    '褪色': { exposure: 10, contrast: -18, highlights: -6, shadows: 34, blacks: 22, clarity: -6, vibrance: -14, saturation: -18, temp: 6, tint: 4 },
  };
  $$('.chips[data-group="cpreset"] .chip2').forEach(c => c.addEventListener('click', () => {
    $$('.chips[data-group="cpreset"] .chip2').forEach(x => x.classList.remove('on')); c.classList.add('on');
    const p = PRESETS[c.textContent]; if (!p) return;
    Object.keys(p).forEach(k => setSlider(k, p[k]));
    recompute(); toast('已套用预设 · ' + c.textContent, 'i-adjust');
  }));

  /* ---------- section reset ---------- */
  $$('[data-reset-sec]').forEach(b => b.addEventListener('click', e => {
    e.stopPropagation();
    JP.resetSection(b.closest('.sec'), recompute);
  }));
  function resetAll() {
    $$('.slider').forEach(sl => { const i = $('input', sl); i.value = sl.dataset.bip === '1' ? 0 : (sl.dataset.reset || 0); JP.paintSlider(sl); });
    curves.rgb = idLine(); curves.r = idLine(); curves.g = idLine(); curves.b = idLine();
    hslState.forEach(s => { s.h = s.s = s.l = 0; }); loadHsl(); drawCurve();
    recompute(); toast('已重置全部', 'i-rotate-ccw');
  }
  function setSlider(key, v) { const i = $(`.slider[data-key="${key}"] input`); if (i) { i.value = v; JP.paintSlider(i.closest('.slider')); } }

  /* ---------- 预览合成 ---------- */
  function recompute() {
    const e = sval('exposure'), c = sval('contrast'), hi = sval('highlights'), sh = sval('shadows'),
      wh = sval('whites'), bl = sval('blacks'), cl = sval('clarity'), vib = sval('vibrance'),
      sa = sval('saturation'), t = sval('temp'), ti = sval('tint'), shp = sval('sharpen');

    // curve → brightness/contrast nudges
    const cb = evalCurve(curves.rgb, 0.5);             // 0..1
    const cbright = 1 + (cb - 0.5) * 0.7;
    const cslope = (evalCurve(curves.rgb, 0.78) - evalCurve(curves.rgb, 0.22)) / 0.56;
    const ccont = 0.6 + cslope * 0.5;
    // per-channel curve mids → tint
    const rMid = evalCurve(curves.r, 0.5) - 0.5, bMid = evalCurve(curves.b, 0.5) - 0.5;

    // HSL aggregate
    let sAvg = 0, hAvg = 0, lAvg = 0;
    hslState.forEach(s => { sAvg += s.s; hAvg += s.h; lAvg += s.l; });
    sAvg /= hslState.length; hAvg /= hslState.length; lAvg /= hslState.length;

    const bright = 1 + e / 170 + sh / 620 - hi / 700 + bl / 1400 + lAvg / 600 + (cbright - 1);
    const contrast = (1 + c / 130 + cl / 360 + shp / 800) * ccont + (wh - bl) / 2200;
    const sat = 1 + sa / 110 + vib / 180 + sAvg / 240;
    const sepia = Math.max(0, t) / 220 + Math.max(0, rMid) * 0.4;
    const hue = t * -0.10 + ti * 0.18 + hAvg * 0.12 + bMid * -10;

    after.style.filter =
      `brightness(${bright.toFixed(3)}) contrast(${Math.max(0.2, contrast).toFixed(3)}) ` +
      `saturate(${Math.max(0, sat).toFixed(3)}) sepia(${Math.max(0, Math.min(1, sepia)).toFixed(3)}) ` +
      `hue-rotate(${hue.toFixed(1)}deg)`;
  }

  /* ---------- init ---------- */
  JP.wireTheme();
  JP.wireZoom();
  JP.wireCollapse();
  JP.initSliders(document, recompute);
  JP.wireCompare(recompute);
  JP.wireFooter({
    undo: 4,
    onReset: () => { resetAll(); },
    onApply: () => toast('已应用调色 · 已替换显示图（可撤销）'),
    onExport: () => toast('应用并另存为…', 'i-download'),
  });
  drawCurve();
  loadHsl();
  recompute();
})();
