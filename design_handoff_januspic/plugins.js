/* ============================================================
   JanusPic · 编辑工作台 — 通用行为
   主题切换 · 滑块绘制 · 对比(原图/对比/结果 + 分屏拖动) · 缩放 HUD ·
   折叠分组 · 撤销/重做/重置/应用 · 吐司。
   每个插件页只需提供自己的预览渲染回调与专属控件。
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  /* ---------- toast ---------- */
  let toastEl, tT;
  function toast(msg, icon) {
    if (!toastEl) {
      toastEl = document.createElement('div');
      toastEl.className = 'toast';
      toastEl.innerHTML = `<svg class="i"><use href="#i-check"></use></svg><span></span>`;
      document.body.appendChild(toastEl);
    }
    toastEl.querySelector('span').textContent = msg;
    toastEl.querySelector('use').setAttribute('href', '#' + (icon || 'i-check'));
    toastEl.classList.add('show');
    clearTimeout(tT); tT = setTimeout(() => toastEl.classList.remove('show'), 1600);
  }

  /* ---------- theme ---------- */
  function wireTheme() {
    const saved = localStorage.getItem('janus-theme');
    if (saved) document.documentElement.setAttribute('data-theme', saved);
    $$('[data-theme-toggle]').forEach(btn => btn.addEventListener('click', () => {
      const dark = document.documentElement.getAttribute('data-theme') === 'dark';
      const next = dark ? 'light' : 'dark';
      document.documentElement.setAttribute('data-theme', next);
      localStorage.setItem('janus-theme', next);
      btn.querySelector('use')?.setAttribute('href', next === 'dark' ? '#i-sun' : '#i-moon');
    }));
    // initial icon
    $$('[data-theme-toggle]').forEach(btn => {
      const dark = document.documentElement.getAttribute('data-theme') === 'dark';
      btn.querySelector('use')?.setAttribute('href', dark ? '#i-sun' : '#i-moon');
    });
  }

  /* ---------- sliders ---------- */
  function paintSlider(sl) {
    const input = $('input', sl);
    const min = +sl.dataset.min, max = +sl.dataset.max, bip = sl.dataset.bip === '1', unit = sl.dataset.unit || '';
    const v = +input.value, pct = (v - min) / (max - min) * 100;
    const knob = $('.knob', sl); if (knob) knob.style.left = pct + '%';
    const fill = $('.fill', sl);
    if (fill) {
      if (bip) {
        const c = 50;
        if (pct >= c) { fill.style.left = c + '%'; fill.style.width = (pct - c) + '%'; }
        else { fill.style.left = pct + '%'; fill.style.width = (c - pct) + '%'; }
      } else { fill.style.left = '0%'; fill.style.width = pct + '%'; }
    }
    const val = sl.dataset.key && document.querySelector(`[data-valof="${sl.dataset.key}"]`);
    if (val) val.textContent = (bip && v > 0 ? '+' : '') + v + unit;
  }
  function initSliders(root, onInput) {
    $$('.slider', root).forEach(sl => {
      paintSlider(sl);
      const input = $('input', sl);
      if (input.dataset._wired) return;
      input.dataset._wired = '1';
      input.addEventListener('input', () => { paintSlider(sl); onInput && onInput(sl); });
    });
  }
  function sval(key, root = document) {
    const s = root.querySelector(`.slider[data-key="${key}"] input`);
    return s ? +s.value : 0;
  }

  /* ---------- compare (before / compare / after + split drag) ---------- */
  function wireCompare(onChange) {
    const seg = $('.cmp-seg'); if (!seg) return;
    const after = $('.cv-after'), split = $('.cv-split'), frame = $('.frame');
    function set(mode) {
      $$('button', seg).forEach(b => b.classList.toggle('on', b.dataset.c === mode));
      if (after) {
        if (mode === 'before') { after.style.opacity = '0'; after.classList.remove('clip'); }
        else if (mode === 'after') { after.style.opacity = '1'; after.classList.remove('clip'); }
        else { after.style.opacity = '1'; after.classList.add('clip'); }
      }
      if (split) split.style.display = mode === 'compare' ? 'block' : 'none';
      const tb = $('.cv-tag.b'), ta = $('.cv-tag.a');
      if (tb) tb.style.display = mode === 'after' ? 'none' : 'block';
      if (ta) ta.style.display = mode === 'before' ? 'none' : 'block';
      window.JP._cmp = mode;
      onChange && onChange(mode);
    }
    $$('button', seg).forEach(b => b.addEventListener('click', () => set(b.dataset.c)));
    // split drag
    if (split && frame) {
      let drag = false;
      const move = (e) => {
        if (!drag) return;
        const r = frame.getBoundingClientRect();
        const cx = e.clientX ?? (e.touches && e.touches[0].clientX);
        const x = Math.max(3, Math.min(97, (cx - r.left) / r.width * 100));
        frame.style.setProperty('--split', x + '%');
      };
      split.addEventListener('mousedown', e => { drag = true; e.preventDefault(); });
      window.addEventListener('mousemove', move);
      window.addEventListener('mouseup', () => drag = false);
      split.addEventListener('touchstart', () => drag = true, { passive: true });
      window.addEventListener('touchmove', move, { passive: true });
      window.addEventListener('touchend', () => drag = false);
      frame.style.setProperty('--split', '50%');
    }
    window.JP._cmp = 'compare';
    set('compare');
  }

  /* ---------- zoom HUD ---------- */
  function wireZoom() {
    const wrap = $('.zoom'); if (!wrap) return;
    const zEl = $('.z', wrap);
    let z = 100;
    const steps = [25, 33, 50, 66, 75, 100, 125, 150, 200, 300, 400];
    const show = () => { if (zEl) zEl.textContent = z + '%'; };
    wrap.querySelector('[data-z="out"]')?.addEventListener('click', () => { z = steps[Math.max(0, steps.indexOf(z) - 1)] || 25; show(); });
    wrap.querySelector('[data-z="in"]')?.addEventListener('click', () => { z = steps[Math.min(steps.length - 1, steps.indexOf(z) + 1)] || 100; show(); });
    $('[data-z="fit"]')?.addEventListener('click', () => { z = 100; show(); toast('适应窗口', 'i-fit'); });
    show();
  }

  /* ---------- collapsible sections ---------- */
  function wireCollapse(root = document) {
    $$('.sec-head.click', root).forEach(h => h.addEventListener('click', () => h.closest('.sec').classList.toggle('collapsed')));
  }

  /* ---------- footer (undo/redo/reset/apply/cancel) ---------- */
  function wireFooter(opts = {}) {
    let undo = opts.undo ?? 0;
    const uBtn = $('#btnUndo'), rBtn = $('#btnRedo');
    const refresh = () => { if (uBtn) uBtn.disabled = undo <= 0; if (rBtn) rBtn.disabled = false; };
    uBtn?.addEventListener('click', () => { if (undo > 0) { undo--; toast('已撤销', 'i-rotate-ccw'); refresh(); opts.onUndo && opts.onUndo(); } });
    rBtn?.addEventListener('click', () => { undo++; toast('已重做', 'i-rotate-cw'); refresh(); opts.onRedo && opts.onRedo(); });
    $('#btnReset')?.addEventListener('click', () => { opts.onReset ? opts.onReset() : toast('已重置全部', 'i-rotate-ccw'); });
    $('#btnApply')?.addEventListener('click', () => opts.onApply ? opts.onApply() : toast('已应用 · 已替换显示图（可撤销）'));
    $('#btnExport')?.addEventListener('click', () => opts.onExport ? opts.onExport() : toast('应用并另存为…', 'i-download'));
    $('#btnCancel, .ws-close')?.addEventListener?.('click', () => toast('已取消'));
    $$('#btnCancel, .ws-close').forEach(b => b.addEventListener('click', () => opts.onCancel ? opts.onCancel() : toast('已取消')));
    refresh();
  }

  /* ---------- section reset (bipolar sliders → 0) ---------- */
  function resetSection(secEl, onInput) {
    $$('.slider', secEl).forEach(sl => {
      const i = $('input', sl);
      if (sl.dataset.bip === '1') i.value = 0;
      else if (sl.dataset.reset != null) i.value = sl.dataset.reset;
      paintSlider(sl);
    });
    onInput && onInput();
  }

  window.JP = {
    $, $$, toast, wireTheme, paintSlider, initSliders, sval,
    wireCompare, wireZoom, wireCollapse, wireFooter, resetSection, _cmp: 'compare',
  };
})();
