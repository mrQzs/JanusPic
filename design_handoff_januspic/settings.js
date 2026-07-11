/* ============================================================
   JanusPic · 设置 / 偏好 — 交互
   ============================================================ */
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  /* ---------- 文件关联数据 ---------- */
  // [名称, 扩展名, 默认开, 常用]
  const FMT = [
    ['JPEG', '.jpg .jpeg .jfif', 1, 1],
    ['PNG', '.png', 1, 1],
    ['WebP', '.webp', 1, 1],
    ['GIF', '.gif', 1, 1],
    ['BMP', '.bmp .dib', 1, 1],
    ['HEIC', '.heic .heif', 1, 1],
    ['TIFF', '.tif .tiff', 1, 0],
    ['AVIF', '.avif', 1, 0],
    ['SVG', '.svg', 1, 0],
    ['RAW · Sony', '.arw', 0, 0],
    ['RAW · Canon', '.cr3 .cr2', 0, 0],
    ['RAW · Nikon', '.nef .nrw', 0, 0],
    ['PSD', '.psd .psb', 0, 0],
    ['ICO', '.ico .cur', 0, 0],
  ];
  function renderAssoc() {
    $('#assocGrid').innerHTML = FMT.map(([n, x, on], i) =>
      `<div class="fmt ${on ? 'on' : ''}" data-fmt="${i}">
        <div class="box"><svg class="i"><use href="#i-check"></use></svg></div>
        <div class="ftxt"><div class="fn">${n}</div><div class="fx">${x}</div></div>
      </div>`).join('');
    updateAssocCount();
  }
  function updateAssocCount() {
    const on = $$('.fmt.on').length;
    $('#assocCount').textContent = `已选 ${on} / ${FMT.length}`;
    $('#assocBadge').textContent = on;
  }

  /* ---------- 快捷键数据 ---------- */
  // 每条: [命令, 说明, [按键 token...], 冲突说明?]
  const KEYS = {
    '文件': [
      ['打开…', '打开图片或文件夹', ['Ctrl', 'O']],
      ['保存到原文件', '覆盖当前文件', ['Ctrl', 'S']],
      ['另存为…', '导出为新文件', ['Ctrl', 'Shift', 'S']],
      ['在文件夹中显示', '', ['Ctrl', 'Shift', 'R']],
      ['删除到回收站', '', ['Delete']],
      ['打印…', '', ['Ctrl', 'P']],
    ],
    '浏览': [
      ['上一张', '', ['←']],
      ['下一张', '', ['→']],
      ['第一张 / 最后一张', '', ['Home']],
      ['切换收藏', '为当前图片加 / 去星标', ['F']],
      ['幻灯片放映', '', ['F5']],
    ],
    '视图与缩放': [
      ['放大', '', ['Ctrl', '+']],
      ['缩小', '', ['Ctrl', '−']],
      ['适应窗口', '', ['Ctrl', '0']],
      ['实际大小', '1:1 像素', ['Ctrl', '1']],
      ['全屏', '', ['F11']],
      ['切换深 / 浅主题', '', ['Ctrl', 'Shift', 'L']],
    ],
    '编辑': [
      ['撤销', '', ['Ctrl', 'Z']],
      ['重做', '', ['Ctrl', 'Y']],
      ['裁剪 / 旋转', '', ['C']],
      ['调色', '', ['Ctrl', 'U']],
      ['自动增强', '一键白平衡 + 对比', ['Ctrl', 'E']],
      ['向左 / 向右旋转 90°', '', ['Ctrl', '[']],
    ],
    '工具': [
      ['命令面板', '搜索并执行任意命令', ['Ctrl', 'Shift', 'P']],
      ['查找文件名', '', ['Ctrl', 'F']],
      ['取色器', '吸取像素颜色', ['I']],
      ['全屏放大镜', '', ['Z']],
      ['导出当前视图', '', ['Ctrl', 'E'], '与「自动增强」冲突'],
      ['属性 / EXIF', '', ['Alt', 'Enter']],
      ['偏好设置', '', ['Ctrl', ',']],
    ],
  };
  function chips(tokens) {
    return tokens.map((t, i) =>
      (i ? '<span class="kbd plus">+</span>' : '') + `<span class="kbd main">${t}</span>`).join('');
  }
  function renderKeys() {
    let h = '';
    for (const cat in KEYS) {
      h += `<div class="sc-cat">${cat}<span class="ln"></span></div>`;
      h += KEYS[cat].map(([cmd, desc, keys, conflict], i) =>
        `<div class="sc-row ${conflict ? 'conflict' : ''}" data-cat="${cat}" data-i="${i}">
          <div class="sc-cmd"><div class="cn">${cmd}</div>${desc ? `<div class="cd">${desc}</div>` : ''}</div>
          ${conflict ? `<span class="sc-conflict-tag"><svg class="i"><use href="#i-alert"></use></svg>${conflict}</span>` : ''}
          <div class="sc-keys">${chips(keys)}</div>
          <button class="sc-edit" title="重新绑定"><svg class="i i-sm"><use href="#i-annotate"></use></svg></button>
        </div>`).join('');
    }
    $('#keyList').innerHTML = h;
  }

  renderAssoc();
  renderKeys();

  /* ============================================================
     分区切换（左导航 + 右缘演示控制联动）
     ============================================================ */
  function showPanel(key) {
    $$('.panel').forEach(p => p.classList.toggle('show', p.dataset.p === key));
    $$('#prefNav .navitem').forEach(n => n.classList.toggle('on', n.dataset.p === key));
    $$('.demo .pbtn[data-p]').forEach(b => b.classList.toggle('on', b.dataset.p === key));
    $('#prefMain').scrollTop = 0;
  }
  $$('#prefNav .navitem').forEach(b => b.addEventListener('click', () => showPanel(b.dataset.p)));
  $$('.demo .pbtn[data-p]').forEach(b => b.addEventListener('click', () => showPanel(b.dataset.p)));

  /* ---------- 主题 ---------- */
  function setTheme(t) {
    const real = t === 'auto' ? 'light' : t;
    document.documentElement.setAttribute('data-theme', real);
    $$('#segTheme button').forEach(x => x.classList.toggle('on', x.dataset.t === real));
    $$('#themeCards .tcard').forEach(c => c.classList.toggle('on', c.dataset.t === t));
  }
  $$('#segTheme button').forEach(b => b.addEventListener('click', () => setTheme(b.dataset.t)));
  $$('#themeCards .tcard').forEach(c => c.addEventListener('click', () => setTheme(c.dataset.t)));

  /* ---------- 自动保存提示 ---------- */
  let savedTimer = null;
  function flashSaved() {
    const t = $('#savedTag'); if (!t) return;
    t.style.display = 'inline-flex';
    clearTimeout(savedTimer);
    savedTimer = setTimeout(() => { t.style.display = 'none'; }, 1600);
  }

  /* ---------- 滑杆数值显示 ---------- */
  function fmtSlider(inp) {
    const v = +inp.value;
    if (inp.hasAttribute('data-auto0') && v === 0) return '自动';
    if (inp.hasAttribute('data-gb')) return (v / 1024).toFixed(1) + ' GB';
    return v + (inp.dataset.unit || '');
  }
  $$('.sslider input[type=range]').forEach(inp => {
    const out = inp.parentElement.querySelector('.val');
    inp.addEventListener('input', () => { out.textContent = fmtSlider(inp); flashSaved(); });
  });

  /* ============================================================
     全局控件交互
     ============================================================ */
  document.addEventListener('click', (e) => {
    // 开关
    const sw = e.target.closest('[data-sw]');
    if (sw) { sw.classList.toggle('on'); flashSaved(); return; }

    // 分段控件
    const segb = e.target.closest('[data-seg] button');
    if (segb) { $$('button', segb.parentElement).forEach(x => x.classList.remove('on')); segb.classList.add('on'); flashSaved(); return; }

    // 文件关联磁贴
    const fmt = e.target.closest('.fmt');
    if (fmt) { fmt.classList.toggle('on'); updateAssocCount(); flashSaved(); return; }

    // 文件关联批量
    const all = e.target.closest('[data-assoc-all]');
    if (all) { const on = all.dataset.assocAll === '1'; $$('.fmt').forEach(f => f.classList.toggle('on', on)); updateAssocCount(); flashSaved(); return; }
    const com = e.target.closest('[data-assoc-common]');
    if (com) { $$('.fmt').forEach((f, i) => f.classList.toggle('on', !!FMT[i][3])); updateAssocCount(); flashSaved(); return; }

    // 快捷键：进入重新绑定态
    const ed = e.target.closest('.sc-edit') || e.target.closest('.sc-keys');
    if (ed) {
      const row = ed.closest('.sc-row'); if (row) startRebind(row); return;
    }

    // 恢复默认
    if (e.target.closest('#btnRestore')) {
      $$('.fmt').forEach((f, i) => f.classList.toggle('on', !!FMT[i][2]));
      updateAssocCount(); flashSaved(); return;
    }
  });

  /* ---------- 快捷键重新绑定（按键捕获） ---------- */
  let rebinding = null;
  function startRebind(row) {
    cancelRebind();
    rebinding = row;
    row.classList.add('editing');
    const keysWrap = row.querySelector('.sc-keys');
    keysWrap.dataset.prev = keysWrap.innerHTML;
    keysWrap.innerHTML = `<span class="kbd main" style="min-width:120px">按下新的按键…</span>`;
  }
  function cancelRebind() {
    if (!rebinding) return;
    const w = rebinding.querySelector('.sc-keys');
    if (w.dataset.prev) w.innerHTML = w.dataset.prev;
    rebinding.classList.remove('editing');
    rebinding = null;
  }
  const KMAP = { ' ': 'Space', 'ArrowLeft': '←', 'ArrowRight': '→', 'ArrowUp': '↑', 'ArrowDown': '↓',
    'Escape': 'Esc', 'Enter': 'Enter', 'Delete': 'Delete', 'Backspace': 'Backspace', 'Tab': 'Tab' };
  document.addEventListener('keydown', (e) => {
    if (!rebinding) {
      // Ctrl+K 聚焦搜索
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'k') { e.preventDefault(); $('#prefSearch').focus(); }
      return;
    }
    e.preventDefault(); e.stopPropagation();
    if (e.key === 'Escape') { cancelRebind(); return; }
    const mods = [];
    if (e.ctrlKey || e.metaKey) mods.push('Ctrl');
    if (e.altKey) mods.push('Alt');
    if (e.shiftKey) mods.push('Shift');
    const k = e.key;
    if (['Control', 'Alt', 'Shift', 'Meta'].includes(k)) return; // 等待主键
    let main = KMAP[k] || (k.length === 1 ? k.toUpperCase() : k);
    const tokens = [...mods, main];
    const w = rebinding.querySelector('.sc-keys');
    w.innerHTML = chips(tokens);
    delete w.dataset.prev;
    const row = rebinding;
    row.classList.remove('editing');
    // 简单冲突检测：是否与其它行重复
    const combo = tokens.join('+');
    let dup = null;
    $$('.sc-row').forEach(r => {
      if (r === row) return;
      const kk = $$('.sc-keys .kbd.main', r).map(c => c.textContent).join('+');
      if (kk === combo) dup = r.querySelector('.cn').textContent;
    });
    row.classList.toggle('conflict', !!dup);
    let tag = row.querySelector('.sc-conflict-tag');
    if (dup) {
      if (!tag) { tag = document.createElement('span'); tag.className = 'sc-conflict-tag'; row.insertBefore(tag, w); }
      tag.innerHTML = `<svg class="i"><use href="#i-alert"></use></svg>与「${dup}」冲突`;
    } else if (tag) { tag.remove(); }
    rebinding = null;
    flashSaved();
  }, true);

  /* ---------- 快捷键搜索过滤 ---------- */
  $('#keySearch').addEventListener('input', (e) => {
    const q = e.target.value.trim().toLowerCase();
    $$('#keyList .sc-row').forEach(r => {
      const cmd = r.querySelector('.cn').textContent.toLowerCase();
      const keys = $$('.kbd.main', r).map(c => c.textContent).join(' ').toLowerCase();
      r.style.display = (!q || cmd.includes(q) || keys.includes(q)) ? '' : 'none';
    });
    $$('#keyList .sc-cat').forEach(cat => {
      let n = cat.nextElementSibling, any = false;
      while (n && !n.classList.contains('sc-cat')) { if (n.style.display !== 'none') any = true; n = n.nextElementSibling; }
      cat.style.display = any ? '' : 'none';
    });
  });

  /* ---------- 顶部设置搜索（过滤当前面板行） ---------- */
  $('#prefSearch').addEventListener('input', (e) => {
    const q = e.target.value.trim().toLowerCase();
    const panel = $('.panel.show');
    if (!panel) return;
    $$('.srow', panel).forEach(r => {
      const t = r.textContent.toLowerCase();
      r.style.display = (!q || t.includes(q)) ? '' : 'none';
    });
    $$('.sgroup', panel).forEach(g => {
      const rows = $$('.srow', g);
      const anyVisible = rows.length === 0 || rows.some(r => r.style.display !== 'none');
      g.style.display = anyVisible ? '' : 'none';
    });
  });


  /* ============ 打印默认值页(§10 增补) ============ */
  (function () {
    const lock = $('#prtLock');
    if (!lock) return;
    // 四向边距联动锁
    lock.addEventListener('click', () => {
      lock.classList.toggle('on');
      lock.querySelector('use').setAttribute('href', lock.classList.contains('on') ? '#i-lock' : '#i-unlock');
      flashSaved();
    });
    $$('#prtMargins .mrg input').forEach(inp => {
      inp.addEventListener('input', () => {
        if (lock.classList.contains('on')) {
          $$('#prtMargins .mrg input').forEach(o => { if (o !== inp) o.value = inp.value; });
        }
        flashSaved();
      });
      inp.addEventListener('blur', () => {
        let v = parseInt(inp.value, 10); if (isNaN(v)) v = 10;
        inp.value = Math.max(0, Math.min(50, v));
      });
    });
    // 份数 stepper 1-99
    const step = $('#prtCopies'), out = step.querySelector('.v');
    step.addEventListener('click', e => {
      const b = e.target.closest('button'); if (!b) return;
      out.textContent = Math.max(1, Math.min(99, (+out.textContent) + (+b.dataset.d)));
      flashSaved();
    });
    $('#prtPaper').addEventListener('change', flashSaved);
  })();

})();
