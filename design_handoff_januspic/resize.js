/* ============================================================
   JanusPic · 缩放 / 导出 P12 — 交互
   像素尺寸(锁比) · 缩放滑块 · 预设 · 重采样 · 格式/质量 · 体积估算
   ============================================================ */
(function () {
  const { $, $$, toast, sval } = window.JP;
  const ORIG_W = 4000, ORIG_H = 2667, RATIO = ORIG_W / ORIG_H, ORIG_BYTES = 9.4 * 1024 * 1024;
  const inW = $('#inW'), inH = $('#inH'), sizeBox = $('#sizeBox'), sizeBadge = $('#sizeBadge'), cvScale = $('#cvScale');
  let locked = true, fmt = 'jpg';

  // 导出选项
  const OPTS = [['strip', '移除 EXIF / GPS 元数据', true], ['icc', '嵌入 sRGB 色彩描述', true], ['progressive', '渐进式编码', false], ['suffix', '文件名追加尺寸后缀', true]];
  $('#optList').innerHTML = OPTS.map(([k, label, on]) =>
    `<label style="display:flex;align-items:center;gap:10px;padding:7px 0;font-size:var(--text-sm);color:var(--text-muted);cursor:pointer" data-opt="${k}">
      <span class="tog" style="width:34px;height:20px;border-radius:10px;background:${on ? 'var(--accent-2)' : 'var(--surface-active)'};position:relative;flex:none;transition:background .15s">
        <span style="position:absolute;left:${on ? '16px' : '2px'};top:2px;width:16px;height:16px;border-radius:50%;background:#fff;box-shadow:var(--shadow-1);transition:left .15s"></span></span>
      ${label}</label>`).join('');
  $$('#optList [data-opt]').forEach(l => l.addEventListener('click', () => {
    const tog = l.querySelector('.tog'), on = tog.style.background.includes('var(--accent-2)') || getComputedStyle(tog).background.includes('rgb') && tog.dataset.on === '1';
    const isOn = tog.dataset.on === '1' || (tog.dataset.on == null && OPTS.find(o => o[0] === l.dataset.opt)[2]);
    const next = !isOn; tog.dataset.on = next ? '1' : '0';
    tog.style.background = next ? 'var(--accent-2)' : 'var(--surface-active)';
    tog.firstElementChild.style.left = next ? '16px' : '2px';
  }));

  function fmtBytes(b) {
    if (b >= 1024 * 1024) return (b / 1024 / 1024).toFixed(b >= 5 * 1024 * 1024 ? 1 : 2) + ' MB';
    return Math.round(b / 1024) + ' KB';
  }

  function setDims(w, h, from) {
    w = Math.max(1, Math.round(w)); h = Math.max(1, Math.round(h));
    inW.value = w; inH.value = h;
    const pct = Math.round(w / ORIG_W * 100);
    // size box visual (relative to original, min 18%)
    const vis = Math.max(0.2, w / ORIG_W);
    sizeBox.style.width = (vis * 100) + '%'; sizeBox.style.height = (vis * 100) + '%';
    sizeBadge.textContent = `${w} × ${h}`;
    cvScale.textContent = `缩放至 ${pct}%`;
    if (from !== 'scale') { const s = $('.slider[data-key="scale"] input'); s.value = Math.max(5, Math.min(200, pct)); JP.paintSlider(s.closest('.slider')); }
    estimate(w, h);
  }

  function estimate(w, h) {
    const px = w * h;
    const q = sval('quality') / 100;
    const FACTOR = { jpg: 0.92, png: 3.4, webp: 0.55, avif: 0.34 };
    let bytes;
    if (fmt === 'png') bytes = px * FACTOR.png * 0.5;
    else bytes = px * FACTOR[fmt] * (0.25 + q * 0.9);
    bytes = Math.max(8 * 1024, bytes);
    $('#estSize').textContent = fmtBytes(bytes);
    const delta = Math.round((1 - bytes / ORIG_BYTES) * 100);
    $('#estDelta').textContent = (delta >= 0 ? '↓ ' + delta : '↑ ' + (-delta)) + '%';
    $('#estDelta').style.color = delta >= 0 ? 'var(--success)' : 'var(--warning)';
  }

  // width/height inputs
  inW.addEventListener('input', () => { let w = +inW.value || 1; let h = locked ? w / RATIO : +inH.value; setDims(w, h, 'w'); });
  inH.addEventListener('input', () => { let h = +inH.value || 1; let w = locked ? h * RATIO : +inW.value; setDims(w, h, 'h'); });
  $('#lockBtn').addEventListener('click', () => {
    locked = !locked;
    $('#lockBtn').classList.toggle('on', locked);
    $('#lockBtn').style.borderColor = locked ? 'var(--accent-2-line)' : 'var(--hairline)';
    $('#lockBtn').querySelector('use').setAttribute('href', locked ? '#i-link' : '#i-unlock');
    toast(locked ? '已锁定纵横比' : '已解锁纵横比', locked ? 'i-lock' : 'i-unlock');
  });

  // scale slider
  const scaleSlider = $('.slider[data-key="scale"] input');
  scaleSlider.addEventListener('input', () => {
    const pct = +scaleSlider.value;
    setDims(ORIG_W * pct / 100, ORIG_H * pct / 100, 'scale');
  });

  // presets
  const PRE = {
    '原始': [ORIG_W, ORIG_H], '50%': [2000, 1333], '25%': [1000, 667],
    '4K': [3840, 2560], '1080p': [1620, 1080], '微信': [1280, 853], '微博': [2048, 1365], '头像': [800, 800],
  };
  $$('.chips[data-group="dimpreset"] .chip2').forEach(c => c.addEventListener('click', () => {
    $$('.chips[data-group="dimpreset"] .chip2').forEach(x => x.classList.remove('on')); c.classList.add('on');
    const [w, h] = PRE[c.textContent];
    if (c.textContent === '头像') { locked = false; $('#lockBtn').classList.remove('on'); $('#lockBtn').querySelector('use').setAttribute('href', '#i-unlock'); }
    setDims(w, h, 'preset');
  }));

  // format
  $$('#fmtRow .fmt-card').forEach(c => c.addEventListener('click', () => {
    $$('#fmtRow .fmt-card').forEach(x => x.classList.remove('on')); c.classList.add('on');
    fmt = c.dataset.f;
    $('#qualityCtrl').style.display = fmt === 'png' ? 'none' : '';
    estimate(+inW.value, +inH.value);
  }));
  $('.slider[data-key="quality"] input').addEventListener('input', () => estimate(+inW.value, +inH.value));

  // resample dropdown (cycle demo)
  const RESAMPLE = ['Lanczos(锐利,推荐)', '双三次(平滑)', '双线性(快速)', '最近邻(像素艺术)'];
  let rsIdx = 0;
  $('#resample').addEventListener('click', () => {
    rsIdx = (rsIdx + 1) % RESAMPLE.length;
    $('#resample').firstChild.textContent = RESAMPLE[rsIdx] + ' ';
  });

  // init
  JP.wireTheme(); JP.wireZoom();
  JP.initSliders(document);
  JP.wireFooter({});
  $('#btnExport2').addEventListener('click', () => toast(`导出 ${inW.value}×${inH.value} ${fmt.toUpperCase()} · ${$('#estSize').textContent}`, 'i-download'));
  $('#btnBatch').addEventListener('click', () => toast('批量导出当前相册…', 'i-download'));
  setDims(2000, 1333, 'init');
})();
