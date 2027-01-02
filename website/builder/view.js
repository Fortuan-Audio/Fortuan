/* The real page inside the builder. It gets choices by message and sends back clicks and typed words. Only its own builder may talk to it. */
'use strict';
{ let only = null, edit = false, sys = 'win', last = '';
const send = m => parent.postMessage({ fw: 1, ...m }, '*');
document.documentElement.classList.add('still');
addEventListener('message', e => {
  if (e.source !== parent || e.data?.fw !== 1) return; const m = e.data;
  if (m.S) {
    only = m.only || null; edit = !!m.edit; sys = m.sys || 'win';
    const p = Site.page(m.S, m.D, only), typing = document.activeElement?.closest?.('[data-t]');
    document.body.className = p.cls + (edit ? ' edit' : '') + (only ? ' small' : '');
    if (p.html !== last && !typing) { const y = scrollY; last = p.html; const t = document.createElement('div'); t.id = 'pg'; t.innerHTML = p.html; document.getElementById('pg')?.remove(); document.body.prepend(t); scrollTo(0, y); for (const i of document.images) i.loading = 'eager'; }
    fortuanMark(sys);
    if (only && !m.from) send({ h: document.getElementById('pg').offsetHeight });
  }
  if (m.go) { const t = document.getElementById(m.go); if (t) scrollTo({ top: m.go == 'hero' ? 0 : t.offsetTop - 56, behavior: matchMedia('(prefers-reduced-motion:reduce)').matches ? 'auto' : 'smooth' }); }
});
addEventListener('click', e => {
  const a = e.target.closest('a'); if (a) { e.preventDefault(); const h = a.getAttribute('href'); if (h[0] == '#') document.getElementById(h.slice(1))?.scrollIntoView(); else send({ link: h }); }
  if (!edit) return; const t = e.target.closest('[data-t]'), s = e.target.closest('[data-part]');
  if (t && !t.isContentEditable) { t.contentEditable = 'plaintext-only'; if (t.contentEditable != 'plaintext-only') t.contentEditable = 'true'; t.focus(); }
  if (s) send({ part: s.dataset.part });
}, true);
addEventListener('keydown', e => { const t = document.activeElement?.closest?.('[data-t]'); if (!t) { if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() == 'z') { e.preventDefault(); send({ undo: e.shiftKey ? -1 : 1 }); } return; } if (e.key == 'Enter') { e.preventDefault(); t.blur(); } if (e.key == 'Escape') { t.textContent = Site.TEXT[t.dataset.t]; t.blur(); } });
addEventListener('focusout', e => { const t = e.target.closest?.('[data-t]'); if (!t) return; t.contentEditable = 'false'; last = ''; send({ text: t.dataset.t, to: t.textContent.replace(/\s+/g, ' ').trim() }); });
send({ ready: 1 }); }
