/* ============================================================
   JanusPic · 标注 / 圈注 — 交互
   工具切换 · 颜色/粗细/不透明度/填充联动选中标注 · 图层列表与画布选中同步。
   依赖 plugins.js 暴露的 window.JP。
   ============================================================ */
(function () {
  const { $, $$, toast, wireTheme, initSliders, wireFooter } = window.JP;
  wireTheme();

  const layer = $('#anLayer');

  /* ---------- 图层数据(前→后) ---------- */
  const LAYERS = [
    { id: 'callout', name: '气泡标注', sub: '桅杆高光溢出', ic: 'i-callout', c: '#2ea8d8' },
    { id: 'text', name: '文字', sub: '日出方位 · +0.7EV', ic: 'i-type', c: '#ffffff' },
    { id: 'num2', name: '步骤序号 ②', sub: '过曝复核', ic: 'i-number', c: '#e8483c' },
    { id: 'num1', name: '步骤序号 ①', sub: '主体定位', ic: 'i-number', c: '#e8483c' },
    { id: 'arrow', name: '箭头', sub: '指向太阳', ic: 'i-arrow-ur', c: '#e8483c' },
    { id: 'ellipse', name: '椭圆圈选', sub: '太阳高光', ic: 'i-circle', c: '#f2a93b' },
    { id: 'hl', name: '高亮', sub: '天际线', ic: 'i-highlight', c: '#f2c34a' },
    { id: 'blur', name: '遮挡 / 模糊', sub: '隐私区域', ic: 'i-mosaic', c: '#8a93a6' },
  ];
  let sel = 'callout';

  const lyrList = $('#lyrList');
  function renderLayers() {
    lyrList.innerHTML = '';
    LAYERS.forEach(L => {
      const node = layer.querySelector(`[data-anno="${L.id}"]`);
      const hidden = node && node.dataset.hidden === '1';
      const row = document.createElement('div');
      row.className = 'lyr' + (L.id === sel ? ' sel' : '') + (hidden ? ' hidden' : '');
      row.innerHTML =
        `<span class="lyr-dot" style="background:${L.c}"></span>
         <div class="lyr-ic"><svg class="i"><use href="#${L.ic}"></use></svg></div>
         <div class="lyr-meta"><div class="lyr-name">${L.name}</div><div class="lyr-sub">${L.sub}</div></div>
         <button class="lyr-eye" data-eye title="显示 / 隐藏"><svg class="i"><use href="#${hidden ? 'i-eye-off' : 'i-redeye'}"></use></svg></button>`;
      row.addEventListener('click', e => { if (e.target.closest('[data-eye]')) return; selectAnno(L.id); });
      row.querySelector('[data-eye]').addEventListener('click', e => { e.stopPropagation(); toggleHidden(L.id); });
      lyrList.appendChild(row);
    });
    $('#lyrCount').textContent = LAYERS.length;
  }

  function annoNode(id) { return layer.querySelector(`[data-anno="${id}"]`); }

  function selectAnno(id) {
    sel = id;
    // 画布选中态(HTML 标注用 .sel 描边;svg 标注通过描边变化提示)
    $$('.anno', layer).forEach(n => n.classList.toggle('sel', n.dataset.anno === id));
    $$('.an-svg [data-anno]', layer).forEach(n => {
      const isSel = n.dataset.anno === id;
      n.setAttribute('stroke-width', isSel ? (n.dataset.anno === 'lead' ? 3 : 4) : (n.dataset.anno === 'lead' ? 2 : 3));
    });
    // 同步右侧颜色与样式
    const L = LAYERS.find(x => x.id === id);
    if (L) {
      $$('.an-sw').forEach(s => s.classList.toggle('on', s.dataset.c.toLowerCase() === L.c.toLowerCase()));
    }
    renderLayers();
    // 切换到选择工具
    setTool('select', true);
  }

  function toggleHidden(id) {
    const node = annoNode(id);
    if (!node) return;
    const hidden = node.dataset.hidden === '1';
    node.dataset.hidden = hidden ? '0' : '1';
    node.style.display = hidden ? '' : 'none';
    renderLayers();
    toast(hidden ? '已显示图层' : '已隐藏图层', hidden ? 'i-redeye' : 'i-eye-off');
  }

  /* ---------- 工具 ---------- */
  const TOOL_NAME = {
    select: '选择 / 移动', arrow: '箭头', line: '直线', rect: '矩形', ellipse: '椭圆',
    pen: '画笔', hl: '高亮', text: '文字', callout: '气泡标注', num: '步骤序号', blur: '遮挡 / 模糊',
  };
  const TOOL_HINT = {
    select: '拖动标注移动位置 · 拖角缩放 · <b>Del</b> 删除',
    text: '在图上单击放置文字 · <b>双击</b>可编辑',
    callout: '单击放置气泡 · 拖动尾巴指向目标',
    num: '依次单击放置 · 序号 <b>自动递增</b>',
    blur: '拖出矩形遮挡隐私区域',
  };
  let tool = 'arrow';
  function setTool(t, silent) {
    tool = t;
    $$('.an-tool').forEach(b => b.classList.toggle('on', b.dataset.t === t));
    const hint = $('.an-hint');
    const extra = TOOL_HINT[t] || '在图上拖动绘制';
    hint.innerHTML = `<svg class="i"><use href="#i-annotate"></use></svg><span class="ht">已选 <b>${TOOL_NAME[t]}</b> 工具 · ${extra}</span>`;
    if (!silent && !TOOL_HINT[t]) { /* 普通工具静默 */ }
  }
  $('#anTools').addEventListener('click', e => {
    const b = e.target.closest('.an-tool'); if (!b) return;
    setTool(b.dataset.t);
    if (b.dataset.t !== 'select') { $$('.anno.sel', layer).forEach(n => n.classList.remove('sel')); }
  });

  /* ---------- 颜色 ---------- */
  $('#swRow').addEventListener('click', e => {
    const s = e.target.closest('.an-sw'); if (!s) return;
    $$('.an-sw').forEach(x => x.classList.toggle('on', x === s));
    const c = s.dataset.c;
    const node = annoNode(sel);
    if (node) {
      if (node.tagName.toLowerCase() === 'div') node.style.setProperty('--ac', c);
      else { node.setAttribute('stroke', c); const mk = $('#ah path'); if (mk) mk.setAttribute('fill', c); }
      const L = LAYERS.find(x => x.id === sel); if (L) { L.c = c; renderLayers(); }
    }
  });

  /* ---------- 样式滑块 ---------- */
  function onSlide(slEl) {
    const key = slEl.dataset.key;
    const v = +$('input', slEl).value;
    const node = annoNode(sel);
    if (!node) return;
    if (key === 'weight') {
      if (node.tagName.toLowerCase() === 'div') node.style.setProperty('--aw', v + 'px');
      else node.setAttribute('stroke-width', v);
    } else if (key === 'opacity') {
      node.style.opacity = v / 100;
    } else if (key === 'fsize' && sel === 'text') {
      node.style.fontSize = v + 'px';
    }
  }

  /* ---------- 填充 / 端点 seg ---------- */
  $('#fillSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    $$('#fillSeg button').forEach(x => x.classList.toggle('on', x === b));
    const node = annoNode(sel);
    if (node && node.classList.contains('anno-rect')) node.classList.toggle('fill', b.dataset.v !== 'none');
  });
  $('#capSeg').addEventListener('click', e => {
    const b = e.target.closest('button'); if (!b) return;
    $$('#capSeg button').forEach(x => x.classList.toggle('on', x === b));
    const arrow = annoNode('arrow');
    if (arrow) {
      arrow.setAttribute('marker-end', b.dataset.v === 'none' ? '' : 'url(#ah)');
      arrow.setAttribute('marker-start', b.dataset.v === 'both' ? 'url(#ah)' : '');
    }
  });
  $('#bgChk').addEventListener('click', () => $('#bgChk').classList.toggle('off'));

  /* ---------- 底栏 ---------- */
  wireFooter({
    onApply: () => toast('已应用 · 标注合并到显示图(可撤销)', 'i-check'),
    onExport: () => toast('导出带标注副本…', 'i-download'),
    onCancel: () => toast('已取消'),
  });
  $('#styReset')?.addEventListener('click', () => toast('样式已重置', 'i-rotate-ccw'));
  $('#btnClearAll')?.addEventListener('click', () => {
    $$('.anno', layer).forEach(n => n.style.display = 'none');
    $$('.an-svg [data-anno]', layer).forEach(n => n.style.display = 'none');
    LAYERS.length = 0; renderLayers();
    toast('已清除全部标注', 'i-trash');
  });

  /* ---------- init ---------- */
  renderLayers();
  initSliders(document, onSlide);
  setTool('arrow', true);
  selectAnno('callout');
})();
