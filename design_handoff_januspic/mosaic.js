/* ============================================================
   JanusPic · 马赛克 P17 — 交互
   像素化 / 高斯模糊 / 纯色 / 磨砂 · 矩形·椭圆·画笔选区 · 拖拽框选多区域 ·
   羽化 · 智能识别(演示) · 区域列表
   每个区域用一个 .scene 副本 + 对应滤镜 + clip 实现"只在选区内可见处理后画面"。
   ============================================================ */
(function () {
  const { $, $$, toast, sval } = window.JP;
  const frame = $('#frame'), host = $('#regions');

  let mode = 'pixel', shape = 'rect';
  let regions = []; // {id,x,y,w,h,shape}
  let nextId = 1;

  const SCENE = `<div class="scene"><div class="sky-sun"></div><div class="skyline"></div>
    <span class="post" style="left:24%;height:14%"></span><span class="post" style="left:71%;height:16%"></span></div>`;

  function maskFilter() {
    const amt = sval('amount');
    if (mode === 'pixel') {
      // emulate pixelation: downscale via low-res then upscale → use contrast+blur+small-grid overlay
      return { filter: `blur(${amt * 0.18}px) contrast(1.25) saturate(1.1)`, grid: amt };
    }
    if (mode === 'blur') return { filter: `blur(${amt * 0.6}px)`, grid: 0 };
    if (mode === 'frost') return { filter: `blur(${amt * 0.4}px) brightness(1.15) saturate(0.7)`, grid: 0, frost: true };
    return { solid: true };
  }

  function regionEl(r) {
    const m = maskFilter();
    const fe = sval('feather');
    const radius = r.shape === 'ellipse' ? '50%' : (fe ? Math.min(r.w, r.h) * fe / 80 + 'px' : '2px');
    let inner;
    if (m.solid) {
      inner = `<div style="position:absolute;inset:0;background:oklch(0.3 0.02 250)"></div>`;
    } else {
      // a scene copy positioned to align with the full frame, clipped by the region box
      inner = `<div style="position:absolute;inset:0;overflow:hidden;filter:${m.filter}">
        <div style="position:absolute;left:${-r.x / r.w * 100}%;top:${-r.y / r.h * 100}%;width:${100 / r.w * 100}%;height:${100 / r.h * 100}%">${SCENE}</div>
      </div>`;
      if (m.grid) {
        inner += `<div style="position:absolute;inset:0;background-image:linear-gradient(oklch(0 0 0/.16) 1px,transparent 1px),linear-gradient(90deg,oklch(0 0 0/.16) 1px,transparent 1px);background-size:${m.grid}px ${m.grid}px;mix-blend-mode:overlay"></div>`;
      }
      if (m.frost) inner += `<div style="position:absolute;inset:0;background:oklch(1 0 0 / .18)"></div>`;
    }
    const fePx = fe ? `box-shadow:0 0 ${fe}px ${fe * 0.4}px oklch(0.3 0.02 250 / ${m.solid ? .5 : 0});` : '';
    return `<div class="mz-region" data-id="${r.id}" style="position:absolute;left:${r.x}%;top:${r.y}%;width:${r.w}%;height:${r.h}%;
      border-radius:${radius};overflow:hidden;outline:1.5px solid var(--accent-2);outline-offset:-1px;cursor:move;${fePx}">
      ${inner}
      <button class="mz-del" data-del="${r.id}" style="position:absolute;top:3px;right:3px;z-index:3;width:20px;height:20px;border-radius:50%;border:0;background:var(--hud-bg);color:#fff;display:grid;place-items:center;cursor:pointer;opacity:.85"><svg class="i" style="width:11px;height:11px"><use href="#i-close"></use></svg></button>
    </div>`;
  }

  function renderRegions() {
    host.innerHTML = regions.map(regionEl).join('');
    bindRegions();
    $('#regionCount').textContent = regions.length;
    $('#regionEmpty').style.display = regions.length ? 'none' : 'block';
    $('#hint').style.display = regions.length ? 'none' : 'block';
    $('#regionList').innerHTML = regions.map((r, i) =>
      `<div style="display:flex;align-items:center;gap:8px;padding:7px 9px;border:1px solid var(--hairline);border-radius:var(--radius-sm);background:var(--surface-raised)">
        <span style="width:22px;height:22px;border-radius:var(--radius-xs);background:var(--accent-2-soft);color:var(--accent-2);display:grid;place-items:center;font-size:var(--text-2xs);font-weight:600">${i + 1}</span>
        <span style="flex:1;font-size:var(--text-sm);color:var(--text)">${r.shape === 'ellipse' ? '椭圆' : '矩形'}选区</span>
        <span style="font-family:var(--font-mono);font-size:var(--text-2xs);color:var(--text-faint)">${Math.round(r.w / 100 * 4000)}×${Math.round(r.h / 100 * 2667)}</span>
        <button data-del="${r.id}" style="border:0;background:transparent;color:var(--text-faint);cursor:pointer;padding:2px"><svg class="i i-sm"><use href="#i-close"></use></svg></button>
      </div>`).join('');
    $$('#regionList [data-del]').forEach(b => b.addEventListener('click', () => { regions = regions.filter(r => r.id != b.dataset.del); renderRegions(); }));
  }

  function bindRegions() {
    $$('.mz-region').forEach(el => {
      el.addEventListener('pointerdown', e => {
        if (e.target.closest('[data-del]')) return;
        e.stopPropagation();
        const r = regions.find(x => x.id == el.dataset.id);
        const fr = frame.getBoundingClientRect();
        const sx = e.clientX, sy = e.clientY, ox = r.x, oy = r.y;
        el.style.cursor = 'grabbing';
        const move = ev => {
          r.x = Math.max(0, Math.min(100 - r.w, ox + (ev.clientX - sx) / fr.width * 100));
          r.y = Math.max(0, Math.min(100 - r.h, oy + (ev.clientY - sy) / fr.height * 100));
          el.style.left = r.x + '%'; el.style.top = r.y + '%';
          // realign inner scene
          const inner = el.querySelector('div[style*="overflow:hidden"] > div');
          if (inner) { inner.style.left = (-r.x / r.w * 100) + '%'; inner.style.top = (-r.y / r.h * 100) + '%'; }
        };
        const up = () => { window.removeEventListener('pointermove', move); window.removeEventListener('pointerup', up); el.style.cursor = 'move'; };
        window.addEventListener('pointermove', move); window.addEventListener('pointerup', up);
      });
    });
    $$('.mz-del').forEach(b => b.addEventListener('click', e => { e.stopPropagation(); regions = regions.filter(r => r.id != b.dataset.del); renderRegions(); }));
  }

  /* ---- draw new region by dragging on frame ---- */
  let draw = null, ghost = null;
  host.addEventListener('pointerdown', e => {
    if (e.target.closest('.mz-region')) return;
    const fr = frame.getBoundingClientRect();
    draw = { x0: (e.clientX - fr.left) / fr.width * 100, y0: (e.clientY - fr.top) / fr.height * 100 };
    ghost = document.createElement('div');
    ghost.style.cssText = `position:absolute;border:1.5px dashed var(--accent-2);background:var(--accent-2-soft);border-radius:${shape === 'ellipse' ? '50%' : '2px'};z-index:9;pointer-events:none`;
    host.appendChild(ghost);
  });
  window.addEventListener('pointermove', e => {
    if (!draw) return;
    const fr = frame.getBoundingClientRect();
    const x1 = Math.max(0, Math.min(100, (e.clientX - fr.left) / fr.width * 100));
    const y1 = Math.max(0, Math.min(100, (e.clientY - fr.top) / fr.height * 100));
    draw.cur = { x: Math.min(draw.x0, x1), y: Math.min(draw.y0, y1), w: Math.abs(x1 - draw.x0), h: Math.abs(y1 - draw.y0) };
    ghost.style.left = draw.cur.x + '%'; ghost.style.top = draw.cur.y + '%';
    ghost.style.width = draw.cur.w + '%'; ghost.style.height = draw.cur.h + '%';
  });
  window.addEventListener('pointerup', () => {
    if (!draw) return;
    if (ghost) { ghost.remove(); ghost = null; }
    if (draw.cur && draw.cur.w > 2 && draw.cur.h > 2) {
      regions.push({ id: nextId++, ...draw.cur, shape: shape === 'brush' ? 'rect' : shape });
      renderRegions();
      toast('已添加打码区域', 'i-mosaic');
    }
    draw = null;
  });

  /* ---- controls ---- */
  $$('#modeGrid .ratio-cell').forEach(b => b.addEventListener('click', () => {
    $$('#modeGrid .ratio-cell').forEach(x => x.classList.remove('on')); b.classList.add('on');
    mode = b.dataset.mode;
    $('#strLabel').textContent = mode === 'pixel' ? '块大小' : mode === 'blur' ? '模糊半径' : mode === 'frost' ? '磨砂程度' : '不透明度';
    renderRegions();
  }));
  $$('#shapeSeg button').forEach(b => b.addEventListener('click', () => {
    $$('#shapeSeg button').forEach(x => { x.classList.remove('on'); x.style.background = 'transparent'; x.style.color = 'var(--text-muted)'; x.style.boxShadow = 'none'; });
    b.classList.add('on'); b.style.background = 'var(--surface-raised)'; b.style.color = 'var(--accent-2)'; b.style.boxShadow = 'var(--shadow-1)';
    shape = b.dataset.shape;
  }));
  const sh0 = $('#shapeSeg button.on'); sh0.style.background = 'var(--surface-raised)'; sh0.style.color = 'var(--accent-2)'; sh0.style.boxShadow = 'var(--shadow-1)';

  // detect demo: seed plausible regions
  $('#detectFace').addEventListener('click', () => {
    regions.push({ id: nextId++, x: 60, y: 30, w: 12, h: 18, shape: 'ellipse' });
    renderRegions(); toast('识别到 1 处人脸 · 已自动打码', 'i-redeye');
  });
  $('#detectText').addEventListener('click', () => {
    regions.push({ id: nextId++, x: 18, y: 70, w: 26, h: 9, shape: 'rect' });
    renderRegions(); toast('识别到敏感文字 · 已自动打码', 'i-type');
  });

  JP.wireTheme(); JP.wireZoom(); JP.initSliders(document, renderRegions); JP.wireCompare();
  JP.wireFooter({
    onReset: () => { regions = []; renderRegions(); toast('已清空区域', 'i-rotate-ccw'); },
    onApply: () => toast(regions.length ? `已对 ${regions.length} 处区域应用遮蔽` : '请先框选区域', regions.length ? 'i-check' : 'i-info'),
    onExport: () => toast('应用并另存为…', 'i-download'),
  });

  // seed one demo region
  regions.push({ id: nextId++, x: 60, y: 30, w: 13, h: 19, shape: 'ellipse' });
  renderRegions();
})();
