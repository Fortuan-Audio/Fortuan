/* The Website Builder: choices on the sides, the real website in the middle (view.html with ../src/render.cjs).
   Saved on every change: this browser at once, then the page's own database, so a phone and a computer show the same site.
   Documents: site/current {S,at} · versions/v<time> {S,at,name} · answers/<code> {kind,v,note,at} · rounds/r<n> · requests/q<time> {S,at} · live/state (written by Claude) {at,S,url} */
'use strict'; {
const $ = s => document.querySelector(s), esc = Site.esc, { PARTS, CHOICES, COL } = Site, DATA = window.SITE_DATA || {}, ch = Object.fromEntries(CHOICES.map(c => [c.c, c])), part = Object.fromEntries(PARTS.map(p => [p.id, p]));
const svg = d => `<svg viewBox="0 0 24 24" aria-hidden="true"><path d="${d}"/></svg>`, TICK = 'M5 12.500 10 17.500 19.500 7', UP = 'M12 19V5M6 11l6-6 6 6', DOWN = 'M12 5v14M6 13l6 6 6-6', EYE = 'M2.500 12S6 5.500 12 5.500 21.500 12 21.500 12 18 18.500 12 18.500 2.500 12 2.500 12zM12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6z', NOEYE = EYE + 'M4 4l16 16', STAR = '<span class="star">' + svg('m12 3 2.700 5.800 6.300.800-4.600 4.300 1.200 6.300L12 17.100 6.400 20.200l1.200-6.300L3 9.600l6.300-.800z') + 'Claude’s pick</span>';
const LS = 'fortuan-website', copy = x => JSON.parse(JSON.stringify(x));
let store = {}; try { store = JSON.parse(localStorage.getItem(LS) || '{}'); } catch {}
const docs = store.docs || {}, dirty = store.dirty || {}; let base = store.base || 0;
let S = Site.clean(docs['site/current']?.S || DATA.site), sel = 'hero', tab = 'ask', width = 1280, sys = /Mac/.test(navigator.userAgent) ? 'mac' : 'win', past = [], future = [], db = null, loaded = false, R = null, at = 0, note = '', hadDb = false, looked = null;

// ---- saving
const keep = () => { try { localStorage.setItem(LS, JSON.stringify({ docs, dirty, base })); } catch {} };
const put = (p, d) => { docs[p] = d; dirty[p] = 1; keep(); flush(); };
let busy = false, fails = 0;
async function flush() {
  status(); if (busy || !db || !loaded) return; busy = true;
  while (Object.keys(dirty).length) { const p = Object.keys(dirty)[0], d = docs[p]; try { if (d) await db.doc(p).set(copy(d)); else await db.doc(p).delete(); if (p == 'site/current') base = d.at; if (docs[p] === d) delete dirty[p]; fails = 0; keep(); } catch { fails++; break; } }
  busy = false; status(); if (Object.keys(dirty).length) setTimeout(flush, Math.min(60000, 1500 * 2 ** fails));
}
function status() { const n = Object.keys(dirty).length, e = $('#save'); e.className = n || !loaded ? '' : 'ok'; e.innerHTML = !loaded ? (hadDb ? 'Opening…' : 'Kept on this device') : n ? (fails > 2 ? 'Kept on this device, trying again' : 'Saving…') : svg(TICK) + 'Saved'; }
function take(p, d) { const o = docs[p];
  // the site was changed here and somewhere else: what is stored stays, this device's one is kept as a version
  if (p == 'site/current' && dirty[p] && o && d.at !== base && d.at !== o.at) { const t = Date.now(); docs['versions/v' + t] = { S: o.S, at: t, name: 'From this device' }; dirty['versions/v' + t] = 1; docs[p] = d; delete dirty[p]; base = d.at; return true; }
  if (p == 'site/current') base = d.at;
  if (dirty[p] && o && (o.at || 0) >= (d.at || 0)) return false; if (o && o.at === d.at) return false; docs[p] = d; delete dirty[p]; return true; }
async function open() {
  for (let i = 0; !loaded; i++) {
    try { db ??= await Promise.race([window.claude?.use?.('db') ?? null, new Promise((_, n) => setTimeout(() => n(Error('late')), 12000))]); } catch {}
    if (db) try { hadDb = true; for (const c of ['site', 'versions', 'answers', 'rounds', 'requests', 'live']) { const s = await db.collection(c).get(); if (c == 'site' && s.metadata?.fromCache) throw Error('not the newest'); s.docs.forEach(x => take(c + '/' + x.id, copy(x.data()))); } loaded = true; } catch {}
    if (!loaded) { status(); if (!window.claude?.use) break; await new Promise(r => setTimeout(r, Math.min(30000, 2000 * (i + 1)))); }
  }
  S = Site.clean(docs['site/current']?.S || DATA.site); wait(false);
  keep(); rounds(); draw(); flush();
  if (db && loaded) for (const c of ['site', 'versions', 'answers', 'live']) try { db.collection(c).onSnapshot(s => { let n = 0; s.docs.forEach(x => { if (take(c + '/' + x.id, copy(x.data()))) n++; }); if (!n) return; keep(); if (c == 'site') { S = Site.clean(docs['site/current'].S); past = []; future = []; } if (!document.activeElement?.matches('textarea')) draw(); else show(); }, () => {}); } catch {}
}
const wait = on => { $('main').inert = on; $('#online').disabled = on; };
function change(f, quiet) { past.push(copy(S)); if (past.length > 200) past.shift(); future = []; f(S); S = Site.clean(S); put('site/current', { S: copy(S), at: Date.now() }); quiet ? show() : draw(); }
function step(back) { const a = back ? past : future, b = back ? future : past; if (!a.length) return; b.push(copy(S)); S = a.pop(); put('site/current', { S: copy(S), at: Date.now() }); draw(); }

// ---- the website in the middle, at its true width, scaled to fit
const view = $('#view'); let viewReady = false;
const tell = (w, m) => w?.postMessage({ fw: 1, D: DATA.downloads, sys, ...m }, '*');
function fit() { const b = $('#fit'), k = Math.min(1, b.clientWidth / width); view.style.width = width + 'px'; view.style.height = b.clientHeight / k + 'px'; view.style.transform = `scale(${k})`; view.style.left = Math.max(0, (b.clientWidth - width * k) / 2) + 'px'; }
function show() { if (viewReady) tell(view.contentWindow, { S, edit: 1 }); $('#undo').disabled = !past.length; $('#redo').disabled = !future.length; status(); }
const goTo = id => tell(view.contentWindow, { go: id == 'page' ? 'hero' : id });
addEventListener('message', e => {
  const m = e.data; if (m?.fw !== 1) return;
  if (e.source === view.contentWindow) {
    if (m.ready) { viewReady = true; show(); }
    if (part[m.part] && (sel != m.part)) { sel = m.part; list(); if (tab == 'part') panel(); }
    if (typeof m.text == 'string' && m.text in Site.TEXT) { const t = String(m.to || '').slice(0, 600); if ((S.text[m.text] || Site.TEXT[m.text]) !== t) change(s => { s.text[m.text] = t; }, 1); else show(); }
    if (m.undo) step(m.undo > 0);
    if (typeof m.link == 'string') { $('#say').textContent = 'On the real site this opens ' + m.link; clearTimeout(say); say = setTimeout(() => $('#say').textContent = SAY, 6000); }
    return;
  }
  const f = [...document.querySelectorAll('.pic iframe')].find(x => x.contentWindow === e.source); if (f && m.ready) { f.ready = 1; thumb(f); }
});
view.addEventListener('load', () => { viewReady = true; show(); });
let say = 0; const SAY = $('#say').textContent;

// ---- small pictures of a choice: the same website, drawn small, with that choice on
function thumb(f) { if (!f.ready) return; const s = copy(S); s.pick[f.dataset.c] = Number(f.dataset.v); const c = ch[f.dataset.c]; tell(f.contentWindow, { S: s, only: tab == 'part' && part[sel]?.kind == 'feat' && c.part == 'room' ? sel : c.part }); const w = f.parentNode.clientWidth; f.style.transform = `scale(${w / 1280})`; f.style.height = Math.ceil(f.parentNode.clientHeight / (w / 1280)) + 'px'; }
const cards = c => `<div class="cards">${c.o.map(o => `<button class="c" data-pick="${c.c}" data-v="${o[0]}" aria-pressed="${S.pick[c.c] === o[0]}"><span class="pic"><iframe src="view.html" tabindex="-1" aria-hidden="true" title="" data-c="${c.c}" data-v="${o[0]}"></iframe></span><span class="t">${o[0] === c.o[0][0] ? STAR : ''}<b>${esc(o[1])}</b><small>${esc(o[2])}</small></span></button>`).join('')}</div>`;
function picked(c) { document.querySelectorAll(`[data-pick=${c}]`).forEach(b => b.setAttribute('aria-pressed', S.pick[c] === Number(b.dataset.v))); document.querySelectorAll('.pic iframe').forEach(f => { if (f.dataset.c !== c) thumb(f); }); }

// ---- parts
function list() {
  $('#list').innerHTML = `<li class="${sel == 'page' ? 'on' : ''}"><button class="nm" data-sel="page"><i style="background:linear-gradient(135deg,#1a56e8 50%,#c2410c 50%)"></i>Whole page</button></li>` + S.order.map((id, n) => { const p = part[id], fixed = p.kind == 'hero', must = fixed || p.kind == 'get', off = S.off[id]; return `<li data-id="${id}" class="${sel == id ? 'on ' : ''}${off ? 'off' : ''}"${fixed ? '' : ' draggable="true"'}><button class="nm" data-sel="${id}"><i style="background:${COL[S.col[id] || p.col][1]}"></i>${esc(p.name)}</button>${fixed ? '' : `<span class="mv"><button data-mv="-1" aria-label="Move ${esc(p.name)} up"${n < 2 ? ' disabled' : ''}>${svg(UP)}</button><button data-mv="1" aria-label="Move ${esc(p.name)} down"${n == S.order.length - 1 ? ' disabled' : ''}>${svg(DOWN)}</button></span>`}${must ? '' : `<button class="eye" data-eye="${id}" aria-label="${off ? 'Show' : 'Hide'} ${esc(p.name)}" aria-pressed="${!off}">${svg(off ? NOEYE : EYE)}</button>`}</li>`; }).join('');
  const v = Object.entries(docs).filter(([p, d]) => p.startsWith('versions/') && d).sort((a, b) => b[1].at - a[1].at), lv = docs['live/state'];
  $('#versions').innerHTML = `<button class="b" id="keepv">Save this version</button>` + (lv?.at ? `<button class="b" data-ver="live/state"><span>Online now<small>${when(lv.at)}</small></span></button>` : '') + v.slice(0, 12).map(([p, d]) => `<button class="b" data-ver="${esc(p)}"><span>${esc(d.name || 'Version')}<small>${when(d.at)}</small></span></button>`).join('');
}
const when = t => { const d = new Date(t), n = new Date(), h = d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' }); return (d.toDateString() == n.toDateString() ? 'Today' : d.toLocaleDateString([], { weekday: 'short', day: 'numeric', month: 'short' })) + ' ' + h; };
function move(id, to) { change(s => { const o = s.order.filter(x => x != id); o.splice(Math.max(1, Math.min(o.length, to)), 0, id); s.order = o; }); goTo(id); }

// ---- questions in rounds
const Q = CHOICES.map(c => c.c), ans = c => docs['answers/' + c];
function rounds() {
  R = Rounds.start({ size: 4, saved: Object.entries(docs).filter(([p, d]) => p.startsWith('rounds/') && d).map(x => x[1]), items: () => Q.filter(c => !ans(c)).map(c => ({ id: c, topic: ch[c].part })), answered: x => !!ans(x.id), save: (n, d) => put('rounds/r' + n, d ? copy(d) : null) });
  at = Math.max(0, R.items.findIndex(x => !ans(x.id)));
}
function answer(c, kind, v) { put('answers/' + c, { kind, v: v ?? null, note: note.trim().slice(0, 1000), at: Date.now() }); R.refresh(); }
function askPanel() {
  if (!R) return '<div class="body"><p class="qs">Opening…</p></div>';
  if (R.empty || !R.items.length) {
    return `<div class="body"><div class="allin"><b>${svg(TICK)}All questions answered</b><span>Your picks are in the website. Change anything under Design, or go through them again.</span><button class="b" id="again">Ask them again</button></div><div class="ans">${Q.map(c => { const a = ans(c); return a ? `<button data-open="${c}">${svg(TICK)}<span>${esc(ch[c].q)}</span><b>${esc(said(c))}</b></button>` : ''; }).join('')}</div></div>${foot(1)}`;
  }
  at = Math.min(at, R.items.length - 1); const c = ch[R.items[at].id], a = ans(c.c), M = [['between', 'In between'], ['none', 'None of these'], ['unsure', 'Not sure'], ['lost', 'I don’t get it']];
  return `<div class="body"><div class="steps"><b>Round ${R.n}</b>${R.items.map((x, i) => `<button data-at="${i}" aria-label="Question ${i + 1}" class="${i == at ? 'now' : ans(x.id) ? 'ok' : ''}">${ans(x.id) && i != at ? svg(TICK) : i + 1}</button>`).join('')}</div><h3 class="q">${esc(c.q)}</h3><p class="qs">${esc(c.s)}</p>${cards(c)}<div class="mk">${M.map(m => `<button class="b" data-mark="${m[0]}" aria-pressed="${a?.kind == m[0]}">${m[1]}</button>`).join('')}</div><textarea id="note" rows="2" placeholder="Add a note or your own answer" aria-label="Add a note or your own answer">${esc(note || a?.note || '')}</textarea><p class="qs" style="margin-top:10px">${R.next.length ? `Next round${R.next.length > 1 ? 's' : ''} ready: ${R.next.length}.` : 'This is the last round.'}</p></div>${foot()}`;
}
const said = c => { const a = ans(c); return a.kind == 'pick' ? (ch[c].o.find(o => o[0] === S.pick[c]) || [, ''])[1] : { between: 'In between', none: 'None of these', unsure: 'Not sure', lost: 'I don’t get it' }[a.kind]; };
const foot = end => `<div class="foot"><button class="b" id="back"${at > 0 || R.canBack ? '' : ' disabled'}>Back</button><span class="sp"></span>${end ? '' : `<button class="b main" id="next">${at == R.items.length - 1 ? 'Finish round' : 'Next'}</button>`}</div>`;
// Next without touching anything means: this one, as it stands
function next() { const c = R.items[at].id, n = $('#note')?.value ?? ''; note = n; const a = ans(c); if (!a) answer(c, 'pick', S.pick[c]); else if ((a.note || '') !== n.trim()) answer(c, a.kind, a.v); note = ''; if (at < R.items.length - 1) at++; else { const miss = R.items.findIndex(x => !ans(x.id)); if (miss >= 0) at = miss; else { R.go(); at = 0; } } draw(); look(); }
function back() { note = ''; if (R.empty) { const n = Math.max(...[...R.docs.keys()]); const d = R.docs.get(n); d.done = 0; d.held = 1; put('rounds/r' + n, copy(d)); rounds(); at = R.items.length - 1; } else if (at > 0) at--; else if (R.canBack) { R.back(); at = R.items.length - 1; } draw(); look(); }
function look() { const c = tab == 'ask' && R && R.items[at] ? ch[R.items[at].id] : null; if (c && c.part !== looked) { looked = c.part; sel = c.part; list(); goTo(c.part); } }

// ---- design of one part
function partPanel() {
  const p = part[sel], own = CHOICES.filter(c => c.part == sel || (p?.kind == 'feat' && c.part == 'room'));
  return `<div class="body">${own.map(c => `<section class="grp"><h3>${esc(c.q)}</h3>${cards(c)}</section>`).join('')}${p ? `<section class="grp"><h3>Ground of ${esc(p.name)}</h3><div class="sw">${Object.entries(COL).map(([k, v]) => `<button data-col="${k}" style="--c:${v[1]}" title="${v[0]}" aria-label="${v[0]}" aria-pressed="${(S.col[sel] || p.col) == k}"></button>`).join('')}</div>${S.pick.TH != 1 ? '<p class="qs" style="margin-top:8px">Shows when “Ground of the page” is Colour fields.</p>' : sel == 'hero' && S.pick.HE > 1 ? '<p class="qs" style="margin-top:8px">Shows when the opening is The song.</p>' : ''}</section>` : ''}<section class="grp"><button class="b" id="first">Put all words of this part back</button></section></div>`;
}
function panel() { const y = $('.body')?.scrollTop, same = panel.was === tab + sel + at; panel.was = tab + sel + at; $('#t-ask').setAttribute('aria-selected', tab == 'ask'); $('#t-part').setAttribute('aria-selected', tab == 'part'); $('#panel').innerHTML = tab == 'ask' ? askPanel() : partPanel(); if (same && y) $('.body').scrollTop = y; }
function draw() { list(); panel(); show(); fit(); }

document.addEventListener('click', e => {
  const b = e.target.closest('button'); if (!b || b.disabled) return; const d = b.dataset;
  if (d.pick) { const c = d.pick, v = Number(d.v); if (tab == 'ask') { note = $('#note').value; } const was = S.pick[c]; if (was !== v) change(s => { s.pick[c] = v; }, 1); if (tab == 'ask' || ans(c)) { answer(c, 'pick', v); document.querySelectorAll('[data-mark]').forEach(x => x.setAttribute('aria-pressed', false)); } picked(c); return; }
  if (d.mark) { note = $('#note').value; const c = R.items[at].id; answer(c, d.mark); document.querySelectorAll('[data-mark]').forEach(x => x.setAttribute('aria-pressed', x === b)); if (d.mark != 'unsure') $('#note').focus(); return; }
  if (d.at) { note = ''; at = Number(d.at); panel(); return look(); }
  if (d.open) { tab = 'part'; sel = ch[d.open].part; draw(); return goTo(sel); }
  if (d.sel) { sel = d.sel; tab = 'part'; list(); panel(); return goTo(sel); }
  if (d.mv) { const id = b.closest('li').dataset.id; return move(id, S.order.indexOf(id) + Number(d.mv)); }
  if (d.eye) { const id = d.eye, off = S.off[id]; change(s => { if (off) delete s.off[id]; else s.off[id] = 1; }); if (off) goTo(id); return; }
  if (d.col) { change(s => { s.col[sel] = d.col; }, 1); list(); document.querySelectorAll('[data-col]').forEach(x => x.setAttribute('aria-pressed', x === b)); return goTo(sel); }
  if (d.ver) { const v = docs[d.ver]; if (v) change(s => { const n = Site.clean(v.S); for (const k in s) delete s[k]; Object.assign(s, copy(n)); }); return; }
  if (d.w) { width = Number(d.w); press('#sizes', b); return fit(); }
  if (d.s) { sys = d.s; press('#systems', b); show(); document.querySelectorAll('.pic iframe').forEach(thumb); return; }
  ({ undo: () => step(1), redo: () => step(0), next, back, again: () => { for (const p in docs) if (/^(answers|rounds)\//.test(p) && docs[p]) put(p, null); rounds(); looked = null; draw(); look(); }, first: () => change(s => { for (const k in s.text) if (k.startsWith((sel == 'page' ? '' : sel) + (sel == 'page' ? '' : '.'))) delete s.text[k]; }), 't-ask': () => { tab = 'ask'; looked = null; panel(); look(); }, 't-part': () => { tab = 'part'; panel(); }, online, keepv: () => { const n = Object.keys(docs).filter(p => p.startsWith('versions/') && docs[p]).length + 1; put('versions/v' + Date.now(), { S: copy(S), at: Date.now(), name: 'Version ' + n }); list(); } })[b.id]?.();
});
const press = (box, b) => document.querySelectorAll(box + ' button').forEach(x => x.setAttribute('aria-pressed', x === b));
document.addEventListener('change', e => { if (e.target.id == 'note' && R && !R.empty) { note = e.target.value; const c = R.items[at].id, a = ans(c); if (a) answer(c, a.kind, a.v); else put('answers/' + c + '-note', { kind: 'note', note: note.slice(0, 1000), at: Date.now() }); } });
document.addEventListener('keydown', e => { if (e.target.matches('textarea')) { if (e.key == 'Enter' && !e.shiftKey) { e.preventDefault(); e.target.blur(); } return; } if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() == 'z') { e.preventDefault(); step(!e.shiftKey); } if (/^[1-4]$/.test(e.key) && tab == 'ask') document.querySelectorAll('.cards .c')[e.key - 1]?.click(); });
let drag = null; $('#list').addEventListener('dragstart', e => { drag = e.target.closest('li')?.dataset.id; e.dataTransfer.effectAllowed = 'move'; e.dataTransfer.setData('text/plain', drag || ''); });
$('#list').addEventListener('dragover', e => { const l = e.target.closest('li[data-id]'); if (!drag || !l) return; e.preventDefault(); document.querySelectorAll('#list .drop').forEach(x => x.classList.remove('drop')); l.classList.add('drop'); });
$('#list').addEventListener('drop', e => { e.preventDefault(); const l = e.target.closest('li[data-id]'), id = drag; drag = null; if (l && id && l.dataset.id != id) { const o = S.order.filter(x => x != id); move(id, o.indexOf(l.dataset.id)); } });
$('#list').addEventListener('dragend', () => { drag = null; document.querySelectorAll('#list .drop').forEach(x => x.classList.remove('drop')); });

// ---- online: Ilja's own yes, kept with the exact version it was for
function online() { const l = docs['live/state'], q = Object.entries(docs).filter(([p, d]) => p.startsWith('requests/') && d).sort((a, b) => b[1].at - a[1].at)[0]?.[1], same = l && JSON.stringify(Site.clean(l.S)) == JSON.stringify(S), sent = q && q.at > (l?.at || 0) && JSON.stringify(Site.clean(q.S)) == JSON.stringify(S);
  $('#pubtext').textContent = same ? 'This version is online already.' : sent ? 'You already said yes to this version. Claude is putting it online.' : 'Everybody can then see it. fortuanaudio.com leads to it too. Claude does the rest and tells you when it is there.'; $('#pubyes').hidden = !!(same || sent); $('#pubno').textContent = same || sent ? 'Close' : 'Not yet'; $('#pub').showModal(); }
$('#pub').addEventListener('close', async () => { if ($('#pub').returnValue != 'yes') return; const t = Date.now(); put('requests/q' + t, { S: copy(S), at: t }); let told = false; try { const c = await window.claude?.use?.('comments'); if (c) { await c.sendToClaude({ anchor: await c.anchorFor($('#online')), text: 'Yes, put this version of the website online (requests/q' + t + ').' }); told = true; } } catch {}
  $('#say').textContent = told ? 'Sent. Claude puts it online and tells you when it is there.' : 'Your yes is saved. Say “put it online” in the website thread, so Claude sees it now.'; });
document.querySelector(`[data-s=${sys}]`).click(); new ResizeObserver(() => { fit(); document.querySelectorAll('.pic iframe').forEach(thumb); }).observe($('#fit'));
if (window.claude?.use) { wait(true); setTimeout(() => { if (!loaded) { wait(false); rounds(); draw(); } }, 15000); }   // no changes on top of a site that is not read yet
if (innerWidth <= 560) document.querySelector('[data-w="390"]').click();
status(); draw(); viewReady = true; show(); open(); }
