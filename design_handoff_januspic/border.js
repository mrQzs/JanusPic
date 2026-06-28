/* ============================================================
   JanusPic · 边框 / EXIF P18 — 交互
   框式(纯色/简约/拍立得/胶片/passe-partout/阴影) · 颜色 · 尺寸 · EXIF 卡
   边框作用于外层 matte，对原图非破坏，会增大输出画布。
   ============================================================ */
(function () {
  const { $, $$, toast, sval } = window.JP;
  const matte = $('#matte'), frame = $('#frame'), exifBar = $('#exifBar');

  const STYLES = [
    { k: 'none', n: '无', glyph: '<div style="width:22px;height:15px;border:1.5px dashed currentColor;border-radius:2px"></div>' },
    { k: 'solid', n: '纯色', glyph: '<div style="width:22px;height:15px;border:3px solid currentColor;border-radius:1px"></div>' },
    { k: 'thin', n: '细线', glyph: '<div style="width:22px;height:15px;border:1px solid currentColor;outline:3px solid var(--surface-active);outline-offset:-1px;border-radius:1px"></div>' },
    { k: 'polaroid', n: '拍立得', glyph: '<div style="width:18px;height:20px;background:currentColor;padding:2px 2px 5px;border-radius:1px"><div style="width:100%;height:100%;background:var(--surface-active)"></div></div>' },
    { k: 'film', n: '胶片', glyph: '<div style="width:22px;height:15px;background:currentColor;padding:0 3px;display:flex;align-items:center"><div style="width:100%;height:9px;background:var(--surface-active)"></div></div>' },
    { k: 'shadow', n: '浮影', glyph: '<div style="width:20px;height:14px;background:var(--surface-active);box-shadow:0 3px 5px currentColor;border-radius:1px"></div>' },
  ];
  let style = 'solid', color = '#ffffff', exif = false, exifLayout = '精简';

  $('#styleGrid').innerHTML = STYLES.map(s =>
    `<button class="ratio-cell ${s.k === style ? 'on' : ''}" data-style="${s.k}"><span class="glyph">${s.glyph}</span>${s.n}</button>`).join('');
  $$('#styleGrid .ratio-cell').forEach(b => b.addEventListener('click', () => {
    $$('#styleGrid .ratio-cell').forEach(x => x.classList.remove('on')); b.classList.add('on');
    style = b.dataset.style; render(); toast('边框 · ' + b.textContent.trim(), 'i-border');
  }));

  $$('#matteColors .msw').forEach(s => s.addEventListener('click', () => {
    $$('#matteColors .msw').forEach(x => { x.classList.remove('on'); x.style.outline = 'none'; });
    s.classList.add('on'); s.style.outline = '2px solid var(--accent-2)'; s.style.outlineOffset = '2px';
    color = s.dataset.c; render();
  }));
  $('#matteColors .msw.on').style.outline = '2px solid var(--accent-2)';
  $('#matteColors .msw.on').style.outlineOffset = '2px';

  // exif toggle
  $('#exifTog').parentElement.addEventListener('click', () => {
    exif = !exif;
    $('#exifTog').style.background = exif ? 'var(--accent-2)' : 'var(--surface-active)';
    $('#exifTog').firstElementChild.style.left = exif ? '16px' : '2px';
    render();
  });
  $$('.chips[data-group="exifLayout"] .chip2').forEach(c => c.addEventListener('click', () => {
    $$('.chips[data-group="exifLayout"] .chip2').forEach(x => x.classList.remove('on')); c.classList.add('on');
    exifLayout = c.textContent; render();
  }));

  function isDark(hex) {
    const c = hex.replace('#', ''); const r = parseInt(c.substr(0, 2), 16), g = parseInt(c.substr(2, 2), 16), b = parseInt(c.substr(4, 2), 16);
    return (r * 299 + g * 587 + b * 114) / 1000 < 128;
  }

  function exifHTML() {
    const dark = isDark(color);
    const tcol = dark ? '#f2f2f2' : '#1a1a1a', faint = dark ? 'rgba(242,242,242,.55)' : 'rgba(26,26,26,.5)';
    if (exifLayout === '徽标') {
      return `<div style="display:flex;align-items:center;gap:9px;justify-content:center;color:${tcol}">
        <span style="width:18px;height:18px;border-radius:50%;background:linear-gradient(96deg,#19b3c4 0 49%,transparent 49% 51%,#e0457b 51%)"></span>
        <span style="font-weight:600;letter-spacing:.02em">JanusPic</span>
        <span style="width:1px;height:14px;background:${faint}"></span>
        <span style="font-family:'JetBrains Mono';font-size:.82em;color:${faint}">35mm · f/8 · 1/250 · ISO100</span></div>`;
    }
    if (exifLayout === '详细') {
      return `<div style="display:flex;justify-content:space-between;align-items:flex-end;color:${tcol}">
        <div><div style="font-weight:600;font-size:1.05em">SONY α7 IV</div><div style="font-size:.82em;color:${faint};margin-top:2px;font-family:'JetBrains Mono'">FE 24-70mm F2.8 GM II</div></div>
        <div style="display:flex;gap:18px;text-align:center;font-family:'JetBrains Mono'">
          <div><div style="font-size:.7em;color:${faint}">焦距</div><div style="font-weight:600">35mm</div></div>
          <div><div style="font-size:.7em;color:${faint}">光圈</div><div style="font-weight:600">f/8</div></div>
          <div><div style="font-size:.7em;color:${faint}">快门</div><div style="font-weight:600">1/250</div></div>
          <div><div style="font-size:.7em;color:${faint}">ISO</div><div style="font-weight:600">100</div></div>
        </div></div>`;
    }
    // 精简
    return `<div style="display:flex;justify-content:space-between;color:${tcol};font-family:'JetBrains Mono';font-size:.9em">
      <span style="font-weight:600">SONY α7 IV</span><span style="color:${faint}">35mm · f/8 · 1/250s · ISO100</span></div>`;
  }

  function render() {
    const w = sval('bwidth'), rad = sval('bradius'), sh = sval('bshadow') / 100;
    matte.style.backgroundColor = color;
    matte.style.boxShadow = `0 ${sh * 30}px ${sh * 60}px oklch(0.1 0.02 250 / ${sh * 0.5})`;
    matte.style.borderRadius = (rad * 0.4) + 'px';
    frame.style.borderRadius = Math.max(0, rad - w) * 0.4 + 'px';
    $('#colorSec').style.display = (style === 'none' || style === 'shadow') ? 'none' : '';

    if (style === 'none') { matte.style.padding = '0'; matte.style.backgroundColor = 'transparent'; matte.style.boxShadow = sh ? matte.style.boxShadow : 'none'; }
    else if (style === 'polaroid') { matte.style.padding = `${w}% ${w}% ${w * 3.2}%`; }
    else if (style === 'film') { matte.style.padding = `${w * 1.4}% ${w * 0.5}%`; matte.style.backgroundColor = color === '#ffffff' ? '#16181c' : color; }
    else if (style === 'thin') { matte.style.padding = `${w}%`; }
    else if (style === 'shadow') { matte.style.padding = '0'; matte.style.backgroundColor = 'transparent'; matte.style.boxShadow = `0 ${(sh + .2) * 34}px ${(sh + .2) * 64}px oklch(0.1 0.02 250 / ${(sh + .2) * 0.55})`; }
    else { matte.style.padding = `${w}%`; }

    // film perforations
    let perf = matte.querySelector('.film-perf');
    if (style === 'film') {
      if (!perf) {
        perf = document.createElement('div'); perf.className = 'film-perf';
        perf.style.cssText = 'position:absolute;inset:0;pointer-events:none;z-index:1';
        perf.innerHTML = ['top:4%', 'bottom:4%'].map(pos => `<div style="position:absolute;${pos};left:4%;right:4%;height:6px;background:repeating-linear-gradient(90deg,transparent 0 6px,rgba(255,255,255,.85) 6px 12px);border-radius:1px"></div>`).join('');
        matte.style.position = 'relative'; matte.appendChild(perf);
      }
      perf.style.display = '';
    } else if (perf) perf.style.display = 'none';

    // exif
    exifBar.style.display = exif ? 'block' : 'none';
    if (exif) { exifBar.innerHTML = exifHTML(); exifBar.style.paddingTop = style === 'polaroid' ? '6px' : '14px'; }
  }

  JP.wireTheme(); JP.wireZoom(); JP.initSliders(document, render);
  JP.wireFooter({
    onReset: () => {
      ['bwidth:5', 'bradius:2', 'bshadow:40'].forEach(p => { const [k, v] = p.split(':'); const i = $(`.slider[data-key="${k}"] input`); i.value = v; JP.paintSlider(i.closest('.slider')); });
      style = 'solid'; color = '#ffffff'; exif = false;
      $$('#styleGrid .ratio-cell').forEach((x, i) => x.classList.toggle('on', i === 1));
      $('#exifTog').style.background = 'var(--surface-active)'; $('#exifTog').firstElementChild.style.left = '2px';
      render(); toast('已重置', 'i-rotate-ccw');
    },
    onApply: () => toast('已应用边框 · 画布已扩展'),
    onExport: () => toast('应用并另存为…', 'i-download'),
  });
  render();
})();
