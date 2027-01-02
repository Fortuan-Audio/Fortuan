/* What moves or asks after the page is there: which system the visitor has, and which version is newest right now. */
'use strict';
function fortuanSystem(ua, touch) {
  if (/Android|iPhone|iPad|iPod/.test(ua) || (/Mac/.test(ua) && touch > 1)) return '';  // an iPad says it is a Mac
  return /Windows/.test(ua) ? 'win' : /Mac/.test(ua) ? 'mac' : /Linux|X11|CrOS/.test(ua) ? 'linux' : '';
}
function fortuanMark(sys) {
  document.documentElement.classList.add('js'); document.body.classList.toggle('nosys', !sys);
  document.querySelectorAll('[data-sys],[data-sys-box]').forEach(e => e.classList.toggle('me', (e.dataset.sys || e.dataset.sysBox) === sys));
  document.querySelectorAll('[data-line]').forEach(e => e.classList.toggle('me', !!sys && e.dataset.line.split(' ').includes(sys)));
  document.querySelectorAll('.feat').forEach((e, i) => e.classList.toggle('alt', i % 2 == 1));
}
// Copy beside a line for the terminal. Where the browser refuses, the line is selected, ready for the keys
document.addEventListener('click', async e => {
  const b = e.target.closest && e.target.closest('[data-copy]'); if (!b) return;
  const code = b.closest('.line').querySelector('code'), said = b.querySelector('span'); let done = true;
  try { await navigator.clipboard.writeText(code.textContent); } catch { done = false; const r = document.createRange(); r.selectNodeContents(code); const s = getSelection(); s.removeAllRanges(); s.addRange(r); }
  said.textContent = done ? 'Copied' : 'Selected'; clearTimeout(b.t); b.t = setTimeout(() => { said.textContent = 'Copy'; }, 2000);
});
