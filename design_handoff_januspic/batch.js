/* ============================================================
   JanusPic · 批量处理 — 交互
   队列渲染 · 流水线增删/排序/开关 · 输出命名预览 · 演示运行。
   依赖 plugins.js 暴露的 window.JP。
   ============================================================ */
(function () {
  const { $, $$, toast, wireTheme, initSliders, sval } = window.JP;
  wireTheme();

  /* ---------- 占位缩略图(柔和双色渐变) ---------- */
  function thumb(h1, h2) {
    return `linear-gradient(135deg, oklch(0.74 0.08 ${h1}) 0%, oklch(0.66 0.10 ${h2}) 100%)`;
  }

  /* ---------- 队列数据 ---------- */
  const FILES = [
    { n: 'harbour_sunrise_07.jpg', d: '4000 × 2667', s: '9.4 MB', g: [56, 28], st: 'wait' },
    { n: 'cliff_path_18.arw', d: '6000 × 4000', s: '48 MB', g: [150, 200], raw: 1, st: 'wait' },
    { n: 'fjord_pano_03.jpg', d: '9280 × 3100', s: '6.1 MB', g: [220, 255], st: 'wait' },
    { n: 'reindeer_herd_22.jpg', d: '4000 × 2667', s: '4.4 MB', g: [70, 95], st: 'wait' },
    { n: 'boat_red_14.jpg', d: '4000 × 2667', s: '4.1 MB', g: [25, 50], st: 'wait' },
    { n: 'mountain_mist_27.arw', d: '6000 × 4000', s: '47 MB', g: [235, 210], raw: 1, st: 'wait' },
    { n: 'street_market_05.jpg', d: '4000 × 2667', s: '4.7 MB', g: [40, 80], st: 'wait' },
    { n: 'aurora_night_31.jpg', d: '5200 × 3470', s: '7.8 MB', g: [180, 300], st: 'wait' },
    { n: 'forest_trail_12.jpg', d: '4000 × 6000', s: '5.6 MB', g: [140, 165], st: 'wait' },
    { n: 'lake_calm_44.png', d: '3200 × 2133', s: '12 MB', g: [210, 235], st: 'wait' },
    { n: 'dawn_pier_09.jpg', d: '4000 × 2667', s: '4.0 MB', g: [35, 300], st: 'wait' },
    { n: 'snow_field_50.arw', d: '6000 × 4000', s: '46 MB', g: [245, 220], raw: 1, st: 'wait' },
  ];
  let selected = 0;

  const stIcon = {
    wait: '<svg class="i st-wait"><use href="#i-clock"></use></svg>',
    run: '<span class="spin"></span>',
    done: '<svg class="i st-done"><use href="#i-check"></use></svg>',
    err: '<svg class="i st-err"><use href="#i-alert"></use></svg>',
    skip: '<svg class="i st-skip"><use href="#i-win-min"></use></svg>',
  };

  const qList = $('#qList');
  function renderQueue() {
    qList.innerHTML = '';
    FILES.forEach((f, i) => {
      const row = document.createElement('div');
      row.className = 'q-item' + (i === selected ? ' sel' : '');
      row.innerHTML =
        `<div class="q-thumb" style="background-image:${thumb(f.g[0], f.g[1])}">${f.raw ? '<span class="rawb">RAW</span>' : ''}<span class="q-prog" data-prog></span></div>
         <div class="q-meta"><div class="q-name">${f.n}</div><div class="q-sub">${f.d} · ${f.s}</div></div>
         <div class="q-status" data-status>${stIcon[f.st]}</div>`;
      row.addEventListener('click', () => { selected = i; renderQueue(); syncPreview(); });
      qList.appendChild(row);
    });
    $('#qCount').textContent = FILES.length;
    $('#qTotal').textContent = FILES.length;
    $('#qSel').textContent = '1';
  }

  /* ---------- 流水线数据 ---------- */
  let opSeq = 5;
  const OPS = [
    { id: 1, ic: 'i-resize', name: '调整尺寸', sum: '长边 <b>2048&nbsp;px</b> · Lanczos · 不放大', on: true },
    { id: 2, ic: 'i-adjust', name: '调色预设', sum: '应用预设 <b>风景</b> · 自动白平衡 · +12 自然饱和', on: true },
    { id: 3, ic: 'i-watermark', name: '添加水印', sum: '文字 <b>© Studio Janus</b> · 右下 · 不透明度 36%', on: true },
  ];
  const LIB = [
    { ic: 'i-crop', name: '裁剪比例', sum: '统一裁切到 <b>3 : 2</b> · 居中' },
    { ic: 'i-border', name: '添加边框', sum: '白色 <b>4%</b> 描边 + EXIF 铭牌' },
    { ic: 'i-enhance', name: '自动增强', sum: '一键对比度 / 去雾 / 锐化' },
    { ic: 'i-rotate-cw', name: '旋转 / 拉直', sum: '按 EXIF 方向自动校正' },
    { ic: 'i-mosaic', name: '马赛克遮挡', sum: '对检测到的人脸打码' },
    { ic: 'i-filter', name: '套用滤镜', sum: '滤镜 <b>胶片</b> · 强度 70%' },
  ];

  const opList = $('#opList');
  function renderOps() {
    opList.innerHTML = '';
    OPS.forEach((op, i) => {
      const card = document.createElement('div');
      card.className = 'op' + (op.on ? '' : ' off');
      card.innerHTML =
        `<div class="op-grip" title="拖动排序"><svg class="i"><use href="#i-grip"></use></svg></div>
         <div class="op-ic"><svg class="i"><use href="#${op.ic}"></use></svg></div>
         <div class="op-body">
           <div class="op-name">${op.name}<span class="op-step">步骤 ${i + 1}</span></div>
           <div class="op-sum">${op.sum}</div>
         </div>
         <div class="op-tail">
           <div class="switch${op.on ? ' on' : ''}" data-op-toggle></div>
           <button class="bx-iact" data-op-del title="移除此步"><svg class="i"><use href="#i-close"></use></svg></button>
         </div>`;
      card.querySelector('[data-op-toggle]').addEventListener('click', () => { op.on = !op.on; renderOps(); });
      card.querySelector('[data-op-del]').addEventListener('click', () => { OPS.splice(i, 1); renderOps(); });
      opList.appendChild(card);
      if (i < OPS.length - 1) {
        const ar = document.createElement('div');
        ar.className = 'pipe-arrow';
        ar.innerHTML = '<svg class="i"><use href="#i-chevron-down"></use></svg>';
        opList.appendChild(ar);
      }
    });
    $('#pipeCount').textContent = OPS.length + ' 步';
    $('#topHint').textContent = `流水线 ${OPS.length} 步 · 队列 ${FILES.length} 张`;
  }

  /* ---------- 添加操作菜单 ---------- */
  const opMenu = $('#opMenu');
  function buildMenu() {
    opMenu.innerHTML = '';
    LIB.forEach(item => {
      const mi = document.createElement('div');
      mi.className = 'mi';
      mi.innerHTML = `<svg class="i"><use href="#${item.ic}"></use></svg>${item.name}`;
      mi.addEventListener('click', () => {
        OPS.push({ id: ++opSeq, ic: item.ic, name: item.name, sum: item.sum, on: true });
        opMenu.classList.remove('show');
        renderOps();
        toast('已加入流水线 · ' + item.name, 'i-plus');
      });
      opMenu.appendChild(mi);
    });
  }
  $('#addOp').addEventListener('click', (e) => {
    e.stopPropagation();
    const r = e.currentTarget.getBoundingClientRect();
    const h = LIB.length * 38 + 12;
    // 优先在按钮上方弹出;空间不足则下方
    const top = r.top - h - 8 > 8 ? r.top - h - 8 : r.bottom + 8;
    opMenu.style.left = r.left + 'px';
    opMenu.style.top = top + 'px';
    opMenu.style.width = Math.max(230, r.width) + 'px';
    opMenu.classList.toggle('show');
  });
  document.addEventListener('click', () => opMenu.classList.remove('show'));
  opMenu.addEventListener('click', e => e.stopPropagation());

  $('#clearPipe').addEventListener('click', () => {
    OPS.length = 0;
    OPS.push(
      { id: 1, ic: 'i-resize', name: '调整尺寸', sum: '长边 <b>2048&nbsp;px</b> · Lanczos · 不放大', on: true },
      { id: 2, ic: 'i-adjust', name: '调色预设', sum: '应用预设 <b>风景</b> · 自动白平衡 · +12 自然饱和', on: true },
      { id: 3, ic: 'i-watermark', name: '添加水印', sum: '文字 <b>© Studio Janus</b> · 右下 · 不透明度 36%', on: true },
    );
    renderOps();
    toast('已重置流水线', 'i-rotate-ccw');
  });

  /* ---------- 输出:格式 / 质量 / 命名 ---------- */
  let fmt = 'jpg';
  const fmtRow = $('#fmtRow');
  fmtRow.addEventListener('click', e => {
    const card = e.target.closest('.fmt-card'); if (!card) return;
    $$('.fmt-card', fmtRow).forEach(c => c.classList.toggle('on', c === card));
    fmt = card.dataset.f;
    const q = +card.dataset.q;
    $('#qualityCtrl').style.display = q > 0 ? '' : 'none';
    syncPreview();
  });

  const tokens = { '{name}': 'harbour_sunrise_07', '{seq}': '001', '{date}': '2025-04-12', '{wxh}': '2048x1365', '{preset}': '风景' };
  const namePat = $('#namePat');
  $$('.token').forEach(t => t.addEventListener('click', () => {
    const pos = namePat.selectionStart ?? namePat.value.length;
    namePat.value = namePat.value.slice(0, pos) + t.dataset.tok + namePat.value.slice(pos);
    syncPreview();
  }));
  namePat.addEventListener('input', syncPreview);

  function syncPreview() {
    const f = FILES[selected];
    $('#prevName').textContent = f.n;
    $('#prevBefore').style.backgroundImage = thumb(f.g[0], f.g[1]);
    $('#prevAfter').style.backgroundImage = thumb(f.g[0], f.g[1]);
    // 输出名
    let out = namePat.value || '{name}';
    Object.entries(tokens).forEach(([k, v]) => { out = out.split(k).join(v); });
    const base = f.n.replace(/\.[^.]+$/, '');
    out = out.split('{name}').join(base);
    $('#nameOut').textContent = out + '.' + fmt;
    document.querySelector('.name-preview .old').textContent = base;
    // 输出尺寸/体积示意
    const q = +($('.fmt-card.on', fmtRow)?.dataset.q || 86);
    const stamp = fmt.toUpperCase() + (q > 0 ? ' · Q' + sval('quality') : '');
    $('#prevAfter').querySelector('.pc-stamp').textContent = stamp;
    $('#prevOut').textContent = '2048 × 1365 · ~' + (fmt === 'png' ? '3.1' : fmt === 'avif' ? '0.4' : fmt === 'webp' ? '0.6' : '0.9') + ' MB';
  }

  /* ---------- 通用开关 / 分段 ---------- */
  $$('[data-toggle]').forEach(s => s.addEventListener('click', () => s.classList.toggle('on')));
  $('#conflictSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    $$('#conflictSeg button').forEach(x => x.classList.toggle('on', x === b));
  });
  $('#addFiles').addEventListener('click', () => toast('从文件夹添加图片…', 'i-folder'));
  $('#clearFiles').addEventListener('click', () => toast('（演示)清空队列已禁用', 'i-trash'));
  $$('.ws-close, #btnCancel').forEach(b => b.addEventListener('click', () => toast('已取消')));

  /* ---------- 演示运行 ---------- */
  let running = false, timer = null;
  const btnGo = $('#btnGo'), goLbl = $('#goLbl'), pBar = $('#pBar'),
    pStat = $('#pStat'), pEta = $('#pEta');

  function resetRun() {
    FILES.forEach(f => f.st = 'wait');
    renderQueue();
    pBar.style.width = '0';
    $$('.q-prog').forEach(p => p.style.width = '0');
    pStat.innerHTML = '<span style="width:7px;height:7px;border-radius:50%;background:var(--success);display:inline-block"></span>就绪 · <b id="pReady">' + FILES.length + '</b> 张待处理';
    pEta.textContent = '预计 ~14s';
    goLbl.textContent = '开始处理 ' + FILES.length + ' 张';
    btnGo.querySelector('use').setAttribute('href', '#i-play');
    btnGo.classList.remove('running');
  }

  function startRun() {
    running = true;
    btnGo.classList.add('running');
    btnGo.querySelector('use').setAttribute('href', '#i-pause');
    goLbl.textContent = '处理中…';
    const total = FILES.length;
    let i = 0;          // current file index
    let p = 0;          // current file progress 0..100
    let curDur = FILES[0].raw ? 1500 : 850;
    let last = performance.now();

    timer = setInterval(() => {
      if (!running) return;
      const now = performance.now();
      const dt = now - last; last = now;
      const f = FILES[i];
      if (f.st !== 'run') { f.st = 'run'; renderQueue(); }

      p = Math.min(100, p + dt / curDur * 100);
      const rows = $$('.q-item');
      const prog = rows[i] && rows[i].querySelector('[data-prog]');
      if (prog) prog.style.width = p + '%';

      const overall = (i + p / 100) / total * 100;
      pBar.style.width = overall + '%';
      const remain = Math.max(0, total - i - p / 100);
      pEta.textContent = '剩余 ~' + Math.ceil(remain * 0.9) + 's · ' + Math.round(overall) + '%';
      pStat.innerHTML = '<span style="width:7px;height:7px;border-radius:50%;background:var(--accent-2);display:inline-block"></span>正在处理 <b>' + f.n + '</b> （' + (i + 1) + ' / ' + total + '）';

      if (p >= 100) {
        f.st = (i === 7) ? 'err' : (i === 9) ? 'skip' : 'done';
        renderQueue();
        i++; p = 0;
        if (i >= total) { clearInterval(timer); finishRun(); return; }
        curDur = FILES[i].raw ? 1500 : 850;
      }
    }, 55);
  }

  function finishRun() {
    running = false;
    pBar.style.width = '100%';
    const done = FILES.filter(f => f.st === 'done').length;
    const err = FILES.filter(f => f.st === 'err').length;
    const skip = FILES.filter(f => f.st === 'skip').length;
    pStat.innerHTML = '<svg class="i st-done" style="width:16px;height:16px"><use href="#i-check"></use></svg>完成 · <b style="color:var(--success)">' + done + ' 成功</b>' +
      (skip ? ' · <span style="color:var(--warning)">' + skip + ' 跳过</span>' : '') +
      (err ? ' · <span style="color:var(--danger)">' + err + ' 失败</span>' : '');
    pEta.textContent = '用时 12.6s';
    goLbl.textContent = '重新开始';
    btnGo.querySelector('use').setAttribute('href', '#i-rotate-cw');
    btnGo.classList.remove('running');
    toast('批处理完成 · ' + done + ' 张已导出', 'i-check');
  }

  btnGo.addEventListener('click', () => {
    if (running) { running = false; clearInterval(timer); resetRun(); toast('已停止', 'i-pause'); return; }
    if (FILES.some(f => f.st !== 'wait')) { resetRun(); }
    startRun();
  });

  /* ---------- init ---------- */
  renderQueue();
  renderOps();
  buildMenu();
  initSliders(document, syncPreview);
  syncPreview();
})();
