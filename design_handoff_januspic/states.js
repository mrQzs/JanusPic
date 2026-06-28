/* ============================================================
   JanusPic · 空/错/载态 — 交互
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  const SB = {
    welcome: ['sb-ready', '就绪 · 拖入或打开图片'],
    loading: ['sb-load', '解码中… · fjord_pano_huge.tiff'],
    error: ['sb-err', '解码失败 · corrupt_layered.psd'],
    emptyf: ['sb-ready', '空文件夹 · 0 张图片'],
  };
  let progT = null;

  function show(s) {
    $$('.state').forEach(el => el.classList.toggle('show', el.dataset.state === s));
    $$('.demo .pbtn[data-s]').forEach(b => b.classList.toggle('on', b.dataset.s === s));
    // statusbar
    const sb = $('#statusbar'); sb.className = 'statusbar ' + SB[s][0]; $('#sbText').textContent = SB[s][1];
    // dock
    const dock = $('#dock');
    if (s === 'loading') {
      dock.className = 'dock'; dock.innerHTML = '<div class="dock-strip">' + Array.from({ length: 12 }, () => '<div class="skel"></div>').join('') + '</div>';
    } else {
      dock.className = 'dock empty';
      dock.textContent = s === 'emptyf' ? '缩略图栏 · 此文件夹无图片' : '缩略图栏 · 未打开任何图片';
    }
    // loading progress sim
    clearTimeout(progT);
    if (s === 'loading') runProgress();
  }

  function runProgress() {
    let p = 8;
    const bar = $('#pbar'), txt = $('#pctTxt');
    const tick = () => {
      p += Math.random() * 12;
      if (p >= 100) { p = 100; }
      bar.style.width = p + '%'; txt.textContent = Math.round(p) + '%';
      if (p < 100) progT = setTimeout(tick, 280 + Math.random() * 260);
      else progT = setTimeout(() => { p = 6; tick(); }, 900); // loop for demo
    };
    tick();
  }

  $$('.demo .pbtn[data-s]').forEach(b => b.addEventListener('click', () => show(b.dataset.s)));

  // theme
  function setTheme(t) {
    document.documentElement.setAttribute('data-theme', t);
    $('#btnTheme').querySelector('use').setAttribute('href', t === 'dark' ? '#i-sun' : '#i-moon');
    $$('#segTheme button').forEach(x => x.classList.toggle('on', x.dataset.t === t));
  }
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => setTheme(b.dataset.t)));
  $('#btnTheme').addEventListener('click', () => setTheme(document.documentElement.getAttribute('data-theme') === 'dark' ? 'light' : 'dark'));

  show('welcome');
})();
