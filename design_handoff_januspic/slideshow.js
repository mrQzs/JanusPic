/* ============================================================
   JanusPic · 幻灯片放映 — 播放引擎
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];
  const player = $('#player');
  const TDUR = 800; // 转场时长 ms

  /* ---------- 图集（挪威系列） ---------- */
  // name, hue, 快门, 光圈, ISO, fav
  const IMAGES = [
    ['harbour_sunrise_07', 30, '1/250', 'ƒ9', 100, 1],
    ['fjord_pano_03', 214, '1/500', 'ƒ11', 100, 1],
    ['reindeer_herd_22', 95, '1/800', 'ƒ6.3', 200, 0],
    ['waterfall_long_09', 200, '1/4', 'ƒ16', 64, 0],
    ['cliff_path_18', 150, '1/160', 'ƒ5.6', 200, 0],
    ['boat_red_14', 32, '1/320', 'ƒ8', 100, 1],
    ['mountain_mist_27', 235, '1/200', 'ƒ8', 100, 0],
    ['lighthouse_19', 220, '1/500', 'ƒ9', 100, 0],
    ['village_dusk_31', 55, '1/60', 'ƒ4', 400, 0],
    ['glacier_blue_33', 215, '1/640', 'ƒ11', 100, 0],
    ['snow_trail_42', 245, '1/400', 'ƒ8', 100, 0],
    ['cabin_window_08', 48, '1/125', 'ƒ2.8', 400, 1],
    ['street_market_05', 70, '1/250', 'ƒ4', 320, 0],
    ['portrait_local_11', 35, '1/200', 'ƒ2', 200, 0],
    ['road_north_50', 185, '1/500', 'ƒ8', 100, 0],
    ['tent_night_02', 270, '15"', 'ƒ2.8', 1600, 1],
    ['moss_macro_44', 145, '1/160', 'ƒ5.6', 200, 0],
    ['fjord_pano_04', 220, '1/640', 'ƒ11', 100, 0],
    ['aurora_glow_12', 265, '8"', 'ƒ2.8', 3200, 1],
  ];
  const N = IMAGES.length;

  /* ---------- 状态（可持久化） ---------- */
  const DEF = { img: 0, interval: 6, transition: 'fade', ken: true, order: 'seq', loop: true, info: true, music: false, playing: true };
  let state = Object.assign({}, DEF);
  try { Object.assign(state, JSON.parse(localStorage.getItem('janus_slideshow') || '{}')); } catch (e) {}
  function save() { try { state.img = order[curIndex]; localStorage.setItem('janus_slideshow', JSON.stringify(state)); } catch (e) {} }

  let order = [];
  function buildOrder(keepImg) {
    if (state.order === 'shuffle') {
      const rest = [...Array(N).keys()].filter(i => i !== keepImg);
      for (let i = rest.length - 1; i > 0; i--) { const j = Math.floor(Math.random() * (i + 1));[rest[i], rest[j]] = [rest[j], rest[i]]; }
      order = keepImg != null ? [keepImg, ...rest] : rest.concat(keepImg == null ? [] : []);
      if (keepImg == null) order = [...Array(N).keys()];
    } else { order = [...Array(N).keys()]; }
  }

  /* ---------- 层 ---------- */
  const layers = { A: $('#layerA'), B: $('#layerB') };
  let activeL = 'A';
  let curIndex = 0;
  let slideStart = 0, advancing = false, transitioning = false;

  const grad = (h) => `linear-gradient(125deg, oklch(0.52 0.11 ${h}) 0%, oklch(0.32 0.05 ${(h + 22) % 360}) 54%, oklch(0.46 0.12 ${(h + 340) % 360}) 100%)`;
  function startKen(kenEl) {
    const n = 1 + Math.floor(Math.random() * 4);
    const dur = state.interval + 1.6;
    kenEl.style.animation = 'none'; void kenEl.offsetWidth;
    kenEl.style.animation = `kb${n} ${dur}s linear forwards`;
  }

  function paint(i, trans) {
    const o = IMAGES[order[i]];
    const inL = activeL === 'A' ? 'B' : 'A';
    const inEl = layers[inL], outEl = layers[activeL];
    const inKen = inEl.querySelector('.ken');
    inKen.style.backgroundImage = grad(o[1]);
    startKen(inKen);
    ['fade', 'slide', 'zoom'].forEach(x => { inEl.classList.remove('enter-' + x); outEl.classList.remove('exit-' + x); });
    inEl.classList.add('show');
    void inEl.offsetWidth;
    const t = trans || 'none';
    if (t !== 'none') {
      inEl.style.setProperty('--tdur', TDUR + 'ms'); outEl.style.setProperty('--tdur', TDUR + 'ms');
      inEl.classList.add('enter-' + t); outEl.classList.add('exit-' + t);
      transitioning = true;
      setTimeout(() => {
        outEl.classList.remove('show', 'exit-' + t); inEl.classList.remove('enter-' + t);
        activeL = inL; transitioning = false;
      }, TDUR);
    } else {
      outEl.classList.remove('show'); activeL = inL;
    }
  }

  /* ---------- 信息 / 进度 ---------- */
  let curTickFill = null;
  function fmt(s) { s = Math.max(0, Math.round(s)); return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0'); }
  function updateInfo() {
    const o = IMAGES[order[curIndex]];
    $('#ovName').textContent = o[0] + '.jpg';
    $('#ovEx').innerHTML = `<span>${o[2]} · ${o[3]} · ISO${o[4]}</span><span>SONY α7 IV</span>${o[5] ? '<span class="fav">★ 收藏</span>' : ''}`;
    $('#ovIdx').textContent = curIndex + 1;
    $('#ovTotal').textContent = N;
    $('#tDur').textContent = fmt(state.interval);
  }
  function renderTicks() {
    $('#ticks').innerHTML = order.map((_, k) =>
      `<div class="tk ${k < curIndex ? 'done' : ''} ${k === curIndex ? 'cur' : ''}" data-k="${k}"><div class="f"></div></div>`).join('');
    curTickFill = $('#ticks .tk.cur .f');
  }
  function setProgress(p) {
    if (curTickFill) curTickFill.style.width = (p * 100) + '%';
    $('#tCur').textContent = fmt(p * state.interval);
  }

  /* ---------- 切换 ---------- */
  function go(dir, animate) {
    let ni = curIndex + dir;
    if (ni >= N) { if (state.loop) ni = 0; else { ni = N - 1; setPlaying(false); return; } }
    if (ni < 0) ni = state.loop ? N - 1 : 0;
    curIndex = ni;
    paint(curIndex, animate ? state.transition : 'none');
    slideStart = performance.now();
    updateInfo(); renderTicks(); setProgress(0); save();
    setTimeout(() => { advancing = false; }, 60);
    activity();
  }
  function jump(k) { if (k === curIndex) return; curIndex = k; paint(k, state.transition); slideStart = performance.now(); updateInfo(); renderTicks(); setProgress(0); save(); activity(); }

  /* ---------- 播放循环 ---------- */
  function tick(now) {
    if (state.playing && !transitioning) {
      const p = Math.min(1, (now - slideStart) / (state.interval * 1000));
      setProgress(p);
      if (p >= 1 && !advancing) { advancing = true; go(1, true); }
    }
    requestAnimationFrame(tick);
  }

  function setPlaying(on) {
    state.playing = on;
    player.dataset.playing = on ? '1' : '0';
    const icon = on ? '#i-pause' : '#i-play';
    $('#btnPlay use').setAttribute('href', icon);
    $('#dPlay use').setAttribute('href', icon);
    if (on) { slideStart = performance.now() - 0; } // 继续
    save(); activity();
  }
  // 暂停时保留已过进度
  function togglePlay() {
    if (state.playing) {
      // 记录已过比例
      const elapsed = (performance.now() - slideStart);
      state._paused = elapsed;
      setPlaying(false);
    } else {
      slideStart = performance.now() - (state._paused || 0);
      setPlaying(true);
    }
  }

  /* ---------- 自动隐藏 ---------- */
  let idleTimer = null, setpopOpen = false;
  function activity() {
    player.classList.remove('idle');
    clearTimeout(idleTimer);
    if (state.playing && !setpopOpen) idleTimer = setTimeout(() => player.classList.add('idle'), 3000);
  }
  document.addEventListener('mousemove', activity);
  document.addEventListener('click', activity);

  /* ---------- 控件绑定 ---------- */
  $('#btnPlay').addEventListener('click', togglePlay);
  $('#dPlay').addEventListener('click', togglePlay);
  $('#btnPrev').addEventListener('click', () => { advancing = true; go(-1, true); });
  $('#btnNext').addEventListener('click', () => { advancing = true; go(1, true); });
  $('#ticks').addEventListener('click', (e) => { const t = e.target.closest('.tk'); if (t) jump(+t.dataset.k); });

  // 循环 / 随机 / 信息
  $('#optLoop').addEventListener('click', function () { state.loop = !state.loop; this.classList.toggle('on', state.loop); $('#setLoop').classList.toggle('on', state.loop); save(); });
  $('#optShuffle').addEventListener('click', function () { setOrder(state.order === 'shuffle' ? 'seq' : 'shuffle'); });
  $('#optInfo').addEventListener('click', function () { setInfo(!state.info); });

  function setOrder(o) {
    const keep = order[curIndex];
    state.order = o; buildOrder(keep); curIndex = 0;
    $('#optShuffle').classList.toggle('on', o === 'shuffle');
    $$('#setOrder button').forEach(b => b.classList.toggle('on', b.dataset.order === o));
    renderTicks(); setProgress(0); slideStart = performance.now(); save();
  }
  function setInfo(on) {
    state.info = on; player.dataset.info = on ? 'on' : 'off';
    $('#optInfo').classList.toggle('on', on);
    $('#setInfo').classList.toggle('on', on);
    $('#dInfo').classList.toggle('on', on);
    save();
  }
  function setKen(on) {
    state.ken = on; player.dataset.ken = on ? 'on' : 'off';
    $('#setKen').classList.toggle('on', on);
    $('#dKen').classList.toggle('on', on);
    save();
  }
  $('#dKen').addEventListener('click', () => setKen(!state.ken));
  $('#dInfo').addEventListener('click', () => setInfo(!state.info));

  /* ---------- 设置浮层 ---------- */
  $('#optSet').addEventListener('click', () => {
    setpopOpen = !setpopOpen;
    $('#setpop').classList.toggle('show', setpopOpen);
    $('#optSet').classList.toggle('on', setpopOpen);
    activity();
  });
  document.addEventListener('click', (e) => {
    if (setpopOpen && !e.target.closest('#setpop') && !e.target.closest('#optSet')) {
      setpopOpen = false; $('#setpop').classList.remove('show'); $('#optSet').classList.remove('on');
    }
  });
  $('#setInterval').addEventListener('input', (e) => { state.interval = +e.target.value; $('#setIntervalV').textContent = state.interval + 's'; updateInfo(); save(); });
  $$('#setTrans button').forEach(b => b.addEventListener('click', () => {
    state.transition = b.dataset.trans;
    $$('#setTrans button').forEach(x => x.classList.toggle('on', x === b)); save();
  }));
  $$('#setOrder button').forEach(b => b.addEventListener('click', () => setOrder(b.dataset.order)));
  $('#setKen').addEventListener('click', () => setKen(!state.ken));
  $('#setLoop').addEventListener('click', function () { state.loop = !state.loop; this.classList.toggle('on', state.loop); $('#optLoop').classList.toggle('on', state.loop); save(); });
  $('#setInfo').addEventListener('click', () => setInfo(!state.info));
  $('#setMusic').addEventListener('click', function () { state.music = !state.music; this.classList.toggle('on', state.music); save(); });

  /* ---------- 键盘 ---------- */
  document.addEventListener('keydown', (e) => {
    if (e.key === ' ') { e.preventDefault(); togglePlay(); }
    else if (e.key === 'ArrowLeft') { advancing = true; go(-1, true); }
    else if (e.key === 'ArrowRight') { advancing = true; go(1, true); }
    else if (e.key === 'Escape') { location.href = 'JanusPic 文件浏览.html'; }
  });

  /* ---------- 初始化 ---------- */
  function init() {
    // 还原 UI 到 state
    buildOrder(state.order === 'shuffle' ? state.img : null);
    curIndex = Math.max(0, order.indexOf(state.img)); if (curIndex < 0) curIndex = 0;
    $('#setInterval').value = state.interval; $('#setIntervalV').textContent = state.interval + 's';
    $$('#setTrans button').forEach(b => b.classList.toggle('on', b.dataset.trans === state.transition));
    $$('#setOrder button').forEach(b => b.classList.toggle('on', b.dataset.order === state.order));
    $('#setKen').classList.toggle('on', state.ken); player.dataset.ken = state.ken ? 'on' : 'off'; $('#dKen').classList.toggle('on', state.ken);
    $('#setLoop').classList.toggle('on', state.loop); $('#optLoop').classList.toggle('on', state.loop);
    $('#setMusic').classList.toggle('on', state.music);
    setInfo(state.info);
    $('#optShuffle').classList.toggle('on', state.order === 'shuffle');

    // 首帧
    const o = IMAGES[order[curIndex]];
    const k0 = layers.A.querySelector('.ken');
    k0.style.backgroundImage = grad(o[1]);
    startKen(k0);
    layers.A.classList.add('show');
    activeL = 'A';
    slideStart = performance.now();
    updateInfo(); renderTicks(); setProgress(0);
    setPlaying(state.playing);
    requestAnimationFrame(tick);
    activity();
  }
  init();
})();
