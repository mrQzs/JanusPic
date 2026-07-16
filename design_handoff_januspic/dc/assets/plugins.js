/* ============================================================
   JanusPic · 公共插件库 plugins.js → window.JP
   被 color / border / annotate / batch 复用。
   约定:
     滑杆  <div class="slider" data-key data-bip data-min data-max data-reset data-suffix>
              <div class="sl-row"><span class="sl-name"/><span class="sl-val"/></div>
              <div class="sl-track"><span class="sl-base"/><span class="sl-fill"/><input type="range"/></div>
     分区  <section class="sec"><header class="sec-head">…<button data-reset-sec/></header><div class="sec-body">…</div></section>
     底栏  按钮 [data-ft="reset|apply|export|cancel"] · 撤销计数 [data-ft="undo"]
     缩放  [data-zoom="in|out|fit|actual"] · 显示 [data-zoom-val] · 目标 [data-zoom-target]
     对比  按住 [data-compare] → 画布加 .show-before
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  /* ---------- Toast ---------- */
  let toastEl, toastTimer;
  function toast(msg, icon) {
    if (!toastEl) {
      toastEl = document.createElement('div');
      toastEl.className = 'jp-toast';
      document.body.appendChild(toastEl);
    }
    toastEl.innerHTML = (icon ? `<svg class="i"><use href="#${icon}"></use></svg>` : '') + `<span>${msg}</span>`;
    toastEl.classList.add('show');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => toastEl.classList.remove('show'), 2200);
  }

  /* ---------- 滑杆 ---------- */
  function paintSlider(sl) {
    if (!sl) return;
    const input = $('input', sl);
    if (!input) return;
    const min = +input.min, max = +input.max, v = +input.value;
    const pct = max === min ? 0 : (v - min) / (max - min) * 100;
    const fill = $('.sl-fill', sl);
    const bip = sl.dataset.bip === '1';
    if (fill) {
      if (bip) {
        const lo = Math.min(50, pct), hi = Math.max(50, pct);
        fill.style.left = lo + '%';
        fill.style.width = (hi - lo) + '%';
      } else {
        fill.style.left = '0%';
        fill.style.width = pct + '%';
      }
    }
    const valEl = $('.sl-val', sl);
    if (valEl) {
      const suffix = sl.dataset.suffix || '';
      const sign = bip && v > 0 ? '+' : '';
      valEl.textContent = sign + v + suffix;
      valEl.classList.toggle('zero', bip && v === 0);
    }
  }
  function sval(key) {
    const input = $(`.slider[data-key="${key}"] input`);
    return input ? +input.value : 0;
  }
  function initSliders(root, onChange) {
    $$('.slider', root).forEach(sl => {
      paintSlider(sl);
      const input = $('input', sl);
      if (!input || input.dataset.wired) return;
      input.dataset.wired = '1';
      input.addEventListener('input', () => { paintSlider(sl); if (onChange) onChange(sl); });
    });
  }
  function resetSection(sec, cb) {
    if (!sec) return;
    $$('.slider', sec).forEach(sl => {
      const input = $('input', sl);
      if (!input) return;
      input.value = sl.dataset.bip === '1' ? 0 : (sl.dataset.reset || 0);
      paintSlider(sl);
    });
    if (cb) cb();
  }

  /* ---------- 分区折叠 ---------- */
  function wireCollapse() {
    $$('.sec').forEach(sec => {
      const head = $('.sec-head', sec);
      if (!head || head.dataset.wired) return;
      head.dataset.wired = '1';
      head.addEventListener('click', e => {
        if (e.target.closest('[data-reset-sec]')) return;
        sec.classList.toggle('collapsed');
      });
    });
  }

  /* ---------- 主题 ---------- */
  function applyTheme(t) {
    document.documentElement.setAttribute('data-theme', t);
    try { localStorage.setItem('janus-theme', t); } catch (e) {}
    $$('[data-theme-val]').forEach(b => b.classList.toggle('on', b.dataset.themeVal === t));
    $$('[data-theme-toggle] use').forEach(u => u.setAttribute('href', t === 'dark' ? '#i-sun' : '#i-moon'));
  }
  function wireTheme() {
    let saved = 'light';
    try { saved = localStorage.getItem('janus-theme') || 'light'; } catch (e) {}
    applyTheme(saved);
    $$('[data-theme-toggle]').forEach(b => b.addEventListener('click', () =>
      applyTheme(document.documentElement.getAttribute('data-theme') === 'dark' ? 'light' : 'dark')));
    $$('[data-theme-val]').forEach(b => b.addEventListener('click', () => applyTheme(b.dataset.themeVal)));
  }

  /* ---------- 缩放 ---------- */
  function wireZoom() {
    const target = $('[data-zoom-target]');
    const out = $('[data-zoom-val]');
    let z = 100;
    const steps = [25, 33, 50, 67, 75, 100, 125, 150, 200, 300, 400];
    function apply() {
      z = Math.max(10, Math.min(800, z));
      if (target) target.style.transform = `scale(${z / 100})`;
      if (out) out.textContent = Math.round(z) + '%';
    }
    function nearest(dir) {
      if (dir > 0) return steps.find(s => s > z + 0.5) || z + 25;
      return [...steps].reverse().find(s => s < z - 0.5) || Math.max(10, z - 25);
    }
    $$('[data-zoom]').forEach(b => b.addEventListener('click', () => {
      const k = b.dataset.zoom;
      if (k === 'in') z = nearest(1);
      else if (k === 'out') z = nearest(-1);
      else if (k === 'fit') z = 100;
      else if (k === 'actual') z = 100;
      apply();
    }));
    apply();
    return { set: v => { z = v; apply(); }, get: () => z };
  }

  /* ---------- 前后对比(按住) ---------- */
  function wireCompare(cb) {
    const canvas = $('.ws-canvas');
    $$('[data-compare]').forEach(btn => {
      const down = e => { e.preventDefault(); canvas && canvas.classList.add('show-before'); btn.classList.add('on'); };
      const up = () => { canvas && canvas.classList.remove('show-before'); btn.classList.remove('on'); };
      btn.addEventListener('pointerdown', down);
      btn.addEventListener('pointerup', up);
      btn.addEventListener('pointerleave', up);
      btn.addEventListener('pointercancel', up);
    });
    if (cb) cb();
  }

  /* ---------- 底栏 ---------- */
  function wireFooter(opts = {}) {
    const map = { reset: opts.onReset, apply: opts.onApply, export: opts.onExport, cancel: opts.onCancel };
    Object.entries(map).forEach(([k, fn]) => {
      if (!fn) return;
      $$(`[data-ft="${k}"]`).forEach(b => b.addEventListener('click', fn));
    });
    if (opts.onCancel) $$('.ws-close').forEach(b => b.addEventListener('click', opts.onCancel));
    if (opts.undo != null) {
      const u = $('[data-ft="undo"] .undo-n') || $('[data-ft="undo"]');
      if (u) u.textContent = opts.undo;
    }
  }

  window.JP = { $, $$, toast, sval, paintSlider, initSliders, resetSection, wireCollapse, wireTheme, wireZoom, wireCompare, wireFooter };
})();
