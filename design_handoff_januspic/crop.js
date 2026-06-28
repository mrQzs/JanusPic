/* ============================================================
   JanusPic · 裁剪 / 旋转 P11 — 交互
   可拖手柄(角点+移动) · 比例锁定 · 校正角度盘 · 旋转/翻转 · 实时尺寸
   ============================================================ */
(function () {
  const { $, $$, toast } = window.JP;
  const ORIG_W = 4000, ORIG_H = 2667;
  const frame = $('#frame'), overlay = $('#cropOverlay'), win = $('#cropWin'),
    scene = $('#scene'), dim = $('#cropDim');

  // crop box in % of frame: {x,y,w,h}
  let box = { x: 8, y: 10, w: 84, h: 80 };
  let ratio = null; // null = free
  let angle = 0, rot90 = 0, flipH = 1, flipV = 1;

  function applyBox() {
    win.style.left = box.x + '%'; win.style.top = box.y + '%';
    win.style.width = box.w + '%'; win.style.height = box.h + '%';
    const fr = frame.getBoundingClientRect();
    // map to original px
    const pw = Math.round(box.w / 100 * ORIG_W);
    const ph = Math.round(box.h / 100 * ORIG_H);
    dim.textContent = `${pw} × ${ph}`;
    $('#kvArea').textContent = `${pw} × ${ph} px`;
    const g = gcd(pw, ph);
    $('#kvRatio').textContent = simpleRatio(pw, ph);
    const pct = Math.round(box.w * box.h / 100);
    $('#kvPct').textContent = pct + ' %';
  }
  function gcd(a, b) { return b ? gcd(b, a % b) : a; }
  function simpleRatio(w, h) {
    const r = w / h;
    const known = [[1, 1], [4, 3], [3, 2], [16, 9], [5, 4], [4, 5], [9, 16], [2, 3], [3, 4]];
    for (const [a, b] of known) if (Math.abs(r - a / b) < 0.02) return `${a} : ${b}`;
    const g = gcd(w, h); return `${Math.round(w / g)} : ${Math.round(h / g)}`;
  }

  /* ---- drag move ---- */
  function pointerPctX(e) { const r = frame.getBoundingClientRect(); return (e.clientX - r.left) / r.width * 100; }
  function pointerPctY(e) { const r = frame.getBoundingClientRect(); return (e.clientY - r.top) / r.height * 100; }

  let mode = null, start = null;
  win.addEventListener('pointerdown', e => {
    if (e.target.classList.contains('crop-h')) {
      mode = e.target.dataset.h;
    } else { mode = 'move'; }
    start = { mx: pointerPctX(e), my: pointerPctY(e), box: { ...box } };
    win.setPointerCapture?.(e.pointerId);
    e.preventDefault();
  });
  window.addEventListener('pointermove', e => {
    if (!mode) return;
    const dx = pointerPctX(e) - start.mx, dy = pointerPctY(e) - start.my;
    let b = { ...start.box };
    if (mode === 'move') {
      b.x = clamp(start.box.x + dx, 0, 100 - b.w);
      b.y = clamp(start.box.y + dy, 0, 100 - b.h);
    } else {
      // corners
      let right = start.box.x + start.box.w, bottom = start.box.y + start.box.h;
      let left = start.box.x, top = start.box.y;
      if (mode.includes('l')) left = clamp(start.box.x + dx, 0, right - 8);
      if (mode.includes('r')) right = clamp(right + dx, left + 8, 100);
      if (mode.includes('t')) top = clamp(start.box.y + dy, 0, bottom - 8);
      if (mode.includes('b')) bottom = clamp(bottom + dy, top + 8, 100);
      b.x = left; b.y = top; b.w = right - left; b.h = bottom - top;
      if (ratio) {
        // maintain ratio (w/h in px space): pxw/pxh = ratio → b.w*ORIG_W / (b.h*ORIG_H) = ratio
        const targetH = (b.w * ORIG_W) / (ratio * ORIG_H); // in %
        if (mode.includes('t')) b.y = bottom - targetH; b.h = targetH;
        if (b.y < 0) { b.y = 0; }
      }
    }
    box = b; applyBox();
  });
  window.addEventListener('pointerup', () => { mode = null; });
  function clamp(v, a, b) { return Math.max(a, Math.min(b, v)); }

  /* ---- ratio ---- */
  $$('#ratioGrid .ratio-cell').forEach(c => c.addEventListener('click', () => {
    $$('#ratioGrid .ratio-cell').forEach(x => x.classList.remove('on')); c.classList.add('on');
    const r = c.dataset.ratio;
    if (r === 'free' || r === 'lock') { ratio = r === 'lock' ? (box.w * ORIG_W) / (box.h * ORIG_H) : null; }
    else if (r === 'orig') { ratio = ORIG_W / ORIG_H; fitRatio(); }
    else { ratio = +r; fitRatio(); }
    applyBox();
    toast('比例 · ' + c.textContent.trim(), 'i-crop');
  }));
  function fitRatio() {
    // center a max box of given px-ratio
    const cx = box.x + box.w / 2, cy = box.y + box.h / 2;
    let w = 84, h = (w * ORIG_W) / (ratio * ORIG_H);
    if (h > 88) { h = 88; w = (ratio * ORIG_H * h) / ORIG_W; }
    box = { x: clamp(cx - w / 2, 0, 100 - w), y: clamp(cy - h / 2, 0, 100 - h), w, h };
  }

  /* ---- angle dial ---- */
  const ticks = $('#dialTicks');
  let th = '';
  for (let i = -45; i <= 45; i += 3) {
    const major = i % 15 === 0;
    th += `<span style="position:absolute;left:${(i + 45) / 90 * 100}%;top:${major ? 8 : 14}px;width:1px;height:${major ? 30 : 18}px;background:var(--hairline-strong);opacity:${major ? .9 : .5}"></span>`;
  }
  ticks.innerHTML = th;
  const angleInput = $('#angleInput'), dialVal = $('#dialVal');
  angleInput.addEventListener('input', () => {
    angle = +angleInput.value;
    ticks.style.transform = `translateX(${-angle / 90 * 100}%)`;
    dialVal.textContent = (angle > 0 ? '+' : '') + angle.toFixed(1) + '°';
    $('#kvAngle').textContent = angle.toFixed(1) + '°';
    render();
  });
  $('#angleReset').addEventListener('click', e => { e.stopPropagation(); angleInput.value = 0; angle = 0; angleInput.dispatchEvent(new Event('input')); });

  /* ---- rotate / flip ---- */
  $$('[data-rot]').forEach(b => b.addEventListener('click', () => {
    rot90 = (rot90 + +b.dataset.rot + 360) % 360; render();
    toast('旋转 ' + (+b.dataset.rot > 0 ? '右' : '左') + ' 90°', 'i-rotate-cw');
  }));
  $$('[data-flip]').forEach(b => b.addEventListener('click', () => {
    if (b.dataset.flip === 'h') flipH *= -1; else flipV *= -1;
    render(); toast((b.dataset.flip === 'h' ? '水平' : '垂直') + '翻转', 'i-flip-h');
  }));

  function render() {
    scene.style.transform = `rotate(${rot90 + angle}deg) scale(${flipH}, ${flipV}) scale(${1 + Math.abs(angle) / 100})`;
    scene.style.transformOrigin = 'center';
  }

  /* ---- footer ---- */
  JP.wireTheme(); JP.wireZoom();
  JP.wireFooter({
    undo: 0,
    onReset: () => {
      box = { x: 8, y: 10, w: 84, h: 80 }; ratio = null; angle = 0; rot90 = 0; flipH = flipV = 1;
      angleInput.value = 0; angleInput.dispatchEvent(new Event('input'));
      $$('#ratioGrid .ratio-cell').forEach(x => x.classList.remove('on')); $('#ratioGrid .ratio-cell').classList.add('on');
      applyBox(); render(); toast('已重置', 'i-rotate-ccw');
    },
    onApply: () => toast('已应用裁剪 · ' + dim.textContent + ' px'),
    onExport: () => toast('应用并另存为…', 'i-download'),
  });

  applyBox(); render();
})();
