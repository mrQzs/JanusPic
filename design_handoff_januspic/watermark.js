/* ============================================================
   JanusPic · 水印 P16 — 交互
   文字/Logo · 九宫格锚点 · 平铺 · 大小/不透明/旋转/边距 · 拖动微调
   ============================================================ */
(function () {
  const { $, $$, toast, sval } = window.JP;
  const layer = $('#wmLayer');

  let type = 'text';
  let anchor = 'br'; // tl tc tr ml mc mr bl bc br
  let tile = false;
  let color = '#ffffff';
  let shadow = '无';
  let offset = null; // {x%, y%} when user drags

  const ANCH = [['tl', '左上'], ['tc', '上中'], ['tr', '右上'], ['ml', '左中'], ['mc', '居中'], ['mr', '右中'], ['bl', '左下'], ['bc', '下中'], ['br', '右下']];
  const POS = {
    tl: [10, 12, 'flex-start', 'flex-start'], tc: [50, 12, 'center', 'flex-start'], tr: [90, 12, 'flex-end', 'flex-start'],
    ml: [10, 50, 'flex-start', 'center'], mc: [50, 50, 'center', 'center'], mr: [90, 50, 'flex-end', 'center'],
    bl: [10, 88, 'flex-start', 'flex-end'], bc: [50, 88, 'center', 'flex-end'], br: [90, 88, 'flex-end', 'flex-end'],
  };

  // anchor grid
  $('#anchorGrid').innerHTML = ANCH.map(([k]) =>
    `<button data-a="${k}" style="border:1px solid var(--hairline);border-radius:var(--radius-xs);background:var(--surface-raised);display:grid;place-items:center;cursor:pointer">
      <span style="width:7px;height:7px;border-radius:50%;background:var(--hairline-strong)"></span></button>`).join('');
  function paintAnchor() {
    $$('#anchorGrid button').forEach(b => {
      const on = b.dataset.a === anchor && !tile;
      b.style.borderColor = on ? 'var(--accent-2)' : 'var(--hairline)';
      b.style.background = on ? 'var(--accent-2-soft)' : 'var(--surface-raised)';
      b.firstElementChild.style.background = on ? 'var(--accent-2)' : 'var(--hairline-strong)';
    });
    $('#posLabel').textContent = tile ? '平铺' : (ANCH.find(a => a[0] === anchor)[1]);
  }
  $$('#anchorGrid button').forEach(b => b.addEventListener('click', () => {
    anchor = b.dataset.a; offset = null;
    if (tile) { tile = false; setTile(false); }
    paintAnchor(); render();
  }));

  // type toggle
  $$('#wmType button').forEach(b => b.addEventListener('click', () => {
    $$('#wmType button').forEach(x => { x.classList.remove('on'); x.style.background = 'transparent'; x.style.color = 'var(--text-muted)'; x.style.boxShadow = 'none'; });
    b.classList.add('on'); b.style.background = 'var(--surface-raised)'; b.style.color = 'var(--accent-2)'; b.style.boxShadow = 'var(--shadow-1)';
    type = b.dataset.t;
    $('#textGroup').style.display = type === 'text' ? '' : 'none';
    $('#logoGroup').style.display = type === 'logo' ? '' : 'none';
    render();
  }));
  // init active style
  const a0 = $('#wmType button.on'); a0.style.background = 'var(--surface-raised)'; a0.style.color = 'var(--accent-2)'; a0.style.boxShadow = 'var(--shadow-1)';

  // text + color
  $('#wmText').addEventListener('input', render);
  $$('#wmColors .sw').forEach(s => s.addEventListener('click', () => {
    $$('#wmColors .sw').forEach(x => x.classList.remove('on'));
    s.classList.add('on'); s.style.outline = '2px solid var(--accent-2)'; s.style.outlineOffset = '2px';
    $$('#wmColors .sw').forEach(x => { if (x !== s) { x.style.outline = 'none'; } });
    color = s.dataset.c; render();
  }));
  $('#wmColors .sw.on').style.outline = '2px solid var(--accent-2)';
  $('#wmColors .sw.on').style.outlineOffset = '2px';

  // tile toggle
  function setTile(on) {
    tile = on;
    $('#tileTog').style.background = on ? 'var(--accent-2)' : 'var(--surface-active)';
    $('#tileTog').firstElementChild.style.left = on ? '16px' : '2px';
    paintAnchor(); render();
  }
  $('#tileTog').parentElement.addEventListener('click', () => setTile(!tile));

  // shadow chips
  $$('.chips[data-group="shadow"] .chip2').forEach(c => c.addEventListener('click', () => {
    $$('.chips[data-group="shadow"] .chip2').forEach(x => x.classList.remove('on')); c.classList.add('on');
    shadow = c.textContent; render();
  }));

  // ---- render ----
  function markStyle(forTile) {
    const size = sval('size'), op = sval('opacity') / 100, rot = sval('rotate');
    let css = `font-family:'Space Grotesk','Noto Sans SC',sans-serif;font-weight:600;white-space:nowrap;` +
      `font-size:${size * (forTile ? 0.8 : 1)}cqw;color:${color};opacity:${op};transform:rotate(${rot}deg);`;
    if (shadow === '阴影') css += `text-shadow:0 2px 8px rgba(0,0,0,.55);`;
    if (shadow === '描边') css += `-webkit-text-stroke:1px ${color === '#ffffff' ? 'rgba(0,0,0,.5)' : 'rgba(255,255,255,.6)'};`;
    let pad = '', radius = '', bg = '';
    if (shadow === '底板') { bg = `background:${color === '#ffffff' ? 'rgba(0,0,0,.32)' : 'rgba(255,255,255,.7)'};`; pad = 'padding:.3em .6em;'; radius = 'border-radius:.3em;'; }
    return css + bg + pad + radius;
  }
  function content() {
    if (type === 'logo') {
      const size = sval('size');
      return `<span style="display:inline-flex;align-items:center;gap:.4em;font-family:'Space Grotesk';font-weight:700;font-size:${size}cqw;color:${color}">
        <span style="width:1.1em;height:1.1em;border-radius:50%;background:linear-gradient(96deg,#19b3c4 0 49%,transparent 49% 51%,#e0457b 51%);box-shadow:inset 0 0 0 1px rgba(0,0,0,.1)"></span>JanusPic</span>`;
    }
    return $('#wmText').value || '水印文字';
  }

  function render() {
    layer.style.containerType = 'inline-size';
    const op = sval('opacity') / 100, margin = sval('margin');
    if (tile) {
      const cells = [];
      for (let r = 0; r < 4; r++) for (let c = 0; c < 5; c++) {
        cells.push(`<div style="display:grid;place-items:center"><div style="${markStyle(true)}">${content()}</div></div>`);
      }
      layer.innerHTML = `<div style="position:absolute;inset:0;display:grid;grid-template-columns:repeat(5,1fr);grid-template-rows:repeat(4,1fr);opacity:1">${cells.join('')}</div>`;
      return;
    }
    const [px, py, jx, jy] = POS[anchor];
    const ox = offset ? offset.x : px, oy = offset ? offset.y : py;
    layer.innerHTML = `<div class="wm-mark" style="position:absolute;left:${ox}%;top:${oy}%;transform:translate(${ox > 60 ? '-100%' : ox < 40 ? '0' : '-50%'}, ${oy > 60 ? '-100%' : oy < 40 ? '0' : '-50%'});padding:${margin * 0.4}cqw;pointer-events:auto;cursor:grab">
      <div style="${markStyle(false)}">${content()}</div></div>`;
    bindDrag();
  }
  function bindDrag() {
    const mark = layer.querySelector('.wm-mark'); if (!mark) return;
    mark.addEventListener('pointerdown', e => {
      e.preventDefault(); mark.style.cursor = 'grabbing';
      const frame = $('#frame');
      const move = ev => {
        const r = frame.getBoundingClientRect();
        offset = { x: Math.max(2, Math.min(98, (ev.clientX - r.left) / r.width * 100)), y: Math.max(2, Math.min(98, (ev.clientY - r.top) / r.height * 100)) };
        render();
      };
      const up = () => { window.removeEventListener('pointermove', move); window.removeEventListener('pointerup', up); };
      window.addEventListener('pointermove', move); window.addEventListener('pointerup', up);
    });
  }

  // init
  JP.wireTheme(); JP.wireZoom(); JP.initSliders(document, render); JP.wireCompare();
  JP.wireFooter({
    undo: 0,
    onReset: () => {
      ['size:6', 'opacity:70', 'rotate:0', 'margin:4'].forEach(p => { const [k, v] = p.split(':'); const i = $(`.slider[data-key="${k}"] input`); i.value = v; JP.paintSlider(i.closest('.slider')); });
      anchor = 'br'; offset = null; setTile(false); shadow = '无';
      $$('.chips[data-group="shadow"] .chip2').forEach((x, i) => x.classList.toggle('on', i === 0));
      paintAnchor(); render(); toast('已重置', 'i-rotate-ccw');
    },
    onApply: () => toast('已应用水印 · 已替换显示图'),
    onExport: () => toast('对相册批量加水印…', 'i-watermark'),
  });
  paintAnchor();
  render();
})();
