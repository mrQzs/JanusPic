/* ============================================================
   JanusPic · 滤镜库 P19 — 交互
   实时大图网格(每个缩略图都套真实 CSS 滤镜) · LUT 分类 · 强度/颗粒/暗角
   ============================================================ */
(function () {
  const { $, $$, toast, sval } = window.JP;
  const after = $('#cvAfter'), sceneA = $('#sceneA'), grain = $('#grain'), afterTag = $('#afterTag'), curName = $('#curName');

  /* css filter recipe per look */
  const FILTERS = [
    { n: 'ORIGINAL', cat: '全部', k: 'none', f: 'none', tone: 'none' },
    { n: 'CLARENDON', cat: '经典', k: '高对比 · 冷青', f: 'contrast(1.18) saturate(1.28) brightness(1.04) hue-rotate(-8deg)', tone: 'linear-gradient(0deg, oklch(0.5 0.12 240 / .18), transparent)' },
    { n: 'GINGHAM', cat: '经典', k: '柔雾 · 暖', f: 'contrast(0.92) saturate(0.9) brightness(1.08) sepia(0.12)', tone: 'linear-gradient(0deg, oklch(0.9 0.05 80 / .14), transparent)' },
    { n: 'JUNO', cat: '经典', k: '暖红强化', f: 'contrast(1.12) saturate(1.4) brightness(1.02) sepia(0.1) hue-rotate(-6deg)', tone: 'none' },
    { n: 'LARK', cat: '经典', k: '通透 · 降红', f: 'contrast(1.05) saturate(1.12) brightness(1.06) hue-rotate(4deg)', tone: 'none' },
    { n: 'KODAK GOLD', cat: '胶片', k: '金黄暖调', f: 'contrast(1.08) saturate(1.22) sepia(0.24) brightness(1.04)', tone: 'linear-gradient(0deg, oklch(0.8 0.12 70 / .2), transparent)' },
    { n: 'PORTRA 400', cat: '胶片', k: '低饱 · 肤色', f: 'contrast(0.96) saturate(0.92) brightness(1.06) sepia(0.1)', tone: 'linear-gradient(0deg, oklch(0.85 0.06 60 / .12), transparent)' },
    { n: 'FUJI PRO', cat: '胶片', k: '青绿冷调', f: 'contrast(1.06) saturate(1.06) brightness(1.02) hue-rotate(10deg)', tone: 'linear-gradient(0deg, oklch(0.6 0.1 180 / .14), transparent)' },
    { n: 'CINESTILL', cat: '胶片', k: '夜景红霓', f: 'contrast(1.14) saturate(1.18) brightness(0.98) hue-rotate(-10deg)', tone: 'linear-gradient(0deg, oklch(0.55 0.16 20 / .16), transparent)' },
    { n: 'VINTAGE', cat: '胶片', k: '褪色复古', f: 'contrast(0.88) saturate(0.78) sepia(0.3) brightness(1.05)', tone: 'linear-gradient(0deg, oklch(0.7 0.08 70 / .22), transparent)' },
    { n: 'NOIR', cat: '黑白', k: '高反差黑白', f: 'grayscale(1) contrast(1.4) brightness(1.0)', tone: 'none' },
    { n: 'SILVER', cat: '黑白', k: '银盐中灰', f: 'grayscale(1) contrast(1.08) brightness(1.08)', tone: 'none' },
    { n: 'SELENIUM', cat: '黑白', k: '冷调黑白', f: 'grayscale(0.92) contrast(1.2) brightness(1.02) hue-rotate(200deg) saturate(0.4)', tone: 'linear-gradient(0deg, oklch(0.5 0.06 250 / .14), transparent)' },
    { n: 'SEPIA', cat: '黑白', k: '怀旧棕调', f: 'grayscale(0.4) sepia(0.7) contrast(1.05) brightness(1.04)', tone: 'none' },
    { n: 'TEAL & ORANGE', cat: '电影', k: '青橙大片', f: 'contrast(1.16) saturate(1.32) brightness(1.0) hue-rotate(-4deg)', tone: 'linear-gradient(180deg, oklch(0.7 0.12 60 / .14), oklch(0.5 0.1 220 / .18))' },
    { n: 'BLOCKBUSTER', cat: '电影', k: '暖肤冷影', f: 'contrast(1.2) saturate(1.18) brightness(0.98)', tone: 'linear-gradient(180deg, oklch(0.75 0.1 55 / .12), oklch(0.45 0.1 235 / .2))' },
    { n: 'MOODY', cat: '电影', k: '暗调情绪', f: 'contrast(1.22) saturate(0.86) brightness(0.9)', tone: 'linear-gradient(0deg, oklch(0.3 0.06 250 / .26), transparent)' },
    { n: 'BLEACH', cat: '电影', k: '漂白银盐', f: 'contrast(1.3) saturate(0.5) brightness(1.08)', tone: 'none' },
    { n: 'NEO TOKYO', cat: '电影', k: '霓虹品紫', f: 'contrast(1.18) saturate(1.5) brightness(0.96) hue-rotate(-18deg)', tone: 'linear-gradient(180deg, oklch(0.6 0.16 340 / .2), oklch(0.5 0.14 270 / .18))' },
    { n: 'K-2383', cat: 'LUT', k: '.cube · 柯达', f: 'contrast(1.1) saturate(1.24) sepia(0.18) brightness(1.03)', tone: 'linear-gradient(0deg, oklch(0.78 0.1 75 / .16), transparent)', lut: true },
    { n: 'F-250D', cat: 'LUT', k: '.cube · 富士', f: 'contrast(1.04) saturate(1.0) brightness(1.04) hue-rotate(8deg)', tone: 'linear-gradient(0deg, oklch(0.6 0.08 170 / .14), transparent)', lut: true },
    { n: 'A-7S CINE', cat: 'LUT', k: '.cube · S-Log', f: 'contrast(1.24) saturate(1.16) brightness(0.97)', tone: 'linear-gradient(180deg, oklch(0.7 0.08 55 / .1), oklch(0.45 0.1 240 / .18))', lut: true },
    { n: 'REC709', cat: 'LUT', k: '.cube · 标准', f: 'contrast(1.08) saturate(1.05) brightness(1.0)', tone: 'none', lut: true },
  ];

  let curIdx = 1;
  const favs = new Set([1, 14]);
  let cat = '全部', favOnly = false;

  function thumbScene() {
    return `<div class="scn scene"><div class="sky-sun"></div><div class="skyline"></div>
      <span class="post" style="left:24%;height:14%"></span><span class="post" style="left:71%;height:16%"></span></div>`;
  }

  function renderGrid() {
    const grid = $('#labGrid');
    const list = FILTERS.filter(f => (cat === '全部' || f.cat === cat || (cat !== '全部' && f.n === 'ORIGINAL')) && (!favOnly || favs.has(FILTERS.indexOf(f)) || f.n === 'ORIGINAL'));
    grid.innerHTML = list.map(f => {
      const i = FILTERS.indexOf(f);
      return `<div class="lab-card ${i === curIdx ? 'on' : ''}" data-i="${i}">
        <div class="lab-thumb">
          ${thumbScene().replace('class="scn scene"', `class="scn scene" style="filter:${f.f}"`)}
          ${f.tone !== 'none' ? `<div class="scn" style="background:${f.tone};mix-blend-mode:soft-light"></div>` : ''}
          <button class="lab-fav ${favs.has(i) ? 'on' : ''}" data-fav="${i}" title="收藏"><svg class="i i-sm"><use href="#i-favorite"></use></svg></button>
        </div>
        <div class="lab-meta"><span class="lab-name">${f.n}</span><span class="lab-kind">${f.lut ? '◆ ' : ''}${f.cat}</span></div>
      </div>`;
    }).join('');
    bindCards();
  }
  function bindCards() {
    $$('#labGrid .lab-card').forEach(c => c.addEventListener('click', e => {
      if (e.target.closest('[data-fav]')) return;
      curIdx = +c.dataset.i; applyFilter(); renderGrid();
      toast('已套用 · ' + FILTERS[curIdx].n, 'i-filter');
    }));
    $$('#labGrid [data-fav]').forEach(b => b.addEventListener('click', e => {
      e.stopPropagation();
      const i = +b.dataset.fav;
      favs.has(i) ? favs.delete(i) : favs.add(i);
      b.classList.toggle('on', favs.has(i));
    }));
  }

  function applyFilter() {
    const f = FILTERS[curIdx];
    const strength = sval('strength') / 100;
    curName.textContent = f.n; afterTag.textContent = f.n;
    // strength → opacity blend of recipe; emulate via mixing identity & full
    if (f.f === 'none') {
      sceneA.style.filter = 'none';
    } else {
      sceneA.style.filter = f.f;
      sceneA.style.opacity = (0.45 + strength * 0.55).toFixed(2);
    }
    // tone overlay
    let tone = sceneA.parentElement.querySelector('.tone-ov');
    if (!tone) { tone = document.createElement('div'); tone.className = 'tone-ov'; tone.style.cssText = 'position:absolute;inset:0;mix-blend-mode:soft-light;pointer-events:none;z-index:1'; sceneA.parentElement.appendChild(tone); }
    tone.style.background = f.tone === 'none' ? 'none' : f.tone;
    tone.style.opacity = strength.toFixed(2);
    // vignette
    let vig = sceneA.parentElement.querySelector('.vig-ov');
    if (!vig) { vig = document.createElement('div'); vig.className = 'vig-ov'; vig.style.cssText = 'position:absolute;inset:0;pointer-events:none;z-index:2'; sceneA.parentElement.appendChild(vig); }
    const vg = sval('vignette') / 100;
    vig.style.background = `radial-gradient(120% 120% at 50% 50%, transparent 55%, oklch(0.1 0.02 250 / ${(vg * 0.85).toFixed(2)}) 100%)`;
    // grain
    const g = sval('grain') / 100;
    grain.style.cssText = `position:absolute;inset:0;z-index:3;pointer-events:none;opacity:${(g * 0.5).toFixed(2)};mix-blend-mode:overlay;` +
      `background-image:repeating-radial-gradient(oklch(1 0 0 / .5) 0 0.4px, transparent 0.4px 1.2px);background-size:3px 3px`;
  }

  /* category */
  $$('#labCat button').forEach(b => b.addEventListener('click', () => {
    $$('#labCat button').forEach(x => x.classList.remove('on')); b.classList.add('on');
    cat = b.dataset.cat; renderGrid();
  }));
  $('#favFilter').addEventListener('click', () => {
    favOnly = !favOnly; $('#favFilter').classList.toggle('on', favOnly); renderGrid();
    toast(favOnly ? '只看收藏' : '显示全部', 'i-favorite');
  });

  /* init */
  JP.wireTheme();
  JP.wireZoom();
  JP.wireCollapse();
  JP.initSliders(document, applyFilter);
  JP.wireCompare();
  JP.wireFooter({
    undo: 1,
    onReset: () => { curIdx = 0; ['strength', 'grain', 'vignette'].forEach(k => { const i = $(`.slider[data-key="${k}"] input`); i.value = i.dataset.reset || (k === 'strength' ? 100 : 0); JP.paintSlider(i.closest('.slider')); }); applyFilter(); renderGrid(); toast('已重置', 'i-rotate-ccw'); },
    onApply: () => toast('已应用 · ' + FILTERS[curIdx].n + ' 已替换显示图'),
    onExport: () => toast('应用并另存为…', 'i-download'),
  });
  renderGrid();
  applyFilter();
})();
