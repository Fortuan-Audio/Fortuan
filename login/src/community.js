// The community, one set of functions for the website's pages and the app's /api/community.
// Closed: only the owner and the addresses the owner invites can enter. Opening it wider is Ilja's call.
import { DAY, HOUR, address, addresses, allow, esc, json, page, random, sql, str } from './util.js';
import { go, text, webSession } from './web.js';
import { HEADERS, button, icon, shell, title } from './shell.js';
import * as waves from './waves.js';
import * as direct from './direct.js';

export const ROOMS = { how: ['How do I…?', 'chat'], feedback: ['Feedback', 'eye'], together: ['Collaborate', 'people'], sounds: ['Sounds and presets', 'wave'] };
// Server light: small files and short previews only, long things stay in the sharer's own cloud.
// These are hard stops, so there is never a bill: at a limit, sharing pauses.
export const FILE = 2e6, PREVIEW = 1e6, SPACE = 50e6, TOTAL = 5e9;
export const total = env => +env.SHARE_TOTAL || TOTAL;
export const used = async (env, who = '') => (await sql(env, "SELECT COALESCE(SUM(size + preview), 0) AS n FROM items WHERE ?1 = '' OR author = ?1", who).first()).n;
const AUDIO = { wav: 'audio/wav', flac: 'audio/flac', mp3: 'audio/mpeg', ogg: 'audio/ogg', m4a: 'audio/mp4', aif: 'audio/aiff', aiff: 'audio/aiff' };
export const KINDS = [...Object.keys(AUDIO), '421', 'json', 'mid', 'fxp', 'vstpreset'];
const ext = name => name.slice(name.lastIndexOf('.') + 1).toLowerCase();

export async function member(env, id) {
  const a = await sql(env, 'SELECT email FROM accounts WHERE id = ?', id).first(), email = a?.email || '';
  const owner = !!email && addresses(env.OWNER_EMAIL).includes(email);
  return { id, owner, in: owner || !!(email && await sql(env, 'SELECT 1 FROM members WHERE email = ?', email).first()) };
}
export async function invite(env, by, email) {
  const a = address(email);
  if (!a || !(await member(env, by)).owner) return false;
  await sql(env, 'INSERT OR IGNORE INTO members (email, at) VALUES (?,?)', a, Date.now()).run();
  return true;
}

// ---- what is kept: used by the account page for download and deletion ----
export const mine = async (env, id) => {
  const [posts, replies, shared] = await env.DB.batch([
    sql(env, 'SELECT room, title, body, at FROM posts WHERE author = ?', id),
    sql(env, 'SELECT post, body, at FROM replies WHERE author = ?', id),
    sql(env, 'SELECT title, about, name, size, link, at FROM items WHERE author = ?', id)]);
  return { posts: posts.results, replies: replies.results, shared: shared.results };
};
export const filesOf = async (env, id) => (await sql(env, 'SELECT id FROM items WHERE author = ?', id).all()).results.map(x => x.id);
export const dropFiles = async (env, ids) => { for (const id of ids) { await env.FILES?.delete(id); await env.FILES?.delete(id + '-p'); } };
export const forgetting = (env, id) => [
  ...direct.forgetting(env, id),
  sql(env, 'DELETE FROM replies WHERE author = ?1 OR post IN (SELECT id FROM posts WHERE author = ?1)', id),
  sql(env, 'DELETE FROM posts WHERE author = ?', id),
  sql(env, 'DELETE FROM items WHERE author = ?', id),
  sql(env, 'DELETE FROM reports WHERE by = ?', id),
  sql(env, 'DELETE FROM blocks WHERE account = ?1 OR blocked = ?1', id),
  sql(env, 'DELETE FROM members WHERE email = (SELECT email FROM accounts WHERE id = ?)', id)
];

// ---- reading ----
// A name is the reserved artist name; an address is never shown.
const NAMED = `x.id, x.author, x.at, x.hidden, COALESCE(a.artist, 'Member ' || substr(x.author, 1, 4)) AS name`;
const SEEN = `x.hidden IS NULL AND x.author NOT IN (SELECT blocked FROM blocks WHERE account = ?1)`;
const list = async q => (await q.all()).results;
export const posts = (env, me, room) => list(sql(env, `SELECT ${NAMED}, x.room, x.title, x.last, (SELECT COUNT(*) FROM replies r WHERE r.post = x.id AND r.hidden IS NULL) AS replies
  FROM posts x JOIN accounts a ON a.id = x.author WHERE ${SEEN} AND x.room = ?2 ORDER BY x.last DESC LIMIT 100`, me, room));
export async function thread(env, me, id) {
  const post = await sql(env, `SELECT ${NAMED}, x.room, x.title, x.body FROM posts x JOIN accounts a ON a.id = x.author WHERE ${SEEN} AND x.id = ?2`, me, id).first();
  return post && { post, replies: await list(sql(env, `SELECT ${NAMED}, x.body FROM replies x JOIN accounts a ON a.id = x.author WHERE ${SEEN} AND x.post = ?2 ORDER BY x.at LIMIT 500`, me, id)) };
}
export const PAGE = 24;
export const items = (env, me, author = '', before = 0) => list(sql(env, `SELECT ${NAMED}, x.title, x.about, x.name AS file, x.size, x.preview, x.peaks, x.link
  FROM items x JOIN accounts a ON a.id = x.author WHERE ${SEEN} AND (?2 = '' OR x.author = ?2) AND (?3 = 0 OR x.at < ?3) ORDER BY x.at DESC LIMIT ${PAGE}`, me, author, before));

// ---- writing; each returns an id, or a short reason as { error } ----
const may = (env, me) => allow(env, 'post:' + me, 40, HOUR);
export async function post(env, me, b) {
  const head = str(b.title, 120), body = text(b.body, 5000);
  if (!ROOMS[b.room] || !head || !body) return { error: 'Needs a title and a text' };
  if (!await may(env, me)) return { error: 'Too many posts, try in an hour' };
  const id = random(12), now = Date.now();
  await sql(env, 'INSERT INTO posts (id, room, author, title, body, at, last) VALUES (?,?,?,?,?,?,?)', id, b.room, me, head, body, now, now).run();
  return { id };
}
export async function reply(env, me, b) {
  const body = text(b.body, 5000), to = await sql(env, 'SELECT id, author FROM posts WHERE id = ? AND hidden IS NULL', str(b.post, 40)).first();
  if (!to || !body) return { error: 'Needs a text' };
  if (await sql(env, 'SELECT 1 FROM blocks WHERE account = ? AND blocked = ?', to.author, me).first()) return { error: 'You cannot reply here' };
  if (!await may(env, me)) return { error: 'Too many posts, try in an hour' };
  const id = random(12), now = Date.now();
  await env.DB.batch([sql(env, 'INSERT INTO replies (id, post, author, body, at) VALUES (?,?,?,?,?)', id, to.id, me, body, now), sql(env, 'UPDATE posts SET last = ? WHERE id = ?', now, to.id)]);
  return { id };
}
const web = v => { try { const u = new URL(str(v, 500)); return u.protocol === 'https:' && !u.username && !u.password ? u.href : ''; } catch { return ''; } };
export async function share(env, me, form) {
  const got = k => { const x = form.get?.(k); return x && typeof x !== 'string' && x.size ? x : null; };
  const head = str(form.get?.('title'), 120), about = text(form.get?.('about'), 1000), link = web(form.get?.('link'));
  let file = got('file'); const preview = got('preview');
  if (!env.FILES) return { error: 'Sharing files is not set up' };
  if (!head || (!file && !preview && !link)) return { error: 'Needs a title and a file or a link' };
  const name = file ? str(file.name, 120).replace(/[/\\"]/g, '') : '';
  if (file && !KINDS.includes(ext(name))) return { error: 'Share audio, MIDI, presets or .421 songs' };
  if (file && file.size > FILE) { if (!preview && !link) return { error: 'Over 2 MB: add a link to it in your cloud' }; file = null; }
  // A preview is the WAV our page cuts, nothing else.
  const cut = preview && preview.size <= PREVIEW ? await preview.arrayBuffer() : null;
  if (preview && (!cut || new TextDecoder().decode(cut.slice(0, 4)) !== 'RIFF')) return { error: 'Preview did not work, try again' };
  const size = file?.size || 0, extra = cut?.byteLength || 0, peaks = cut && waves.wave(str(form.get('peaks'), 1600)) ? str(form.get('peaks'), 1600) : null;
  if (await used(env, me) + size + extra > SPACE) return { error: 'Your 50 MB is full' };
  if (await used(env) + size + extra > total(env)) return { error: 'Sharing is paused: storage is full' };
  if (!await allow(env, 'share:' + me, 30, DAY)) return { error: 'Too many files today' };
  const id = random(12);
  if (file) await env.FILES.put(id, await file.arrayBuffer());
  if (cut) await env.FILES.put(id + '-p', cut);
  await sql(env, 'INSERT INTO items (id, author, title, about, name, size, preview, peaks, link, at) VALUES (?,?,?,?,?,?,?,?,?,?)', id, me, head, about, file ? name : '', size, extra, peaks, link || null, Date.now()).run();
  return { id };
}
const TABLE = { post: 'posts', reply: 'replies', file: 'items' };
export async function remove(env, m, b) {
  const t = TABLE[b.kind], id = str(b.id, 40); if (!t) return { error: 'Nothing there' };
  const row = await sql(env, `SELECT author FROM ${t} WHERE id = ?`, id).first();
  if (!row || (row.author !== m.id && !m.owner)) return { error: 'Not yours' };
  await env.DB.batch([sql(env, `DELETE FROM ${t} WHERE id = ?`, id), sql(env, 'DELETE FROM reports WHERE target = ?', id),
    ...(t === 'posts' ? [sql(env, 'DELETE FROM replies WHERE post = ?', id)] : [])]);
  if (t === 'items') await dropFiles(env, [id]);
  return { id };
}
export async function report(env, me, b) {
  const t = TABLE[b.kind], id = str(b.id, 40);
  if (!t || !await sql(env, `SELECT 1 FROM ${t} WHERE id = ?`, id).first()) return { error: 'Nothing there' };
  if (!await may(env, me)) return { error: 'Too many, try in an hour' };
  await sql(env, 'INSERT OR REPLACE INTO reports (id, kind, target, by, why, at) VALUES (?,?,?,?,?,?)', me + id, b.kind, id, me, text(b.why, 500), Date.now()).run();
  return { id };
}
export async function block(env, me, b) {
  const who = str(b.who, 60);
  if (b.on === '0') await sql(env, 'DELETE FROM blocks WHERE account = ? AND blocked = ?', me, who).run();
  else if (who && who !== me) await sql(env, 'INSERT OR IGNORE INTO blocks (account, blocked) VALUES (?,?)', me, who).run();
  return { id: who };
}
// The owner's answer to a report: hide it, or keep it.
async function judge(env, m, b) {
  const r = await sql(env, 'SELECT * FROM reports WHERE id = ?', str(b.id, 120)).first();
  if (!m.owner || !r) return;
  await env.DB.batch([...(b.hide === '1' ? [sql(env, `UPDATE ${TABLE[r.kind]} SET hidden = 1 WHERE id = ?`, r.target)] : []),
    sql(env, 'DELETE FROM reports WHERE target = ?', r.target)]);
}

// The artist pages that anybody may see: a member's, unless they chose members only or hidden.
const PUBLIC = `(COALESCE(a.visible, 3) = 3 AND (a.email IN (SELECT email FROM members) OR a.email IN (SELECT value FROM json_each(?2))))`;
const open_ = (env, id) => sql(env, `SELECT a.* FROM accounts a WHERE a.id = ?1 AND ${PUBLIC}`, id, JSON.stringify(addresses(env.OWNER_EMAIL))).first();
const seenByAll = async (env, item) => !!await sql(env, `SELECT 1 FROM items x JOIN accounts a ON a.id = x.author WHERE x.id = ?1 AND x.hidden IS NULL AND ${PUBLIC}`, item, JSON.stringify(addresses(env.OWNER_EMAIL))).first();

const lines = (label, v) => v ? `<p><span class="tag">${label}</span></p><p class="text">${esc(v)}</p>` : '';
// What an artist page shows: songs, sounds and presets, what they are available for, credits, studio.
async function artist(env, m, a, foot = '') {
  const own = await items(env, m.id, a.id), songs = own.filter(x => kind(x)[2] === 'Song' || kind(x)[2] === 'Sound'), rest = own.filter(x => !songs.includes(x));
  const group = (name, rows) => rows.length ? `<h1>${name}</h1>${rows.map(x => item(m, x)).join('')}` : '';
  return `<section class="box">${title('user', a.artist || 'Member ' + a.id.slice(0, 4))}<p class="text">${esc(a.bio || '')}</p>${a.skills ? `<p><span class="tag">Available for</span> ${esc(a.skills)}</p>` : ''}${lines('Credits', a.credits)}${lines('Studio', a.studio)}${foot}</section>${group('Songs and sounds', songs)}${group('Presets and MIDI', rest)}`;
}

// Somebody without an account, or not in the community: public pages and their files, nothing else.
async function visitor(env, path) {
  const file = /^(file|preview)\/([\w-]{10,40})$/.exec(path), who = /^artist\/([\w-]{10,60})$/.exec(path);
  if (file && await seenByAll(env, file[2])) return { file };
  const a = who && await open_(env, who[1]);
  return a ? { page: shell('Artist', await artist(env, { id: '', visitor: true }, a)) } : null;
}

async function download(env, req, me, id, short) {
  const x = await sql(env, `SELECT x.name, x.size, x.preview FROM items x WHERE ${SEEN} AND x.id = ?2`, me, id).first();
  const body = x && (short ? x.preview : x.size) && await env.FILES?.get(short ? id + '-p' : id);
  if (!body) return new Response('Not found', { status: 404, headers: HEADERS });
  // The type comes from the ending we allow, never from the sender; nothing opens as a page.
  // Safari only plays sound that can be asked for in pieces.
  let bytes = await body.arrayBuffer(), status = 200;
  const want = /^bytes=(\d*)-(\d*)$/.exec(req.headers.get('range') || ''), part = {};
  if (want && (want[1] || want[2])) {
    const n = bytes.byteLength, from = want[1] ? +want[1] : Math.max(0, n - +want[2]), to = want[1] && want[2] ? Math.min(+want[2], n - 1) : n - 1;
    if (from <= to) { bytes = bytes.slice(from, to + 1); status = 206; part['content-range'] = `bytes ${from}-${to}/${n}`; }
  }
  return new Response(bytes, { status, headers: { ...HEADERS, ...part, 'accept-ranges': 'bytes', 'content-type': short ? 'audio/wav' : AUDIO[ext(x.name)] || 'application/octet-stream',
    'content-disposition': `attachment; filename*=UTF-8''${encodeURIComponent(short ? 'preview.wav' : x.name)}`, 'x-content-type-options': 'nosniff', 'content-security-policy': "default-src 'none'; sandbox", 'cache-control': 'private, no-store' } });
}

// ---- the pages ----
const when = at => new Date(at).toISOString().slice(0, 10);
const size = n => n < 1e6 ? Math.max(1, Math.round(n / 1e3)) + ' KB' : (n / 1e6).toFixed(1) + ' MB';
const by = (m, x, kind) => m.visitor ? `<div class="line dim"><span>${esc(x.name)}</span><span>${when(x.at)}</span></div>` : `<div class="line dim"><a href="/community/artist/${esc(x.author)}">${esc(x.name)}</a><span>${when(x.at)}</span>${x.author === m.id || m.owner ? button('/community/remove', 'Delete', { kind, id: x.id }) : ''}${x.author === m.id ? '' : button('/community/report', 'Report', { kind, id: x.id }) + button('/community/block', 'Block', { who: x.author })}</div>`;
// What a thing is shows by its colour and icon.
const kind = x => x.file.endsWith('.421') || (!x.file && !x.preview) ? ['song', 'disk', 'Song'] : AUDIO[ext(x.file)] || x.preview ? ['sound', 'wave', 'Sound'] : x.file.endsWith('.mid') ? ['midi', 'keys', 'MIDI'] : ['preset', 'dial', 'Preset'];
const item = (m, x) => {
  const [colour, icon, label] = kind(x), listen = x.preview ? `/community/preview/${x.id}` : AUDIO[ext(x.file)] ? `/community/file/${x.id}` : '';
  return `<section class="box k-${colour}">${title(icon, x.title)}<div class="line"><span class="tag">${label}</span>${by(m, x, 'file')}</div><p class="text">${esc(x.about)}</p>${waves.wave(x.peaks)}${listen ? `<audio controls preload="none" src="${listen}"></audio>` : ''}<p class="line">${x.file ? `<a class="b" href="/community/file/${x.id}">Download</a><span class="dim">${esc(x.file)} · ${size(x.size)}${ext(x.file) === '421' ? ' · open it with Fortuan' : ''}</span>` : ''}${x.link ? `<a class="b" href="${esc(x.link)}" rel="noopener noreferrer nofollow ugc" target="_blank">From their cloud</a><span class="dim">${esc(new URL(x.link).hostname)}</span>` : ''}${x.preview ? '<span class="dim">Preview: 15 seconds</span>' : ''}</p></section>`;
};
const SAID = { sent: 'Reported. Thank you.', blocked: 'Blocked. You no longer see their posts.', shared: 'Shared.' };
// Only our own sentences can be shown from an address.
const WHY = { title: 'Needs a title and a text', preview: 'Preview did not work, try again', paused: 'Sharing is paused: storage is full', link: 'Over 2 MB: add a link to it in your cloud', text: 'Needs a text', many: 'Too many posts, try in an hour', here: 'You cannot reply here', setup: 'Sharing files is not set up', file: 'Needs a title and a file or a link', kind: 'Share audio, MIDI, presets or .421 songs', full: 'Your 50 MB is full', day: 'Too many files today', none: 'Nothing there', yours: 'Not yours' };
const code = why => Object.keys(WHY).find(k => WHY[k] === why) || 'none';

async function view(env, m, url) {
  const path = url.pathname.slice('/community'.length), who = { community: true, said: str(url.searchParams.get('said'), 80) };
  who.said = SAID[who.said] || WHY[url.searchParams.get('error')] || '';
  const reports = m.owner ? (await sql(env, 'SELECT COUNT(*) AS n FROM reports').first()).n : 0;
  const tabs = room => `<div class="box line">${Object.entries(ROOMS).map(([k, [n, i]]) => `<a class="b k-${k}" href="/community?room=${k}"${k === room ? ' aria-current="page"' : ''}>${icon(i)}${esc(n)}</a>`).join('')}${reports ? `<a class="b" href="/community/reports">${reports} reported</a>` : ''}</div>`;
  if (!path || path === '/') {
    const room = ROOMS[url.searchParams.get('room')] ? url.searchParams.get('room') : 'how';
    const rows = await posts(env, m.id, room);
    return shell('Forum', tabs(room) + `<section class="box k-${room}">${title(ROOMS[room][1], ROOMS[room][0])}${rows.map(x => `<div class="row"><a href="/community/post/${x.id}">${esc(x.title)}</a><span class="dim">${esc(x.name)} · ${x.replies} replies · ${when(x.last)}</span></div>`).join('') || '<p class="dim">Nothing here yet. Write the first post below.</p>'}</section>
      <form class="box" method="post" action="/community/post"><input type="hidden" name="room" value="${room}"><label for="t">Title</label><input id="t" name="title" maxlength="120" required><label for="b">Text</label><textarea id="b" name="body" maxlength="5000" required></textarea><button class="main">Post</button></form>`, who);
  }
  let hit = /^\/post\/([\w-]{10,40})$/.exec(path);
  if (hit) {
    const t = await thread(env, m.id, hit[1]); if (!t) return go('/community');
    return shell('Forum', tabs(t.post.room) + `<section class="box k-${t.post.room}">${title(ROOMS[t.post.room][1], t.post.title)}${by(m, t.post, 'post')}<p class="text">${esc(t.post.body)}</p></section>${t.replies.map(r => `<section class="box">${by(m, r, 'reply')}<p class="text">${esc(r.body)}</p></section>`).join('')}
      <form class="box" method="post" action="/community/reply"><input type="hidden" name="post" value="${t.post.id}"><label for="b">Your reply</label><textarea id="b" name="body" maxlength="5000" required></textarea><button class="main">Reply</button></form>`, who);
  }
  if (path === '/music') {
    const rows = await items(env, m.id, '', +url.searchParams.get('before') || 0);
    const older = rows.length === PAGE ? `<p><a class="b" href="/community/music?before=${rows.at(-1).at}">Older</a></p>` : '';
    return shell('Music and sounds', rows.map(x => item(m, x)).join('') + older + `<form class="box" id="share" method="post" action="/community/share" enctype="multipart/form-data">${title('disk', 'Share a file')}<label for="t">Title</label><input id="t" name="title" maxlength="120" required><label for="a">About it</label><textarea id="a" name="about" maxlength="1000"></textarea><label for="f">Song, sound, MIDI or preset</label><input id="f" type="file" name="file" accept="${KINDS.map(k => '.' + k).join(',')}"><label for="l">Or a link in your own cloud</label><input id="l" type="url" name="link" maxlength="500" placeholder="https://"><p><button class="main">Share</button></p><p id="said" class="dim"></p><p class="dim">Shows on your artist page, which everyone sees unless you change that under Account. Kept here up to 2 MB. Bigger sounds get a 15 second preview, made on your computer; the full file stays with you. Share only what is yours to share.</p></form>`, { ...who, script: waves.SCRIPT(FILE) });
  }
  hit = /^\/artist\/([\w-]{10,60})$/.exec(path);
  if (hit) {
    const a = await sql(env, 'SELECT * FROM accounts WHERE id = ?', hit[1]).first();
    if (!a) return go('/community');
    const blocked = await sql(env, 'SELECT 1 FROM blocks WHERE account = ? AND blocked = ?', m.id, a.id).first();
    const foot = a.id === m.id ? '<a class="b" href="/account#page">Edit</a>' : button('/community/block', blocked ? 'Unblock' : 'Block', { who: a.id, on: blocked ? '0' : '1' });
    // A hidden page shows its owner only; others see the name they already saw on posts.
    const shown = a.visible === 1 && a.id !== m.id ? `<section class="box">${title('user', a.artist || 'Member ' + a.id.slice(0, 4))}<p class="dim">This page is hidden.</p>${foot}</section>` : await artist(env, m, a, foot);
    return shell('Artist', shown, who);
  }
  if (path === '/reports' && m.owner) {
    const rows = await list(sql(env, 'SELECT * FROM reports ORDER BY at LIMIT 100'));
    const bodies = await Promise.all(rows.map(r => sql(env, `SELECT ${r.kind === 'file' ? "title || ' · ' || about" : r.kind === 'post' ? "title || ' · ' || body" : 'body'} AS t FROM ${TABLE[r.kind]} WHERE id = ?`, r.target).first()));
    return shell('Forum', tabs('') + (rows.map((r, i) => `<section class="box k-flag">${title('flag', 'Reported ' + r.kind)}<p class="text">${esc(bodies[i]?.t || 'Gone')}</p><div class="line">${button('/community/judge', 'Hide it', { id: r.id, hide: '1' }, 'bad')}${button('/community/judge', 'Keep it', { id: r.id })}</div></section>`).join('') || '<section class="box">Nothing reported.</section>'), who);
  }
  return go('/community');
}

const ACTIONS = { post, reply, report, block };
export async function route(env, req, url, ops) {
  const api = url.pathname.startsWith('/api/'), m = req.method;
  const s = api ? await ops.session(env, req) : await webSession(env, req);
  const path = url.pathname.replace(/^(\/api)?\/community\/?/, ''), file = /^(file|preview)\/([\w-]{10,40})$/.exec(path);
  const inside = s && (await member(env, s.account)).in;
  if (!inside && !api && m === 'GET') {
    const v = await visitor(env, path);
    if (v?.page) return v.page;
    if (v?.file) return download(env, req, '', v.file[2], v.file[1] === 'preview');
  }
  if (!s) return api ? json({ error: 'Signed out' }, 401) : go('/account');
  if (!api && m === 'POST' && req.headers.get('origin') !== ops.origin) return page('Not saved', '<p>Go back and try again.</p>', { status: 403 });
  const me = await member(env, s.account);
  if (!me.in) return api ? json({ error: 'The community is not open yet' }, 403) : page('Not open yet', '<p class="q">The community opens later.</p><a class="b" href="/account">Your account</a>', { status: 403 });
  if (m !== 'GET' && !await ops.limit()) return api ? json({ error: 'Too many requests' }, 429) : page('Too many tries', '<p>Wait a minute.</p>', { status: 429 });
  if (file && m === 'GET') return download(env, req, me.id, file[2], file[1] === 'preview');
  if (path === 'send' || path.startsWith('send/')) {
    const owners = addresses(env.OWNER_EMAIL), answer = await direct.handle(env, me.id, owners, path, req, url, ops.input);
    if (answer) return answer;
    if (!api && m === 'GET' && path === 'send') return direct.view(env, me.id, owners, { community: true });
    return json({ error: 'Not found' }, 404);
  }
  if (api && m === 'GET') {
    if (path === 'rooms') return json({ rooms: Object.entries(ROOMS).map(([id, [name]]) => ({ id, name })), owner: me.owner, me: me.id });
    if (path === 'posts') return json({ posts: await posts(env, me.id, url.searchParams.get('room')) });
    if (path === 'post') { const t = await thread(env, me.id, url.searchParams.get('id') || ''); return t ? json(t) : json({ error: 'Not found' }, 404); }
    if (path === 'music') return json({ items: await items(env, me.id, '', +url.searchParams.get('before') || 0) });
    return json({ error: 'Not found' }, 404);
  }
  if (m !== 'POST') return view(env, me, url);
  if (path === 'share') {
    const form = await req.formData().catch(() => new FormData()), r = await share(env, me.id, form);
    return api ? json(r, r.error ? 400 : 200) : go('/community/music?' + (r.error ? 'error=' + code(r.error) : 'said=shared'));
  }
  const b = await ops.input(req, 24000);
  if (path === 'judge') { await judge(env, me, b); return api ? json({ ok: true }) : go('/community/reports'); }
  const act = path === 'remove' ? () => remove(env, me, b) : ACTIONS[path] && (() => ACTIONS[path](env, me.id, b));
  if (!act) return api ? json({ error: 'Not found' }, 404) : go('/community');
  const r = await act();
  if (api) return json(r, r.error ? 400 : 200);
  if (r.error) return go('/community?error=' + code(r.error));
  if (path === 'post') return go('/community/post/' + r.id);
  if (path === 'reply') return go('/community/post/' + encodeURIComponent(str(b.post, 40)));
  return go('/community?said=' + ({ report: 'sent', block: 'blocked' }[path] || ''));
}
