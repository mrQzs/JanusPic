/* ============================================================
   JanusPic · 编辑对话框模板 — 交互
   ============================================================ */
(function () {
  /* ---------- helpers ---------- */
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];
  let current = 'color';

  function slider(key, label, min, max, val, unit, bip) {
    return `<div class="ctrl">
      <div class="ctrl-top"><span class="ctrl-lbl">${label}</span><span class="ctrl-val" data-valof="${key}"></span></div>
      <div class="slider" data-key="${key}" data-min="${min}" data-max="${max}" data-unit="${unit || ''}" data-bip="${bip ? 1 : 0}">
        <div class="track"></div>${bip ? '<div class="tick0"></div>' : ''}<div class="fill"></div><div class="knob"></div>
        <input type="range" min="${min}" max="${max}" value="${val}" step="1">
      </div></div>`;
  }
  function chips(group, items, on) {
    return `<div class="chips" data-group="${group}">` +
      items.map(t => `<button class="chip2 ${t === on ? 'on' : ''}">${t}</button>`).join('') + `</div>`;
  }
  function rseg(group, items, on) {
    return `<div class="rseg" data-group="${group}">` +
      items.map(t => `<button class="${t === on ? 'on' : ''}" data-val="${t}">${t}</button>`).join('') + `</div>`;
  }
  function colors(group, list, on) {
    return `<div class="colorrow" data-group="${group}">` +
      list.map((c, i) => `<span class="sw2 ${i === on ? 'on' : ''}" style="background:${c}" data-c="${c}"></span>`).join('') +
      `<span class="sw2 custom"><svg class="i"><use href="#i-pick"></use></svg></span></div>`;
  }
  function toggle(key, label, sub, on) {
    return `<div class="ctrl"><div class="togglerow" data-key="${key}"><div><div class="tlbl">${label}</div>${sub ? `<div class="tsub">${sub}</div>` : ''}</div><div class="switch ${on ? 'on' : ''}"></div></div></div>`;
  }
  function sec(title, reset, inner) {
    return `<div class="sec"><div class="sec-head"><span class="sec-title">${title}</span>${reset ? '<button class="sec-reset">重置</button>' : ''}</div>${inner}</div>`;
  }

  /* ---------- plugin definitions ---------- */
  const PLUGINS = {
    color: {
      name: '调色', id: 'P13', icon: 'i-adjust',
      rail: () =>
        sec('直方图', false, `<div class="histo" id="histo"></div>`) +
        sec('影调', true,
          slider('exposure', '曝光', -100, 100, 14, '', 1) +
          slider('contrast', '对比度', -100, 100, 8, '', 1) +
          slider('highlights', '高光', -100, 100, -22, '', 1) +
          slider('shadows', '阴影', -100, 100, 18, '', 1)) +
        sec('色彩', true,
          slider('saturation', '饱和度', -100, 100, 12, '', 1) +
          slider('temp', '色温', -100, 100, 8, '', 1) +
          slider('tint', '色调', -100, 100, 0, '', 1)) +
        sec('细节', true, slider('sharpen', '锐化', 0, 100, 24, '', 0)) +
        sec('预设', false, chips('cpreset', ['原始', '自动', '人像', '风景', '胶片', '黑白'], '自动')),
    },
    resize: {
      name: '缩放尺寸', id: 'P12', icon: 'i-resize',
      rail: () =>
        sec('目标尺寸', false,
          `<div class="numrow" style="margin-bottom:12px">
            <div class="numfield"><input value="1920" data-key="w"><span class="unit">px</span><div class="step"><button data-step="w" data-d="1"><svg class="i"><use href="#i-chevron-down"></use></svg></button><button data-step="w" data-d="-1"><svg class="i"><use href="#i-chevron-down"></use></svg></button></div></div>
            <div class="lock on" data-key="lock"><svg class="i i-sm"><use href="#i-border"></use></svg></div>
            <div class="numfield"><input value="1280" data-key="h"><span class="unit">px</span><div class="step"><button data-step="h" data-d="1"><svg class="i"><use href="#i-chevron-down"></use></svg></button><button data-step="h" data-d="-1"><svg class="i"><use href="#i-chevron-down"></use></svg></button></div></div>
          </div>` +
          slider('scale', '缩放比例', 1, 200, 48, '%', 0)) +
        sec('重采样', false,
          `<div class="ctrl"><div class="ctrl-top"><span class="ctrl-lbl">算法</span></div><div class="selectf">双三次 Bicubic（推荐）<svg class="i i-sm"><use href="#i-chevron-down"></use></svg></div></div>` +
          `<div class="ctrl"><div class="ctrl-top"><span class="ctrl-lbl">分辨率 DPI</span></div><div class="numfield"><input value="72" data-key="dpi"><span class="unit">dpi</span></div></div>`) +
        sec('预设', false, chips('rpreset', ['原始', '1080p', '2K', '4K', '微信', 'IG 方图'], '1080p')),
    },
    watermark: {
      name: '添加水印', id: 'P16', icon: 'i-watermark',
      rail: () =>
        sec('内容', false,
          `<div class="numfield" style="margin-bottom:12px"><input value="© JanusPic 2026" data-key="text" style="text-align:left"></div>` +
          slider('wsize', '字号', 8, 120, 44, 'px', 0) +
          slider('wopacity', '不透明度', 0, 100, 62, '%', 0)) +
        sec('样式', false,
          `<div class="ctrl"><div class="ctrl-top"><span class="ctrl-lbl">颜色</span></div>${colors('wcolor', ['#ffffff', '#111418', '#4A8AA2', '#C2477F'], 0)}</div>` +
          toggle('wstroke', '描边', '深色描边提升可读性', false) +
          toggle('wshadow', '阴影', null, true)) +
        sec('排布', false,
          `<div class="ctrl" style="display:flex;align-items:flex-start;gap:18px"><div><div class="ctrl-lbl" style="margin-bottom:8px">位置</div><div class="posgrid" data-group="wpos"></div></div></div>` +
          toggle('wtile', '平铺水印', '铺满整图，防截图盗用', false)),
    },
    border: {
      name: '加边框', id: 'P18', icon: 'i-border',
      rail: () =>
        sec('边框', true,
          slider('bwidth', '边框宽度', 0, 160, 42, 'px', 0) +
          slider('bradius', '圆角', 0, 48, 0, 'px', 0)) +
        sec('填充', false,
          `<div class="ctrl"><div class="ctrl-top"><span class="ctrl-lbl">类型</span></div>${rseg('bfill', ['纯色', '模糊延展', '留白'], '纯色')}</div>` +
          `<div class="ctrl"><div class="ctrl-top"><span class="ctrl-lbl">颜色</span></div>${colors('bcolor', ['#ffffff', '#111418', '#E8E2D6', '#C2477F'], 0)}</div>`) +
        sec('信息', false,
          toggle('bexif', 'EXIF 嵌底', '机型 · 参数 · 时间嵌入底边', true)) +
        sec('预设', false, chips('bpreset', ['无边', '简边', '拍立得', 'EXIF 卡'], 'EXIF 卡')),
    },
    filter: {
      name: '滤镜库', id: 'P19', icon: 'i-filter',
      rail: () =>
        sec('滤镜', false,
          rseg('fcat', ['全部', '人像', '风景', '复古'], '全部') +
          `<div class="filtergrid" data-group="filt" style="margin-top:12px" id="filtGrid"></div>` +
          `<button class="cube-import"><svg class="i i-sm"><use href="#i-open"></use></svg>导入 .cube LUT…</button>`) +
        sec('调整', false, slider('fintensity', '强度', 0, 100, 82, '%', 0)),
    },
  };

  const FILTERS = ['原图', '鲜明', '柔和', '暖阳', '冷调', '黑白', '胶片', '褪色', '高对比'];
  const FILTER_CSS = {
    '原图': 'none', '鲜明': 'saturate(1.45) contrast(1.12)', '柔和': 'saturate(.82) contrast(.92) brightness(1.06)',
    '暖阳': 'sepia(.32) saturate(1.22) brightness(1.05)', '冷调': 'hue-rotate(-14deg) saturate(1.12) brightness(1.03)',
    '黑白': 'grayscale(1) contrast(1.06)', '胶片': 'sepia(.26) contrast(1.1) saturate(.9) brightness(1.03)',
    '褪色': 'saturate(.66) brightness(1.1) contrast(.88)', '高对比': 'contrast(1.4) saturate(1.12)',
  };

  /* ---------- render a plugin ---------- */
  function render(key) {
    current = key;
    const p = PLUGINS[key];
    $('#dIcon').innerHTML = `<svg class="i"><use href="#${p.icon}"></use></svg>`;
    $('#dTitle').textContent = p.name;
    $('#dBadge').textContent = p.id;
    $('#rail').innerHTML = p.rail();

    // histogram
    if ($('#histo')) {
      let h = '';
      for (let i = 0; i < 48; i++) {
        const x = i / 47;
        const v = Math.exp(-Math.pow((x - 0.45) * 2.6, 2)) * 0.8 + Math.exp(-Math.pow((x - 0.78) * 5, 2)) * 0.45 + 0.06;
        h += `<div class="hb" style="height:${Math.min(100, v * 100)}%"></div>`;
      }
      $('#histo').innerHTML = h;
    }
    // nine-grid
    const pg = $('.posgrid[data-group=wpos]');
    if (pg) { pg.innerHTML = Array.from({ length: 9 }, (_, i) => `<button class="${i === 8 ? 'on' : ''}" data-i="${i}"></button>`).join(''); }
    // filter grid
    const fg = $('#filtGrid');
    if (fg) {
      fg.innerHTML = FILTERS.map((f, i) =>
        `<div class="filt ${i === 1 ? 'on' : ''}" data-f="${f}"><div class="thumb" style="filter:${FILTER_CSS[f]}"></div><div class="fn">${f}</div></div>`).join('');
    }

    $$('.slider', $('#rail')).forEach(initSlider);
    syncDimDisplay();
    updatePreview();
    setCompare(cmpMode);
  }

  /* ---------- slider ---------- */
  function initSlider(sl) {
    const input = $('input', sl);
    paintSlider(sl);
    input.addEventListener('input', () => { paintSlider(sl); updatePreview(); });
  }
  function paintSlider(sl) {
    const input = $('input', sl);
    const min = +sl.dataset.min, max = +sl.dataset.max, bip = sl.dataset.bip === '1', unit = sl.dataset.unit;
    const v = +input.value, pct = (v - min) / (max - min) * 100;
    $('.knob', sl).style.left = pct + '%';
    const fill = $('.fill', sl);
    if (bip) {
      const c = 50;
      if (pct >= c) { fill.style.left = c + '%'; fill.style.width = (pct - c) + '%'; }
      else { fill.style.left = pct + '%'; fill.style.width = (c - pct) + '%'; }
    } else { fill.style.left = '0%'; fill.style.width = pct + '%'; }
    const val = $(`[data-valof="${sl.dataset.key}"]`);
    if (val) val.textContent = (bip && v > 0 ? '+' : '') + v + unit;
  }
  function sval(key) { const s = $(`.slider[data-key="${key}"] input`); return s ? +s.value : 0; }

  /* ---------- preview ---------- */
  const after = () => $('#pvAfter'), wm = () => $('#pvWm'), bd = () => $('#pvBorder'), dim = () => $('#pvDim');
  function updatePreview() {
    // reset overlays
    wm().innerHTML = ''; wm().style.cssText = 'position:absolute;z-index:3;inset:0;pointer-events:none';
    bd().style.cssText = 'position:absolute;z-index:3;inset:0;pointer-events:none';
    bd().innerHTML = '';
    dim().style.display = 'none';
    after().style.opacity = '1';
    after().style.filter = 'none';
    $('#pvFrame').style.borderRadius = '3px';

    if (current === 'color') {
      const e = sval('exposure'), c = sval('contrast'), hi = sval('highlights'), sh = sval('shadows'),
        sa = sval('saturation'), t = sval('temp'), ti = sval('tint'), sp = sval('sharpen');
      const bright = 1 + e / 180 + sh / 600 - hi / 700;
      after().style.filter =
        `brightness(${bright.toFixed(3)}) contrast(${(1 + c / 130 + sp / 500).toFixed(3)}) saturate(${(1 + sa / 110).toFixed(3)}) sepia(${(Math.max(0, t) / 200).toFixed(3)}) hue-rotate(${(t * -0.12 + ti * 0.2).toFixed(1)}deg)`;
    } else if (current === 'filter') {
      const f = ($('.filt.on') || {}).dataset?.f || '原图';
      after().style.filter = FILTER_CSS[f] === 'none' ? 'none' : FILTER_CSS[f];
      const inten = sval('fintensity') / 100;
      if (cmpMode === 'after') after().style.opacity = (0.25 + inten * 0.75).toFixed(2);
    } else if (current === 'watermark') {
      const text = ($('[data-key=text]') || {}).value || '© JanusPic';
      const size = sval('wsize'), op = sval('wopacity') / 100;
      const col = ($('.colorrow[data-group=wcolor] .sw2.on') || {}).dataset?.c || '#fff';
      const shadow = $('.togglerow[data-key=wshadow] .switch')?.classList.contains('on');
      const stroke = $('.togglerow[data-key=wstroke] .switch')?.classList.contains('on');
      const tile = $('.togglerow[data-key=wtile] .switch')?.classList.contains('on');
      const posIdx = +(($('.posgrid[data-group=wpos] .on') || {}).dataset?.i ?? 8);
      const css = `font-family:var(--font-ui);font-weight:600;font-size:${size}px;color:${col};opacity:${op};` +
        (shadow ? 'text-shadow:0 2px 8px rgba(0,0,0,.45);' : '') +
        (stroke ? '-webkit-text-stroke:1px rgba(0,0,0,.5);' : '');
      if (tile) {
        let html = '<div style="position:absolute;inset:-20%;display:flex;flex-wrap:wrap;gap:40px;transform:rotate(-24deg);align-content:center;justify-content:center">';
        for (let i = 0; i < 28; i++) html += `<span style="${css}white-space:nowrap">${text}</span>`;
        html += '</div>'; wm().innerHTML = html;
      } else {
        const ai = ['flex-start', 'center', 'flex-end'][posIdx % 3];
        const aj = ['flex-start', 'center', 'flex-end'][Math.floor(posIdx / 3)];
        wm().style.cssText += `;display:flex;padding:18px;align-items:${aj};justify-content:${ai}`;
        wm().innerHTML = `<span style="${css}white-space:nowrap">${text}</span>`;
      }
    } else if (current === 'border') {
      const w = sval('bwidth'), r = sval('bradius');
      const col = ($('.colorrow[data-group=bcolor] .sw2.on') || {}).dataset?.c || '#fff';
      const exif = $('.togglerow[data-key=bexif] .switch')?.classList.contains('on');
      const bottom = exif ? Math.max(w, 54) : w;
      bd().style.cssText += `;border-style:solid;border-color:${col};border-top-width:${w}px;border-left-width:${w}px;border-right-width:${w}px;border-bottom-width:${bottom}px;border-radius:${r}px`;
      $('#pvFrame').style.borderRadius = r + 3 + 'px';
      if (exif) {
        const dark = col === '#111418' || col === '#C2477F';
        bd().innerHTML = `<div style="position:absolute;left:0;right:0;bottom:0;height:${bottom}px;display:flex;align-items:center;justify-content:space-between;padding:0 ${w + 8}px;font-family:var(--font-mono);font-size:12px;color:${dark ? 'rgba(255,255,255,.85)' : 'rgba(20,24,28,.7)'}"><span style="font-weight:600">SONY α7 IV</span><span>ƒ8 · 1/250 · ISO100 · 35mm</span></div>`;
      } else bd().innerHTML = '';
    } else if (current === 'resize') {
      dim().style.display = 'block';
      const w = ($('[data-key=w]') || {}).value || '1920', h = ($('[data-key=h]') || {}).value || '1280';
      const pct = Math.round(+w / 4000 * 100);
      dim().textContent = `4000 × 2667  →  ${w} × ${h}  ·  ${pct}%`;
    }
  }

  /* sync resize scale slider ↔ dims */
  function syncDimDisplay() {
    const sc = $('.slider[data-key=scale] input');
    if (sc && current === 'resize') {
      sc.addEventListener('input', () => {
        const p = +sc.value / 100;
        const wEl = $('[data-key=w]'), hEl = $('[data-key=h]');
        if (wEl) wEl.value = Math.round(4000 * p);
        if (hEl) hEl.value = Math.round(2667 * p);
        updatePreview();
      });
    }
  }

  /* ---------- compare ---------- */
  let cmpMode = 'compare';
  function setCompare(mode) {
    cmpMode = mode;
    $$('#cmpSeg button').forEach(b => b.classList.toggle('on', b.dataset.c === mode));
    const af = after(), split = $('#pvSplit');
    if (mode === 'before') { af.style.opacity = '0'; af.classList.remove('clip'); split.style.display = 'none'; }
    else if (mode === 'after') { af.style.opacity = '1'; af.classList.remove('clip'); split.style.display = 'none'; }
    else { af.style.opacity = '1'; af.classList.add('clip'); split.style.display = 'block'; }
    $('.pv-tag.b').style.display = mode === 'after' ? 'none' : 'block';
    $('.pv-tag.a').style.display = mode === 'before' ? 'none' : 'block';
    updatePreview();
  }
  $$('#cmpSeg button').forEach(b => b.addEventListener('click', () => setCompare(b.dataset.c)));

  // split drag
  (function () {
    const frame = $('#pvFrame'), split = $('#pvSplit');
    let drag = false;
    const move = (e) => {
      if (!drag) return;
      const r = frame.getBoundingClientRect();
      const x = Math.max(4, Math.min(96, ((e.clientX || (e.touches && e.touches[0].clientX)) - r.left) / r.width * 100));
      frame.style.setProperty('--split', x + '%');
    };
    split.addEventListener('mousedown', () => drag = true);
    window.addEventListener('mousemove', move);
    window.addEventListener('mouseup', () => drag = false);
    frame.style.setProperty('--split', '50%');
  })();

  /* ---------- generic control wiring (delegated) ---------- */
  $('#rail').addEventListener('click', (e) => {
    const seg = e.target.closest('.rseg button'); if (seg) { $$('button', seg.parentElement).forEach(x => x.classList.remove('on')); seg.classList.add('on'); updatePreview(); return; }
    const chip = e.target.closest('.chips .chip2'); if (chip) { $$('.chip2', chip.parentElement).forEach(x => x.classList.remove('on')); chip.classList.add('on'); applyPreset(chip.parentElement.dataset.group, chip.textContent); return; }
    const sw = e.target.closest('.colorrow .sw2:not(.custom)'); if (sw) { $$('.sw2', sw.parentElement).forEach(x => x.classList.remove('on')); sw.classList.add('on'); updatePreview(); return; }
    const pos = e.target.closest('.posgrid button'); if (pos) { $$('button', pos.parentElement).forEach(x => x.classList.remove('on')); pos.classList.add('on'); updatePreview(); return; }
    const filt = e.target.closest('.filt'); if (filt) { $$('.filt', filt.parentElement).forEach(x => x.classList.remove('on')); filt.classList.add('on'); updatePreview(); return; }
    const sw3 = e.target.closest('.switch'); if (sw3) { sw3.classList.toggle('on'); updatePreview(); return; }
    const lock = e.target.closest('.lock'); if (lock) { lock.classList.toggle('on'); return; }
    const reset = e.target.closest('.sec-reset'); if (reset) { resetSection(reset.closest('.sec')); return; }
    const step = e.target.closest('[data-step]'); if (step) { const f = $(`[data-key=${step.dataset.step}]`); f.value = Math.max(1, (+f.value || 0) + (+step.dataset.d) * 16); updatePreview(); return; }
  });
  $('#rail').addEventListener('input', (e) => { if (e.target.matches('[data-key=text],[data-key=w],[data-key=h]')) updatePreview(); });

  function resetSection(secEl) {
    $$('.slider', secEl).forEach(sl => { const i = $('input', sl); i.value = sl.dataset.bip === '1' ? 0 : i.value; paintSlider(sl); });
    updatePreview();
  }
  function applyPreset(group, name) {
    if (group === 'rpreset') {
      const map = { '原始': [4000, 2667], '1080p': [1920, 1280], '2K': [2560, 1707], '4K': [3840, 2560], '微信': [1080, 720], 'IG 方图': [1080, 1080] };
      const d = map[name]; if (d) { $('[data-key=w]').value = d[0]; $('[data-key=h]').value = d[1]; const sc = $('.slider[data-key=scale] input'); if (sc) { sc.value = Math.round(d[0] / 4000 * 100); paintSlider(sc.closest('.slider')); } }
    }
    updatePreview();
  }

  /* ---------- header / footer ---------- */
  $('#dClose').addEventListener('click', () => flash('已取消'));
  $('#btnCancel').addEventListener('click', () => flash('已取消'));
  $('#btnApply').addEventListener('click', () => flash('已应用 · 已替换显示图（可撤销）'));
  let undoCount = 3;
  $('#btnUndo').addEventListener('click', () => { if (undoCount > 0) { undoCount--; toast('已撤销', 'i-rotate-ccw'); refreshUndo(); } });
  $('#btnRedo').addEventListener('click', () => { undoCount++; toast('已重做', 'i-rotate-cw'); refreshUndo(); });
  $('#btnReset').addEventListener('click', () => { $$('.sec').forEach(s => resetSection(s)); });
  function refreshUndo() { $('#btnUndo').disabled = undoCount <= 0; $('#btnRedo').disabled = false; }

  /* ---------- toast ---------- */
  let tT;
  function toast(msg, icon) {
    const el = $('#urtoast'); el.querySelector('span').textContent = msg;
    el.querySelector('use').setAttribute('href', '#' + (icon || 'i-check'));
    el.classList.add('show'); clearTimeout(tT); tT = setTimeout(() => el.classList.remove('show'), 1400);
  }
  function flash(msg) { toast(msg, 'i-check'); }

  /* ---------- demo controls ---------- */
  $$('.demo .pbtn[data-p]').forEach(b => b.addEventListener('click', () => {
    $$('.demo .pbtn[data-p]').forEach(x => x.classList.remove('on')); b.classList.add('on');
    if (b.dataset.p === 'crop') {
      $('.dialog').style.display = 'none'; $('.scrim').style.display = 'none';
      $('.cropmode').classList.add('show');
    } else {
      $('.dialog').style.display = ''; $('.scrim').style.display = '';
      $('.cropmode').classList.remove('show');
      render(b.dataset.p);
    }
  }));
  // theme
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => {
    document.documentElement.setAttribute('data-theme', b.dataset.t);
    $$('#segTheme button').forEach(x => { x.classList.toggle('on', x === b); x.classList.toggle('cy', x === b); });
  }));
  // crop ratios + apply/cancel
  $$('.cm-top .ratios button').forEach(b => b.addEventListener('click', () => {
    $$('.cm-top .ratios button').forEach(x => x.classList.remove('on')); b.classList.add('on');
  }));
  $('#cmApply') && $('#cmApply').addEventListener('click', () => { toast('已裁剪 · 可撤销', 'i-crop'); });
  $('#cmCancel') && $('#cmCancel').addEventListener('click', () => { $$('.demo .pbtn[data-p]').forEach(x => x.classList.remove('on')); $('.demo .pbtn[data-p=color]').classList.add('on'); $('.cropmode').classList.remove('show'); $('.dialog').style.display = ''; $('.scrim').style.display = ''; render('color'); });
  $('#cmUndo') && $('#cmUndo').addEventListener('click', () => toast('已撤销圈选', 'i-rotate-ccw'));

  /* ---------- init ---------- */
  render('color');
  refreshUndo();
})();
