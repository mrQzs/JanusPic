/* ============================================================
   JanusPic · 文件浏览 — 交互
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];
  const app = $('#app');

  /* ---------- 面包屑 ---------- */
  const CRUMB = [['此电脑', 'i-actual'], ['D:', null], ['Photos', null], ['2025', null], ['挪威', null]];
  function renderCrumb() {
    $('#crumb').innerHTML = CRUMB.map(([n, ic], i) => {
      const cur = i === CRUMB.length - 1;
      const seg = `<span class="crumb-seg ${cur ? 'cur' : ''}">${ic ? `<svg class="i"><use href="#${ic}"></use></svg>` : ''}${n}</span>`;
      return seg + (cur ? '' : '<span class="crumb-sep">›</span>');
    }).join('') + '<span class="path-tail"></span>';
  }

  /* ---------- 文件夹树 ---------- */
  // [缩进, 名称, 图标, 计数, on?, open?, leaf?]
  const TREE = {
    '快速访问': [
      [0, '主文件夹', 'i-actual', '', 0, 0, 1],
      [0, '桌面', 'i-image', '', 0, 0, 1],
      [0, '下载', 'i-download', '', 0, 0, 1],
      [0, '图片', 'i-image', '', 0, 0, 1],
    ],
    '收藏夹': [
      [0, '挪威精选', 'i-favorite-on', '8', 0, 0, 1],
      [0, '客片待选', 'i-favorite-on', '24', 0, 0, 1],
    ],
    '设备与文件夹': [
      [0, '本地磁盘 C:', 'i-actual', '', 0, 0, 1, 'drive', 86],
      [0, '资料盘 D:', 'i-folder', '', 0, 1, 0, 'drive', 61],
      [1, 'Photos', 'i-folder', '', 0, 1, 0],
      [2, '2024', 'i-folder', '', 0, 0, 0],
      [2, '2025', 'i-folder', '', 0, 1, 0],
      [3, '冰岛', 'i-folder', '312', 0, 0, 1],
      [3, '挪威', 'i-folder', '22', 1, 0, 1],
      [3, '京都', 'i-folder', '486', 0, 0, 1],
      [0, '素材盘 E:', 'i-folder', '', 0, 0, 0, 'drive', 94],
    ],
  };
  function renderTree() {
    let h = '';
    for (const cap in TREE) {
      h += `<div class="tree-cap">${cap}</div>`;
      for (const row of TREE[cap]) {
        const [ind, nm, ic, cnt, on, open, leaf, drive, used] = row;
        h += `<div class="tnode ${on ? 'on' : ''} ${open ? 'open' : ''}" style="padding-left:${8 + ind * 16}px">
          <span class="tw ${leaf ? 'leaf' : ''}"><svg class="i" style="transform:rotate(${open ? 0 : -90}deg)"><use href="#i-chevron-down"></use></svg></span>
          <span class="ic"><svg class="i"><use href="#${ic}"></use></svg></span>
          <span class="nm">${nm}</span>${cnt ? `<span class="cnt">${cnt}</span>` : ''}</div>`;
        if (drive) {
          h += `<div class="drive" style="padding-left:${8 + ind * 16 + 16}px">
            <div class="drive-bar"><div class="u ${used > 90 ? 'warn' : ''}" style="width:${used}%"></div></div>
            <div class="drive-lbl">${used}% 已用 · 剩余 ${Math.round((100 - used) * 4.8)} GB</div></div>`;
        }
      }
    }
    $('#tree').innerHTML = h;
  }

  /* ---------- 数据:子文件夹 + 图像 ---------- */
  const FOLDERS = [
    { id: 'f1', name: '精选', count: 8 },
    { id: 'f2', name: 'RAW 原片', count: 36 },
    { id: 'f3', name: '已导出', count: 12 },
  ];
  // name, hue, ext, w, h, MB, fav, rating(0-5), kind, date
  const IMAGES = [
    ['harbour_sunrise_07', 28, 'JPG', 4000, 2667, 3.82, 1, 5, 'img', '今天'],
    ['cliff_path_18', 150, 'ARW', 6000, 4000, 48.2, 0, 4, 'raw', '今天'],
    ['fjord_pano_03', 210, 'JPG', 9200, 3100, 6.10, 1, 5, 'img', '今天'],
    ['reindeer_herd_22', 95, 'JPG', 4000, 2667, 4.40, 0, 3, 'img', '今天'],
    ['aurora_clip_01', 265, 'MP4', 3840, 2160, 184.0, 0, 4, 'video', '今天'],
    ['waterfall_long_09', 200, 'JPG', 4000, 6000, 5.20, 0, 4, 'img', '今天'],
    ['village_dusk_31', 55, 'JPG', 4000, 2667, 3.95, 0, 0, 'img', '昨天'],
    ['boat_red_14', 32, 'JPG', 4000, 2667, 4.10, 1, 5, 'img', '昨天'],
    ['mountain_mist_27', 235, 'ARW', 6000, 4000, 47.6, 0, 3, 'raw', '昨天'],
    ['street_market_05', 70, 'JPG', 4000, 2667, 4.66, 0, 2, 'img', '昨天'],
    ['lighthouse_19', 220, 'JPG', 4000, 2667, 3.70, 0, 4, 'img', '昨天'],
    ['snow_trail_42', 245, 'JPG', 4000, 2667, 4.02, 0, 3, 'img', '本周'],
    ['cabin_window_08', 48, 'JPG', 3000, 4000, 2.90, 1, 4, 'img', '本周'],
    ['glacier_blue_33', 215, 'JPG', 5200, 3400, 7.30, 0, 5, 'img', '本周'],
    ['birds_flock_anim', 130, 'GIF', 1200, 800, 1.40, 0, 2, 'gif', '本周'],
    ['portrait_local_11', 35, 'JPG', 3200, 4800, 6.20, 0, 4, 'img', '本周'],
    ['road_north_50', 185, 'JPG', 4000, 2667, 3.55, 0, 1, 'img', '更早'],
    ['tent_night_02', 270, 'JPG', 4000, 2667, 4.88, 1, 5, 'img', '更早'],
    ['moss_macro_44', 145, 'JPG', 4000, 2667, 4.20, 0, 3, 'img', '更早'],
  ];
  const DATE_ORDER = ['今天', '昨天', '本周', '更早'];
  const KIND_BADGE = { raw: 'RAW', video: null, gif: 'GIF', img: null };
  const DATE_FULL = { 今天: '2025-04-12 14:22', 昨天: '2025-04-11 19:40', 本周: '2025-04-09 11:05', 更早: '2025-04-02 08:30' };

  function fileObj(im) {
    const [name, hue, ext, w, h, mb, fav, rate, kind, date] = im;
    return { id: name, name, hue, ext, w, h, mb, fav, rate, kind, date, isImg: true };
  }
  const ALL_IMG = IMAGES.map(fileObj);

  /* ---------- 状态 ---------- */
  let selected = new Set(['harbour_sunrise_07']);
  let focusId = 'harbour_sunrise_07';

  /* ---------- 缩略图填充 ---------- */
  const fillBg = (hue) => `style="background-color:oklch(0.72 0.08 ${hue})"`;

  function thumbInner(o) {
    let badges = '';
    const b = KIND_BADGE[o.kind];
    if (o.kind === 'raw') badges += `<span class="badge raw">RAW</span>`;
    else if (b) badges += `<span class="badge">${b}</span>`;
    if (o.kind === 'video') badges += `<span class="dur"><svg class="i"><use href="#i-fullscreen"></use></svg>0:24</span>`;
    if (o.rate > 0 && o.kind !== 'video') {
      badges += `<span class="rating">${[0, 1, 2, 3, 4].map(i => `<span class="rd ${i < o.rate ? 'on' : ''}"></span>`).join('')}</span>`;
    }
    return `<div class="fill"></div>
      <span class="pick"><svg class="i"><use href="#i-check"></use></svg></span>
      ${o.fav ? `<svg class="i star"><use href="#i-favorite-on"></use></svg>` : ''}
      ${badges}`;
  }

  /* ---------- 网格单元 ---------- */
  function cellGrid(o) {
    return `<div class="cell ${selected.has(o.id) ? 'sel' : ''}" data-id="${o.id}">
      <div class="thumb" ${fillBg(o.hue)}>${thumbInner(o)}</div>
      <div class="cname">${o.name}.${o.ext.toLowerCase()}</div>
      <div class="cmeta">${o.w}×${o.h} · ${o.mb < 1 ? Math.round(o.mb * 1024) + ' KB' : o.mb.toFixed(o.mb < 10 ? 2 : 1) + ' MB'}</div>
    </div>`;
  }
  function folderGrid(f) {
    return `<div class="cell folder ${selected.has(f.id) ? 'sel' : ''}" data-id="${f.id}" data-folder="1">
      <div class="thumb"><div class="ficon"><svg class="i"><use href="#i-folder"></use></svg></div><span class="fcount">${f.count} 项</span></div>
      <div class="cname">${f.name}</div>
      <div class="cmeta">文件夹</div>
    </div>`;
  }
  /* ---------- 详情行 ---------- */
  function cellDet(o) {
    return `<div class="cell det-row ${selected.has(o.id) ? 'sel' : ''}" data-id="${o.id}">
      <div class="det-th" ${fillBg(o.hue)}><div class="fill"></div></div>
      <div class="det-name"><span class="nm">${o.name}.${o.ext.toLowerCase()}</span>${o.fav ? `<svg class="i star" style="color:var(--accent-2)"><use href="#i-favorite-on"></use></svg>` : ''}</div>
      <div class="det-col col-type">${o.ext}</div>
      <div class="det-col col-date">${DATE_FULL[o.date]}</div>
      <div class="det-col col-size">${o.mb < 1 ? Math.round(o.mb * 1024) + ' KB' : o.mb.toFixed(o.mb < 10 ? 2 : 1) + ' MB'}</div>
      <div class="det-col col-dim">${o.w}×${o.h}</div>
    </div>`;
  }
  function folderDet(f) {
    return `<div class="cell det-row ${selected.has(f.id) ? 'sel' : ''}" data-id="${f.id}" data-folder="1">
      <div class="det-th" style="background:var(--surface-sunken);display:grid;place-items:center"><svg class="i" style="width:18px;height:18px;color:var(--accent)"><use href="#i-folder"></use></svg></div>
      <div class="det-name"><span class="nm">${f.name}</span></div>
      <div class="det-col col-type">文件夹</div>
      <div class="det-col col-date">2025-04-12 09:02</div>
      <div class="det-col col-size">${f.count} 项</div>
      <div class="det-col col-dim">—</div>
    </div>`;
  }

  /* ---------- 渲染网格区 ---------- */
  function render() {
    const view = app.dataset.view;
    const group = app.dataset.group;
    const cellFn = view === 'details' ? cellDet : cellGrid;
    const folderFn = view === 'details' ? folderDet : folderGrid;
    const wrapOpen = view === 'details' ? '' : '<div class="grid">';
    const wrapClose = view === 'details' ? '' : '</div>';
    let h = '';
    if (view === 'details') {
      h += `<div class="det-head"><div class="det-th" style="background:transparent;outline:none"></div>
        <div class="det-name">名称</div><div class="det-col col-type">类型</div>
        <div class="det-col col-date">修改日期</div><div class="det-col col-size">大小</div><div class="det-col col-dim">尺寸</div></div>`;
    }
    // 文件夹组
    h += `<div class="group-t">文件夹<span class="n">${FOLDERS.length}</span><span class="ln"></span></div>`;
    h += wrapOpen + FOLDERS.map(folderFn).join('') + wrapClose;
    // 图像
    if (group === 'date') {
      for (const d of DATE_ORDER) {
        const items = ALL_IMG.filter(o => o.date === d);
        if (!items.length) continue;
        h += `<div class="group-t">${d}<span class="n">${items.length}</span><span class="ln"></span></div>`;
        h += wrapOpen + items.map(cellFn).join('') + wrapClose;
      }
    } else {
      h += `<div class="group-t">图像<span class="n">${ALL_IMG.length}</span><span class="ln"></span></div>`;
      h += wrapOpen + ALL_IMG.map(cellFn).join('') + wrapClose;
    }
    $('#gridWrap').innerHTML = h;
    applySearch();
  }

  /* ---------- 信息面板 ---------- */
  function renderInfo() {
    const info = $('#info');
    if (!focusId) {
      info.innerHTML = `<div class="info-empty"><div><svg class="i"><use href="#i-image"></use></svg><div class="et">未选择项目</div></div></div>`;
      return;
    }
    const f = FOLDERS.find(x => x.id === focusId);
    if (f) {
      info.innerHTML = `
        <div class="info-prev" style="background:var(--surface-sunken);display:grid;place-items:center"><svg class="i" style="width:54px;height:54px;color:var(--accent)"><use href="#i-folder"></use></svg></div>
        <div class="info-name">${f.name}</div>
        <div class="info-sub">D:\\Photos\\2025\\挪威\\${f.name}</div>
        <div class="info-sec"><div class="info-sec-t">文件夹</div>
          <div class="irow"><span class="k">包含</span><span class="v">${f.count} 个项目</span></div>
          <div class="irow"><span class="k">修改日期</span><span class="v mono">2025-04-12 09:02</span></div>
        </div>
        <div class="info-actions"><button class="ibtn primary"><svg class="i"><use href="#i-open"></use></svg>进入</button><button class="ibtn"><svg class="i"><use href="#i-info"></use></svg>属性</button></div>`;
      return;
    }
    const o = ALL_IMG.find(x => x.id === focusId);
    if (!o) return;
    const sizeTxt = o.mb < 1 ? Math.round(o.mb * 1024) + ' KB' : o.mb.toFixed(o.mb < 10 ? 2 : 1) + ' MB';
    const camRows = o.kind === 'video'
      ? `<div class="irow"><span class="k">时长</span><span class="v">0:24 · 30 fps</span></div>
         <div class="irow"><span class="k">编码</span><span class="v">H.265 · 100 Mbps</span></div>`
      : `<div class="irow"><span class="k">机型</span><span class="v">SONY α7 IV</span></div>
         <div class="irow"><span class="k">曝光</span><span class="v mono">1/250 ƒ8 ISO100</span></div>
         <div class="irow"><span class="k">焦距</span><span class="v">35 mm</span></div>`;
    info.innerHTML = `
      <div class="info-prev" ${fillBg(o.hue)}><div class="fill"></div></div>
      <div class="info-name">${o.fav ? `<svg class="i star"><use href="#i-favorite-on"></use></svg>` : ''}${o.name}.${o.ext.toLowerCase()}</div>
      <div class="info-sub">${o.ext} · ${o.w} × ${o.h} · ${sizeTxt}</div>
      <div class="info-rate">${[0, 1, 2, 3, 4].map(i => `<svg class="i rs ${i < o.rate ? 'on' : ''}"><use href="#${i < o.rate ? 'i-favorite-on' : 'i-favorite'}"></use></svg>`).join('')}</div>
      <div class="info-sec"><div class="info-sec-t">文件</div>
        <div class="irow"><span class="k">类型</span><span class="v">${o.kind === 'raw' ? 'Sony RAW (ARW)' : o.kind === 'video' ? 'MPEG-4 视频' : o.kind === 'gif' ? 'GIF 动图' : 'JPEG 图像'}</span></div>
        <div class="irow"><span class="k">尺寸</span><span class="v mono">${o.w} × ${o.h}</span></div>
        <div class="irow"><span class="k">大小</span><span class="v">${sizeTxt}</span></div>
        <div class="irow"><span class="k">修改</span><span class="v mono">${DATE_FULL[o.date]}</span></div>
      </div>
      <div class="info-sec"><div class="info-sec-t">${o.kind === 'video' ? '媒体' : '相机'}</div>${camRows}</div>
      <div class="info-tags">
        <span class="itag">${o.ext}</span>${o.fav ? '<span class="itag">★ 收藏</span>' : ''}
        <span class="itag">挪威</span><span class="itag">${o.kind === 'raw' ? '未处理' : 'sRGB'}</span>
      </div>
      <div class="info-actions"><button class="ibtn primary"><svg class="i"><use href="#i-fullscreen"></use></svg>打开</button><button class="ibtn"><svg class="i"><use href="#i-adjust"></use></svg>编辑</button></div>`;
  }

  /* ---------- 选择 / 状态栏 ---------- */
  function applySel() {
    $$('#gridWrap .cell').forEach(c => c.classList.toggle('sel', selected.has(c.dataset.id)));
    updateStatus();
    renderInfo();
  }
  function updateStatus() {
    const imgs = [...selected].map(id => ALL_IMG.find(o => o.id === id)).filter(Boolean);
    const folders = [...selected].filter(id => FOLDERS.some(f => f.id === id));
    let txt;
    if (selected.size === 0) txt = '未选择';
    else if (selected.size === 1 && imgs[0]) {
      const o = imgs[0];
      txt = `已选 ${o.name}.${o.ext.toLowerCase()}`;
    } else {
      const totMB = imgs.reduce((s, o) => s + o.mb, 0);
      txt = `已选 ${selected.size} 项${totMB ? ` · ${totMB < 1024 ? totMB.toFixed(1) + ' MB' : (totMB / 1024).toFixed(2) + ' GB'}` : ''}`;
    }
    $('#sbSel').innerHTML = `<span class="sb-selinfo">${txt}</span>`;
  }

  /* ---------- 搜索 ---------- */
  function applySearch() {
    const q = ($('#bbSearch').value || '').trim().toLowerCase();
    $$('#gridWrap .cell').forEach(c => {
      const id = (c.dataset.id || '').toLowerCase();
      c.style.display = (!q || id.includes(q)) ? '' : 'none';
    });
    // 隐藏空分组标题
    $$('#gridWrap .group-t').forEach(g => {
      let n = g.nextElementSibling, any = false;
      while (n && !n.classList.contains('group-t') && !n.classList.contains('det-head')) {
        if (n.classList.contains('grid')) { any = [...n.children].some(c => c.style.display !== 'none'); }
        else if (n.classList.contains('cell')) { if (n.style.display !== 'none') any = true; }
        n = n.nextElementSibling;
      }
      g.style.display = any ? '' : 'none';
    });
  }

  /* ---------- 事件 ---------- */
  $('#gridWrap').addEventListener('click', (e) => {
    const pick = e.target.closest('.pick');
    const cell = e.target.closest('.cell');
    if (!cell) return;
    const id = cell.dataset.id;
    if (pick) { if (selected.has(id)) selected.delete(id); else selected.add(id); focusId = id; }
    else { selected = new Set([id]); focusId = id; }
    applySel();
  });
  $('#bbSearch').addEventListener('input', applySearch);

  /* 视图切换（路径栏 seg 与演示面板 seg 联动） */
  function setView(v) {
    app.dataset.view = v;
    $$('#viewSeg button').forEach(b => b.classList.toggle('on', b.dataset.viewVal === v));
    $$('#segView button').forEach(b => b.classList.toggle('on', b.dataset.viewVal === v));
    render(); applySel();
  }
  $$('#viewSeg button, #segView button').forEach(b => b.addEventListener('click', () => setView(b.dataset.viewVal)));

  function setGroup(g) {
    app.dataset.group = g;
    $$('#segGroup button').forEach(b => b.classList.toggle('on', b.dataset.groupVal === g));
    $('#sortSel').firstChild.textContent = '排序:' + (g === 'date' ? '日期' : '名称');
    render(); applySel();
  }
  $$('#segGroup button').forEach(b => b.addEventListener('click', () => setGroup(b.dataset.groupVal)));

  /* 缩略图尺寸 */
  $('#sizeRange').addEventListener('input', (e) => { $('#gridWrap').style.setProperty('--cell', e.target.value + 'px'); });

  /* 信息面板开关 */
  $('[data-toggle="info"]').addEventListener('click', function () {
    this.classList.toggle('on');
    app.dataset.info = this.classList.contains('on') ? 'on' : 'off';
  });

  /* 主题 */
  function setTheme(t) {
    document.documentElement.setAttribute('data-theme', t);
    $$('#segTheme button').forEach(b => b.classList.toggle('on', b.dataset.themeVal === t));
  }
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => setTheme(b.dataset.themeVal)));
  $('#btn-theme').addEventListener('click', () => {
    const t = document.documentElement.getAttribute('data-theme') === 'dark' ? 'light' : 'dark';
    setTheme(t);
  });

  /* 演示面板折叠 */
  $('#demoCollapse').addEventListener('click', () => {
    const d = $('#demo'); const collapsed = d.classList.toggle('collapsed');
    $('.d-body', d).style.display = collapsed ? 'none' : 'flex';
    $('#demoCollapse').querySelector('.i').style.transform = collapsed ? 'rotate(180deg)' : '';
  });

  /* ---------- init ---------- */
  renderCrumb();
  renderTree();
  render();
  applySel();
})();
