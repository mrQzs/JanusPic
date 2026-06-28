/* ============================================================
   JanusPic · 对比选片 — 交互
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];
  const app = $('#app');
  const LET = ['A', 'B', 'C', 'D'];

  /* ---------- 候选数据（harbour_sunrise 系列近似帧 + 邻组） ---------- */
  // name, hue, 快门, ISO, 光圈, rating, fav, verdict, best
  const CANDS = [
    { name: 'harbour_sunrise_05', hue: 26, sh: '1/200', iso: 100, ap: 'ƒ8', rate: 3, fav: 0, v: null, best: 0 },
    { name: 'harbour_sunrise_06', hue: 24, sh: '1/250', iso: 100, ap: 'ƒ8', rate: 4, fav: 0, v: null, best: 0 },
    { name: 'harbour_sunrise_07', hue: 30, sh: '1/250', iso: 100, ap: 'ƒ9', rate: 5, fav: 1, v: 'adopt', best: 1 },
    { name: 'harbour_sunrise_08', hue: 36, sh: '1/320', iso: 125, ap: 'ƒ9', rate: 2, fav: 0, v: 'reject', best: 0 },
    { name: 'fjord_pano_02', hue: 205, sh: '1/500', iso: 100, ap: 'ƒ11', rate: 3, fav: 0, v: null, best: 0 },
    { name: 'fjord_pano_03', hue: 214, sh: '1/500', iso: 100, ap: 'ƒ11', rate: 4, fav: 1, v: null, best: 0 },
    { name: 'fjord_pano_04', hue: 220, sh: '1/640', iso: 100, ap: 'ƒ11', rate: 3, fav: 0, v: null, best: 0 },
    { name: 'cliff_path_18', hue: 150, sh: '1/160', iso: 200, ap: 'ƒ5.6', rate: 4, fav: 0, v: null, best: 0 },
  ];

  /* ---------- 状态 ---------- */
  let slots = [0, 2, 4, 5];   // 各槽位载入的候选索引
  let active = 0;             // 当前活动槽位
  let zoom = 100;
  let split = 50;            // 滑块分隔 %

  const paneCount = () => app.dataset.mode === '4' ? 4 : 2;
  const bg = (hue) => `background-color:oklch(0.72 0.085 ${hue})`;
  const exline = (c) => `${c.sh} · ${c.ap} · ISO${c.iso}`;
  const stars = (rate, big) => [0, 1, 2, 3, 4].map(i =>
    `<svg class="${big ? 'st' : 'rd'} ${i < rate ? 'on' : ''}" data-star="${i + 1}">${big ? `<use href="#${i < rate ? 'i-favorite-on' : 'i-favorite'}"></use>` : ''}</svg>`).join('');

  /* ---------- 渲染窗格 ---------- */
  function renderPanes() {
    const mode = app.dataset.mode;
    const panes = $('#panes');
    if (mode === 'slider') { renderSlider(); return; }
    const n = paneCount();
    let h = '';
    for (let i = 0; i < n; i++) {
      const c = CANDS[slots[i]];
      const cls = [i === active ? 'active' : '', c.v === 'adopt' ? 'adopt' : '', c.v === 'reject' ? 'reject' : '', c.best ? 'best' : ''].join(' ');
      h += `<div class="pane ${cls}" data-slot="${i}">
        <div class="pimg" style="${bg(c.hue)};transform:scale(${zoom / 100})"></div>
        <div class="pane-tag"><span class="slot">${LET[i]}</span><div><div class="nm">${c.name}.jpg</div><div class="ex">${exline(c)}</div></div></div>
        <div class="pane-rate">
          <div class="stars" data-rate>${[0, 1, 2, 3, 4].map(k => `<svg class="i st ${k < c.rate ? 'on' : ''}" data-star="${k + 1}"><use href="#${k < c.rate ? 'i-favorite-on' : 'i-favorite'}"></use></svg>`).join('')}</div>
          <svg class="i fav ${c.fav ? 'on' : ''}" data-fav><use href="#${c.fav ? 'i-favorite-on' : 'i-favorite'}"></use></svg>
        </div>
        <div class="pane-best"><svg class="i"><use href="#i-favorite-on"></use></svg>最佳</div>
        <div class="pane-foot">
          <button class="vbtn adopt ${c.v === 'adopt' ? 'on' : ''}" data-v="adopt"><svg class="i"><use href="#i-check"></use></svg>采用</button>
          <button class="vbtn reject ${c.v === 'reject' ? 'on' : ''}" data-v="reject"><svg class="i"><use href="#i-close"></use></svg>淘汰</button>
          <div class="sp"></div>
          <button class="vbtn crown ${c.best ? 'on' : ''}" data-best title="设为最佳"><svg class="i"><use href="#i-favorite-on"></use></svg></button>
        </div>
        <div class="pane-zoom">${zoom}%</div>
      </div>`;
    }
    panes.innerHTML = h;
  }

  function renderSlider() {
    const a = CANDS[slots[0]], b = CANDS[slots[1]];
    $('#panes').innerHTML = `
      <div class="slider-pane" id="sliderPane" style="--split:${split}%">
        <div class="sp-img a" style="${bg(a.hue)};transform:scale(${zoom / 100})"></div>
        <div class="sp-img b" style="${bg(b.hue)};transform:scale(${zoom / 100})"></div>
        <div class="sp-lab a"><span class="slot">A</span><span class="nm">${a.name}.jpg</span></div>
        <div class="sp-lab b"><span class="slot">B</span><span class="nm">${b.name}.jpg</span></div>
        <div class="sp-handle" id="spHandle"><div class="grip"><svg class="i"><use href="#i-flip-h"></use></svg></div></div>
        <div class="pane-zoom">${zoom}%</div>
      </div>`;
    bindSlider();
  }

  /* ---------- 滑块拖拽 ---------- */
  function bindSlider() {
    const pane = $('#sliderPane'), handle = $('#spHandle');
    if (!pane) return;
    const move = (clientX) => {
      const r = pane.getBoundingClientRect();
      split = Math.max(4, Math.min(96, ((clientX - r.left) / r.width) * 100));
      pane.style.setProperty('--split', split + '%');
    };
    const down = (e) => {
      e.preventDefault();
      const mv = (ev) => move((ev.touches ? ev.touches[0] : ev).clientX);
      const up = () => { document.removeEventListener('pointermove', mv); document.removeEventListener('pointerup', up); };
      document.addEventListener('pointermove', mv); document.addEventListener('pointerup', up);
    };
    handle.addEventListener('pointerdown', down);
    pane.addEventListener('pointerdown', (e) => { if (!e.target.closest('.sp-lab')) move(e.clientX); });
  }

  /* ---------- 渲染胶片条 ---------- */
  function renderStrip() {
    const inSlot = {}; slots.slice(0, app.dataset.mode === 'slider' ? 2 : paneCount()).forEach((ci, i) => inSlot[ci] = LET[i]);
    $('#strip').innerHTML = CANDS.map((c, i) =>
      `<div class="thumb ${inSlot[i] != null ? 'inslot' : ''}" data-ci="${i}" style="${bg(c.hue)}">
        <div class="t-fill"></div>
        <span class="slotbadge">${inSlot[i] || ''}</span>
        ${c.fav ? `<svg class="i star"><use href="#i-favorite-on"></use></svg>` : ''}
        <div class="rdots">${[0, 1, 2, 3, 4].map(k => `<span class="rd ${k < c.rate ? 'on' : ''}"></span>`).join('')}</div>
        ${c.v ? `<span class="vflag ${c.v}"></span>` : ''}
      </div>`).join('');
  }

  /* ---------- 计数 / 状态 ---------- */
  function updateCounts() {
    const a = CANDS.filter(c => c.v === 'adopt').length;
    const r = CANDS.filter(c => c.v === 'reject').length;
    $('#cAdopt').textContent = a; $('#cReject').textContent = r; $('#cTodo').textContent = CANDS.length - a - r;
  }
  function updateStatus() {
    const mode = app.dataset.mode;
    $('#sbMode').textContent = mode === 'slider' ? 'A·B 滑块' : mode + ' 联对比';
    const c = CANDS[slots[active]];
    $('#sbActive').textContent = `活动:${LET[active]} · ${c.name}.jpg`;
    $('#sbZoom').textContent = zoom + '%';
    $('#slotSel').textContent = LET[active];
  }

  /* ---------- 全量刷新 ---------- */
  function refresh() { renderPanes(); renderStrip(); updateCounts(); updateStatus(); }

  /* ---------- 窗格内交互 ---------- */
  $('#panes').addEventListener('click', (e) => {
    const pane = e.target.closest('.pane'); if (!pane) return;
    const i = +pane.dataset.slot;
    const c = CANDS[slots[i]];
    const starEl = e.target.closest('[data-star]');
    if (starEl) { c.rate = +starEl.dataset.star === c.rate ? 0 : +starEl.dataset.star; refresh(); return; }
    if (e.target.closest('[data-fav]')) { c.fav ^= 1; refresh(); return; }
    const vb = e.target.closest('[data-v]');
    if (vb) { c.v = c.v === vb.dataset.v ? null : vb.dataset.v; refresh(); return; }
    if (e.target.closest('[data-best]')) { const was = c.best; CANDS.forEach(x => x.best = 0); c.best = was ? 0 : 1; refresh(); return; }
    // 否则:设为活动槽位
    active = i; refresh();
  });

  /* ---------- 胶片条:载入活动槽位 ---------- */
  $('#strip').addEventListener('click', (e) => {
    const t = e.target.closest('.thumb'); if (!t) return;
    slots[active] = +t.dataset.ci;
    refresh();
  });
  $('#slotSel').addEventListener('click', () => {
    const n = app.dataset.mode === 'slider' ? 2 : paneCount();
    active = (active + 1) % n; refresh();
  });

  /* ---------- 模式 ---------- */
  function setMode(m) {
    app.dataset.mode = m;
    if (active >= (m === 'slider' ? 2 : (m === '4' ? 4 : 2))) active = 0;
    $$('#modeSeg button').forEach(b => b.classList.toggle('on', b.dataset.modeVal === m));
    $$('#segMode button').forEach(b => b.classList.toggle('on', b.dataset.modeVal === m));
    refresh();
  }
  $$('#modeSeg button, #segMode button').forEach(b => b.addEventListener('click', () => setMode(b.dataset.modeVal)));

  /* ---------- 缩放 ---------- */
  function setZoom(z) {
    zoom = +z;
    $('#zoomRange').value = z; $('#zoomVal').textContent = z + '%';
    $$('#segZoom button').forEach(b => b.classList.toggle('on', +b.dataset.zoomVal === zoom));
    refresh();
  }
  $('#zoomRange').addEventListener('input', (e) => setZoom(e.target.value));
  $$('#segZoom button').forEach(b => b.addEventListener('click', () => setZoom(b.dataset.zoomVal)));
  $('#syncChk').addEventListener('click', function () {
    this.classList.toggle('on');
    app.dataset.sync = this.classList.contains('on') ? 'on' : 'off';
  });

  /* ---------- 主题 ---------- */
  function setTheme(t) {
    document.documentElement.setAttribute('data-theme', t);
    $$('#segTheme button').forEach(b => b.classList.toggle('on', b.dataset.themeVal === t));
  }
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => setTheme(b.dataset.themeVal)));
  $('#btn-theme').addEventListener('click', () => setTheme(document.documentElement.getAttribute('data-theme') === 'dark' ? 'light' : 'dark'));

  /* ---------- 演示折叠 ---------- */
  $('#demoCollapse').addEventListener('click', () => {
    const d = $('#demo'); const col = d.classList.toggle('collapsed');
    $('.d-body', d).style.display = col ? 'none' : 'flex';
    $('#demoCollapse').querySelector('.i').style.transform = col ? 'rotate(180deg)' : '';
  });

  refresh();
})();
