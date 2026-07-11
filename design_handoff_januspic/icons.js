/* ============================================================
   JanusPic · Icon system
   24px 网格 · 2px 中粗描边 · round cap/join · currentColor
   用法: <svg class="i"><use href="#i-open"></use></svg>
   ============================================================ */
(function () {
  const SPRITE = `
<svg xmlns="http://www.w3.org/2000/svg" style="display:none" aria-hidden="true">
<defs></defs>

<symbol id="i-open" viewBox="0 0 24 24"><path d="M3 7.5a2 2 0 0 1 2-2h4l2 2h6a2 2 0 0 1 2 2v1H3z"/><path d="M3 10.5h17.2a1.2 1.2 0 0 1 1.16 1.5l-1.4 5.2a2 2 0 0 1-1.93 1.48H5a2 2 0 0 1-2-2z"/></symbol>
<symbol id="i-folder" viewBox="0 0 24 24"><path d="M3 7.5a2 2 0 0 1 2-2h4l2 2h6a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/></symbol>
<symbol id="i-fit" viewBox="0 0 24 24"><rect x="3.5" y="4.5" width="17" height="15" rx="2"/><path d="M8 8.5 5.5 8.5 5.5 11M16 8.5 18.5 8.5 18.5 11M8 15.5 5.5 15.5 5.5 13M16 15.5 18.5 15.5 18.5 13"/></symbol>
<symbol id="i-actual" viewBox="0 0 24 24"><rect x="3.5" y="4.5" width="17" height="15" rx="2"/><path d="M9.2 9.2v5.6M8 9.2h1.2M13 9.2v5.6M16.4 9.2 13.6 14.8M16.4 14.8 13.6 9.2"/></symbol>
<symbol id="i-zoom-in" viewBox="0 0 24 24"><circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2M10.5 8v5M8 10.5h5"/></symbol>
<symbol id="i-zoom-out" viewBox="0 0 24 24"><circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2M8 10.5h5"/></symbol>
<symbol id="i-rotate-cw" viewBox="0 0 24 24"><path d="M19 8.5A8 8 0 1 0 20 13"/><path d="M19.5 4v4.6h-4.6"/></symbol>
<symbol id="i-rotate-ccw" viewBox="0 0 24 24"><path d="M5 8.5A8 8 0 1 1 4 13"/><path d="M4.5 4v4.6h4.6"/></symbol>
<symbol id="i-flip-h" viewBox="0 0 24 24"><path d="M12 3.5v17"/><path d="M9 7 4.5 12 9 17z"/><path d="M15 7l4.5 5L15 17z"/></symbol>
<symbol id="i-flip-v" viewBox="0 0 24 24"><path d="M3.5 12h17"/><path d="M7 9 12 4.5 17 9z"/><path d="M7 15l5 4.5 5-4.5z"/></symbol>
<symbol id="i-prev" viewBox="0 0 24 24"><path d="M14.5 5.5 8 12l6.5 6.5"/></symbol>
<symbol id="i-next" viewBox="0 0 24 24"><path d="M9.5 5.5 16 12l-6.5 6.5"/></symbol>
<symbol id="i-first" viewBox="0 0 24 24"><path d="M16 5.5 9.5 12 16 18.5M7 5.5v13"/></symbol>
<symbol id="i-last" viewBox="0 0 24 24"><path d="M8 5.5 14.5 12 8 18.5M17 5.5v13"/></symbol>
<symbol id="i-fullscreen" viewBox="0 0 24 24"><path d="M4 9V5.5a1.5 1.5 0 0 1 1.5-1.5H9M15 4h3.5A1.5 1.5 0 0 1 20 5.5V9M20 15v3.5a1.5 1.5 0 0 1-1.5 1.5H15M9 20H5.5A1.5 1.5 0 0 1 4 18.5V15"/></symbol>
<symbol id="i-fullscreen-exit" viewBox="0 0 24 24"><path d="M8.5 4v3A1.5 1.5 0 0 1 7 8.5H4M16 8.5h-3A1.5 1.5 0 0 1 11.5 7V4M11.5 20v-3a1.5 1.5 0 0 1 1.5-1.5h3M4 15.5h3A1.5 1.5 0 0 1 8.5 17v3"/></symbol>
<symbol id="i-info" viewBox="0 0 24 24"><circle cx="12" cy="12" r="8.2"/><path d="M12 11v5.2"/><circle cx="12" cy="7.9" r="0.4"/></symbol>
<symbol id="i-pick" viewBox="0 0 24 24"><path d="M19.5 4.5a2.1 2.1 0 0 0-3 0l-1.6 1.6-1-1-1.4 1.4 1 1L5.5 15a2 2 0 0 0-.5.9l-.9 3.3 3.3-.9a2 2 0 0 0 .9-.5l7.5-7.5 1 1 1.4-1.4-1-1 1.3-1.3a2.1 2.1 0 0 0 0-3z"/></symbol>
<symbol id="i-aerial" viewBox="0 0 24 24"><rect x="3.5" y="5.5" width="17" height="13" rx="1.5"/><rect x="6.5" y="8" width="7" height="5.5" rx="1"/></symbol>
<symbol id="i-magnifier" viewBox="0 0 24 24"><circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2"/></symbol>
<symbol id="i-search" viewBox="0 0 24 24"><circle cx="10.5" cy="10.5" r="6"/><path d="M20 20l-5.2-5.2"/></symbol>
<symbol id="i-thumbnails" viewBox="0 0 24 24"><rect x="3.5" y="14" width="5" height="5" rx="1"/><rect x="9.5" y="14" width="5" height="5" rx="1"/><rect x="15.5" y="14" width="5" height="5" rx="1"/><path d="M4 9.5h16"/><path d="M6 6h12"/></symbol>
<symbol id="i-settings" viewBox="0 0 24 24"><circle cx="12" cy="12" r="2.8"/><path d="M12 3v2.4M12 18.6V21M4.2 7.5l2 1.2M17.8 15.3l2 1.2M19.8 7.5l-2 1.2M6.2 15.3l-2 1.2"/></symbol>
<symbol id="i-plugins" viewBox="0 0 24 24"><path d="M9 4.5h2.2a1.3 1.3 0 0 1 1.3 1.6 1.4 1.4 0 0 0 2.7 0 1.3 1.3 0 0 1 1.3-1.6H18.5a1 1 0 0 1 1 1V9a1.3 1.3 0 0 0 1.6 1.3 1.4 1.4 0 0 1 0 2.7A1.3 1.3 0 0 0 19.5 15v3.5a1 1 0 0 1-1 1H15a1.3 1.3 0 0 0-1.3 1.6 1.4 1.4 0 0 1-2.7 0A1.3 1.3 0 0 0 9.7 19.5H5.5a1 1 0 0 1-1-1V15"/></symbol>
<symbol id="i-favorite" viewBox="0 0 24 24"><path d="M12 4.5l2.3 4.7 5.2.76-3.75 3.66.9 5.18L12 16.3l-4.65 2.5.9-5.18L4.5 9.96l5.2-.76z"/></symbol>
<symbol id="i-favorite-on" viewBox="0 0 24 24"><path d="M12 4.5l2.3 4.7 5.2.76-3.75 3.66.9 5.18L12 16.3l-4.65 2.5.9-5.18L4.5 9.96l5.2-.76z" fill="currentColor" stroke="none"/></symbol>
<symbol id="i-sort" viewBox="0 0 24 24"><path d="M5 7h11M5 12h7M5 17h4M17 8.5v9M17 17.5l2.4-2.4M17 17.5l-2.4-2.4"/></symbol>
<symbol id="i-crop" viewBox="0 0 24 24"><path d="M7 2.5v14.5a1 1 0 0 0 1 1h14.5M2.5 7H17a1 1 0 0 1 1 1v13.5"/></symbol>
<symbol id="i-adjust" viewBox="0 0 24 24"><path d="M5 8h7M16 8h3M5 16h3M12 16h7"/><circle cx="14" cy="8" r="2"/><circle cx="10" cy="16" r="2"/></symbol>
<symbol id="i-filter" viewBox="0 0 24 24"><circle cx="9.2" cy="10" r="4.4"/><circle cx="14.8" cy="10" r="4.4"/><circle cx="12" cy="14.2" r="4.4"/></symbol>
<symbol id="i-watermark" viewBox="0 0 24 24"><rect x="3.5" y="5.5" width="17" height="13" rx="2"/><path d="M7.5 15.5l1.7-6 1.8 4 1.8-4 1.7 6"/></symbol>
<symbol id="i-border" viewBox="0 0 24 24"><rect x="3.5" y="3.5" width="17" height="17" rx="1.5"/><rect x="7.5" y="7.5" width="9" height="9" rx="1"/></symbol>
<symbol id="i-mosaic" viewBox="0 0 24 24"><rect x="4" y="4" width="6.5" height="6.5" rx="0.8"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="0.8"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="0.8"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="0.8"/></symbol>
<symbol id="i-annotate" viewBox="0 0 24 24"><path d="M16.5 4.5l3 3-10 10-3.8.8.8-3.8z"/><path d="M14.5 6.5l3 3"/></symbol>
<symbol id="i-enhance" viewBox="0 0 24 24"><circle cx="12" cy="12" r="8"/><path d="M12 4a8 8 0 0 1 0 16z" fill="currentColor" stroke="none"/></symbol>
<symbol id="i-redeye" viewBox="0 0 24 24"><path d="M3 12s3.5-6 9-6 9 6 9 6-3.5 6-9 6-9-6-9-6z"/><circle cx="12" cy="12" r="2.6"/></symbol>
<symbol id="i-histogram" viewBox="0 0 24 24"><path d="M4 19v-5M8 19v-9M12 19V6M16 19v-7M20 19v-4"/></symbol>
<symbol id="i-sun" viewBox="0 0 24 24"><circle cx="12" cy="12" r="4"/><path d="M12 2.5v2.4M12 19.1v2.4M4.6 4.6l1.7 1.7M17.7 17.7l1.7 1.7M2.5 12h2.4M19.1 12h2.4M4.6 19.4l1.7-1.7M17.7 6.3l1.7-1.7"/></symbol>
<symbol id="i-moon" viewBox="0 0 24 24"><path d="M19.5 14.3A7.8 7.8 0 0 1 9.7 4.5a7.8 7.8 0 1 0 9.8 9.8z"/></symbol>
<symbol id="i-menu" viewBox="0 0 24 24"><path d="M4 7h16M4 12h16M4 17h16"/></symbol>
<symbol id="i-chevron-down" viewBox="0 0 24 24"><path d="M6 9.5l6 6 6-6"/></symbol>
<symbol id="i-close" viewBox="0 0 24 24"><path d="M6 6l12 12M18 6 6 18"/></symbol>
<symbol id="i-win-min" viewBox="0 0 24 24"><path d="M5 12h14"/></symbol>
<symbol id="i-win-max" viewBox="0 0 24 24"><rect x="5.5" y="5.5" width="13" height="13" rx="1"/></symbol>
<symbol id="i-win-close" viewBox="0 0 24 24"><path d="M6 6l12 12M18 6 6 18"/></symbol>
<symbol id="i-check" viewBox="0 0 24 24"><path d="M5 12.5l4.5 4.5L19 7"/></symbol>
<symbol id="i-grid" viewBox="0 0 24 24"><rect x="4" y="4" width="7" height="7" rx="1"/><rect x="13" y="4" width="7" height="7" rx="1"/><rect x="4" y="13" width="7" height="7" rx="1"/><rect x="13" y="13" width="7" height="7" rx="1"/></symbol>
<symbol id="i-resize" viewBox="0 0 24 24"><rect x="3.5" y="3.5" width="17" height="17" rx="2"/><path d="M14 8h2v2M16 8l-3 3M10 16H8v-2M8 16l3-3"/></symbol>
<symbol id="i-image" viewBox="0 0 24 24"><rect x="3.5" y="4.5" width="17" height="15" rx="2"/><circle cx="8.6" cy="9.4" r="1.6"/><path d="M4 16.5l4.5-4 3 2.4 3-2.6 5 4.4"/></symbol>
<symbol id="i-image-off" viewBox="0 0 24 24"><rect x="3.5" y="4.5" width="17" height="15" rx="2"/><circle cx="8.6" cy="9.4" r="1.4"/><path d="M4.5 16l4-3.6 2.4 1.9"/><path d="M14.5 13l1.5-1.3 3.5 3.1"/><path d="M5 5l14 14"/></symbol>
<symbol id="i-alert" viewBox="0 0 24 24"><path d="M12 4.2 21 19.6H3z"/><path d="M12 10v4.4"/><circle cx="12" cy="17.2" r="0.4"/></symbol>
<symbol id="i-inbox" viewBox="0 0 24 24"><path d="M4 13.5h4l1.5 2.5h5l1.5-2.5h4"/><path d="M4 13.5 6 6.4A1.5 1.5 0 0 1 7.45 5.3h9.1A1.5 1.5 0 0 1 18 6.4l2 7.1V18a1.5 1.5 0 0 1-1.5 1.5h-13A1.5 1.5 0 0 1 4 18z"/></symbol>
<symbol id="i-clock" viewBox="0 0 24 24"><circle cx="12" cy="12" r="8.2"/><path d="M12 7.4v5l3.2 1.9"/></symbol>
<symbol id="i-download" viewBox="0 0 24 24"><path d="M12 4v10M8 10.5l4 4 4-4"/><path d="M5 19h14"/></symbol>
<symbol id="i-upload" viewBox="0 0 24 24"><path d="M12 16V6M8 9.5l4-4 4 4"/><path d="M5 19h14"/></symbol>
<symbol id="i-lock" viewBox="0 0 24 24"><rect x="5" y="10.5" width="14" height="9.5" rx="2"/><path d="M8 10.5V8a4 4 0 0 1 8 0v2.5"/></symbol>
<symbol id="i-unlock" viewBox="0 0 24 24"><rect x="5" y="10.5" width="14" height="9.5" rx="2"/><path d="M8 10.5V8a4 4 0 0 1 7.5-2"/></symbol>
<symbol id="i-link" viewBox="0 0 24 24"><path d="M10 14a3.5 3.5 0 0 0 5 0l2.5-2.5a3.5 3.5 0 0 0-5-5L11 8"/><path d="M14 10a3.5 3.5 0 0 0-5 0l-2.5 2.5a3.5 3.5 0 0 0 5 5L13 16"/></symbol>
<symbol id="i-tile" viewBox="0 0 24 24"><rect x="4" y="4" width="6.5" height="6.5" rx="1"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="1"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="1"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1"/></symbol>
<symbol id="i-type" viewBox="0 0 24 24"><path d="M5 6.5h14M12 6.5V19M9 19h6"/></symbol>
<symbol id="i-play" viewBox="0 0 24 24"><path d="M7.5 5.2 18.5 12 7.5 18.8z" fill="currentColor" stroke="currentColor" stroke-width="1.5"/></symbol>
<symbol id="i-pause" viewBox="0 0 24 24"><path d="M9 5.5v13M15 5.5v13"/></symbol>
<symbol id="i-shuffle" viewBox="0 0 24 24"><path d="M3.5 7.5h3.6c1.4 0 2.4.7 3.3 1.9M3.5 16.5h3.6c1.7 0 2.7-1 3.7-2.4l2.8-4c1-1.4 2-2.6 3.7-2.6h3.2M17 4.6l3.5 2.9L17 10.4M17 13.6l3.5 2.9L17 19.4"/></symbol>
<symbol id="i-plus" viewBox="0 0 24 24"><path d="M12 5v14M5 12h14"/></symbol>
<symbol id="i-minus" viewBox="0 0 24 24"><path d="M5 12h14"/></symbol>
<symbol id="i-trash" viewBox="0 0 24 24"><path d="M4.5 7h15M9 7V5.4A1.4 1.4 0 0 1 10.4 4h3.2A1.4 1.4 0 0 1 15 5.4V7M6.5 7l.9 11.2A1.6 1.6 0 0 0 9 19.7h6a1.6 1.6 0 0 0 1.6-1.5L17.5 7M10 11v5M14 11v5"/></symbol>
<symbol id="i-grip" viewBox="0 0 24 24"><circle cx="9" cy="6" r="1.1" fill="currentColor" stroke="none"/><circle cx="15" cy="6" r="1.1" fill="currentColor" stroke="none"/><circle cx="9" cy="12" r="1.1" fill="currentColor" stroke="none"/><circle cx="15" cy="12" r="1.1" fill="currentColor" stroke="none"/><circle cx="9" cy="18" r="1.1" fill="currentColor" stroke="none"/><circle cx="15" cy="18" r="1.1" fill="currentColor" stroke="none"/></symbol>
<symbol id="i-folder-out" viewBox="0 0 24 24"><path d="M3 7.5a2 2 0 0 1 2-2h4l2 2h6a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/><path d="M12 15.5V9.5M9.5 12 12 9.5l2.5 2.5"/></symbol>
<symbol id="i-cursor" viewBox="0 0 24 24"><path d="M6 4l13 5.4-5.4 1.9-1.9 5.4z"/><path d="M12.6 12.6 17 17"/></symbol>
<symbol id="i-arrow-ur" viewBox="0 0 24 24"><path d="M6 18 18 6"/><path d="M9 6h9v9"/></symbol>
<symbol id="i-line" viewBox="0 0 24 24"><path d="M5 19 19 5"/></symbol>
<symbol id="i-square" viewBox="0 0 24 24"><rect x="4.5" y="4.5" width="15" height="15" rx="1.5"/></symbol>
<symbol id="i-circle" viewBox="0 0 24 24"><circle cx="12" cy="12" r="7.6"/></symbol>
<symbol id="i-callout" viewBox="0 0 24 24"><path d="M4.5 5.5h15a1 1 0 0 1 1 1v8a1 1 0 0 1-1 1H10l-4 3v-3H4.5a1 1 0 0 1-1-1v-8a1 1 0 0 1 1-1z"/></symbol>
<symbol id="i-highlight" viewBox="0 0 24 24"><path d="M4 20h6"/><path d="M8.5 16.5 16 9l-3-3-7.5 7.5-.5 3.5z"/><path d="M13.5 5.5 18 10"/></symbol>
<symbol id="i-number" viewBox="0 0 24 24"><circle cx="12" cy="12" r="8.4"/><path d="M10.6 9.6 12.4 8.5V16"/></symbol>
<symbol id="i-eye-off" viewBox="0 0 24 24"><path d="M4 4l16 16"/><path d="M9.9 5.3A8.6 8.6 0 0 1 12 5c5.5 0 9 6.6 9 6.6a14.5 14.5 0 0 1-2.7 3.2M6.3 7.7A14.5 14.5 0 0 0 3 11.6s3.5 6.6 9 6.6a8.6 8.6 0 0 0 3.3-.65"/></symbol>
<symbol id="i-print" viewBox="0 0 24 24"><path d="M6.5 9V4.5h11V9"/><path d="M6.5 17.5H5a1.5 1.5 0 0 1-1.5-1.5v-4.5a2 2 0 0 1 2-2h13a2 2 0 0 1 2 2V16a1.5 1.5 0 0 1-1.5 1.5h-1.5"/><rect x="6.5" y="14" width="11" height="5.5" rx="1"/><path d="M16.5 11.5h.01"/></symbol>
<symbol id="i-page" viewBox="0 0 24 24"><path d="M6 3.5h7l5 5V20a.5.5 0 0 1-.5.5h-11A.5.5 0 0 1 6 20V4a.5.5 0 0 1 .5-.5z"/><path d="M13 3.5V8.5h5"/></symbol>
<symbol id="i-layout-grid" viewBox="0 0 24 24"><rect x="4" y="4" width="16" height="16" rx="1.5"/><path d="M12 4v16M4 12h16"/></symbol>
<symbol id="i-droplet" viewBox="0 0 24 24"><path d="M12 4s6 6.3 6 10.3a6 6 0 0 1-12 0C6 10.3 12 4 12 4z"/></symbol>
<symbol id="i-margins" viewBox="0 0 24 24"><rect x="3.5" y="3.5" width="17" height="17" rx="1.5"/><rect x="7.5" y="7.5" width="9" height="9" rx="1" stroke-dasharray="2.4 2.4"/></symbol>
<symbol id="i-stack" viewBox="0 0 24 24"><path d="M12 3.5 21 8l-9 4.5L3 8z"/><path d="M3 12l9 4.5L21 12M3 16l9 4.5L21 16"/></symbol>

</svg>`;

  function inject() {
    if (document.getElementById('janus-icon-sprite')) return;
    const host = document.createElement('div');
    host.id = 'janus-icon-sprite';
    host.style.cssText = 'position:absolute;width:0;height:0;overflow:hidden';
    host.innerHTML = SPRITE;
    // Bake presentation attributes onto each symbol so fill/stroke survive
    // <use> cloning in DOM-rerender capture + PPTX export (CSS doesn't always cross the use boundary there).
    host.querySelectorAll('symbol').forEach(sym => {
      sym.setAttribute('fill', 'none');
      sym.setAttribute('stroke', 'currentColor');
      sym.setAttribute('stroke-width', '2');
      sym.setAttribute('stroke-linecap', 'round');
      sym.setAttribute('stroke-linejoin', 'round');
    });
    document.body.insertBefore(host, document.body.firstChild);
  }
  if (document.body) inject();
  else document.addEventListener('DOMContentLoaded', inject);
})();
