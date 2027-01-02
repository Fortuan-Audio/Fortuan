/* What moves or asks after the page is there: which system the visitor has, and which version is newest right now. */
'use strict';
function fortuanSystem(ua, touch) {
  if (/Android|iPhone|iPad|iPod/.test(ua) || (/Mac/.test(ua) && touch > 1)) return '';  // an iPad says it is a Mac
  return /Windows/.test(ua) ? 'win' : /Mac/.test(ua) ? 'mac' : /Linux|X11|CrOS/.test(ua) ? 'linux' : '';
}
function fortuanMark(sys) {
  document.documentElement.classList.add('js'); document.body.classList.toggle('nosys', !sys);
  document.querySelectorAll('[data-sys],[data-sys-box]').forEach(e => e.classList.toggle('me', (e.dataset.sys || e.dataset.sysBox) === sys));
  document.querySelectorAll('.feat').forEach((e, i) => e.classList.toggle('alt', i % 2 == 1));
}
