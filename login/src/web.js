// Signing in on the website, and the account page. Same accounts, same sessions table as the app: a browser
// is one more "computer", so it shows in the list and "sign out everywhere" reaches it.
import { DAY, HOUR, MIN, allow, esc, json, page, random, sha, sql, str } from './util.js';
import * as passkey from './passkey.js';
import { SERVICES, ready } from './services.js';
import { saveNews } from './account-data.js';
import { HEADERS, button, shell, title } from './shell.js';
import * as community from './community.js';
import { inside } from './brands.js';

const SESSION = '__Host-fs', PENDING = '__Host-fw', KEEP = 90 * DAY;
// 'side' (menu on the left), 'cards' or 'list': the Online Builder's question AL.
const LAYOUT = 'side';
const read = (req, name) => new RegExp('(?:^|;\\s*)' + name + '=([\\w-]{43})(?:;|$)').exec(req.headers.get('cookie') || '')?.[1];
const cookie = (name, value, life) => `${name}=${value}; Path=/; Secure; HttpOnly; SameSite=Lax; Max-Age=${life / 1000}`;
export const go = (to, cookies = []) => {
  const res = new Response(null, { status: 303, headers: { ...HEADERS, location: to, 'cache-control': 'no-store' } });
  for (const c of cookies) res.headers.append('set-cookie', c);
  return res;
};
const browser = req => {
  const ua = req.headers.get('user-agent') || '';
  const app = /Edg\//.test(ua) ? 'Edge' : /Firefox\//.test(ua) ? 'Firefox' : /Chrome\//.test(ua) ? 'Chrome' : /Safari\//.test(ua) ? 'Safari' : 'Browser';
  const on = /iPhone|iPad/.test(ua) ? 'iPhone or iPad' : /Android/.test(ua) ? 'Android' : /Mac OS/.test(ua) ? 'Mac' : /Windows/.test(ua) ? 'Windows' : /Linux/.test(ua) ? 'Linux' : '';
  return on ? `${app} on ${on}` : app;
};

export async function webSession(env, req) {
  const k = read(req, SESSION); if (!k) return null;
  const now = Date.now(), s = await sql(env, 'SELECT * FROM sessions WHERE key = ? AND seen > ?', await sha(k), now - KEEP).first();
  if (s && now - s.seen >= DAY) await sql(env, 'UPDATE sessions SET seen = ? WHERE key = ?', now, s.key).run();
  return s;
}

// Did this browser start that sign-in?
export async function ours(env, req, r) {
  const k = read(req, PENDING);
  return !!(k && r?.web && r.web === await sha(k));
}

// A sign-in this browser started has been approved: give it its session.
export async function webIn(env, req, id, tell) {
  const r = await sql(env, 'SELECT * FROM requests WHERE id = ? AND until > ? AND approved IS NOT NULL', id, Date.now()).first();
  if (!await ours(env, req, r)) return null;
  const done = () => [sql(env, 'DELETE FROM signin_mail WHERE request = ?', r.id), sql(env, 'DELETE FROM requests WHERE id = ?', r.id)];
  if (r.adding) { await env.DB.batch(done()); return go('/account?said=added', [cookie(PENDING, '', 0)]); }
  const key = random(), hash = await sha(key), now = Date.now();
  const [made] = await env.DB.batch([
    sql(env, `INSERT INTO sessions (key, account, computer, at, seen) SELECT ?1, a.id, r.computer, ?2, ?2
      FROM requests r JOIN accounts a ON a.id = r.approved WHERE r.id = ?3`, hash, now, r.id),
    sql(env, 'INSERT INTO signins (account, at, method, computer) VALUES (?,?,?,?)', r.approved, now, r.method, r.computer),
    sql(env, 'UPDATE accounts SET last_seen = ? WHERE id = ?', now, r.approved),
    ...done()
  ]);
  if (!made.meta.changes) return null;
  const email = (await sql(env, 'SELECT email FROM accounts WHERE id = ?', r.approved).first())?.email || '';
  await tell(env, req, r.approved, email, r.computer, hash).catch(e => console.warn('tell', e.message));
  return go('/account', [cookie(SESSION, key, KEEP), cookie(PENDING, '', 0)]);
}

// A new sign-in for this browser, kept while it lasts so a reload does not start another.
export async function begin(env, req, adding = null) {
  const now = Date.now(), old = read(req, PENDING);
  if (old && !adding) {
    const r = await sql(env, 'SELECT id FROM requests WHERE web = ? AND until > ? AND approved IS NULL AND adding IS NULL', await sha(old), now).first();
    // The stored id is a hash; the page needs the id itself, kept beside the secret.
    const id = r && await idOf(old); if (id && await sha(id) === r.id) return { id, cookies: [] };
  }
  if (!await allow(env, 'web:' + (req.headers.get('cf-connecting-ip') || 'local'), 40, HOUR)) return null;
  const secret = random(), id = await idOf(secret);
  await sql(env, 'INSERT INTO requests (id, wait, number, computer, until, adding, web) VALUES (?,?,?,?,?,?,?)',
    await sha(id), await sha(random()), '', browser(req), now + 15 * MIN, adding, await sha(secret)).run();
  return { id, cookies: [cookie(PENDING, secret, 15 * MIN)] };
}
const idOf = secret => sha('id:' + secret);

// ---- the account page ----

const SAID = { added: 'Way in added.', saved: 'Saved.', taken: 'Name is taken.', short: 'Name needs 2 to 40 characters.', slow: 'Too many changes. Try tomorrow.', confirm: 'Type the words shown to delete your account.', out: 'Signed out there.', invited: 'Invited. They can enter once they sign in with that address.' };
const date = at => at ? new Date(at).toISOString().slice(0, 10) : '';

async function view(env, s, said) {
  const [a, w, c, p] = await env.DB.batch([
    sql(env, 'SELECT * FROM accounts WHERE id = ?', s.account),
    sql(env, 'SELECT provider, at FROM ways WHERE account = ?', s.account),
    sql(env, 'SELECT key, computer, seen FROM sessions WHERE account = ? ORDER BY seen DESC', s.account),
    sql(env, 'SELECT at FROM passkeys WHERE account = ?', s.account)
  ]);
  const me = a.results[0]; if (!me) return go('/account', [cookie(SESSION, '', 0)]);
  const m = await community.member(env, s.account);
  const ticket = random();
  await sql(env, "INSERT INTO tickets (key, request, kind, subject, until) VALUES (?,?,'enrol',?,?)", await sha(ticket), 'web-' + s.account, s.account, Date.now() + 15 * MIN).run();
  const name = { mail: 'Email', passkey: 'Passkey', computer: 'A signed-in computer', ...Object.fromEntries(Object.entries(SERVICES).map(([k, v]) => [k, v.name])) };
  const have = new Set(w.results.map(x => x.provider));
  const parts = [
    ['name', 'Artist name', 'user', `<form method="post" action="/account/artist" class="line"><input name="name" maxlength="40" aria-label="Artist name" value="${esc(me.artist || '')}" placeholder="Your artist name"><button class="main">Reserve</button></form><p class="dim">Anyone may use any name. Reserving one makes it yours alone.</p>`],
    ['page', 'Artist page', 'eye', `<form method="post" action="/account/profile"><label for="bio">About you</label><textarea id="bio" name="bio" maxlength="600">${esc(me.bio || '')}</textarea><label for="skills">Available for</label><input id="skills" name="skills" maxlength="120" value="${esc(me.skills || '')}" placeholder="Vocals, mixing, feedback"><label for="credits">Credits: songs you helped on</label><textarea id="credits" name="credits" maxlength="1000">${esc(me.credits || '')}</textarea><label for="studio">Your studio: gear and plug-ins</label><textarea id="studio" name="studio" maxlength="600">${esc(me.studio || '')}</textarea><label for="visible">Who sees your page</label><select id="visible" name="visible">${[['3', 'Everyone, also without an account'], ['2', 'Members only'], ['1', 'Hidden']].map(([v, t]) => `<option value="${v}"${String(me.visible || 3) === v ? ' selected' : ''}>${t}</option>`).join('')}</select><p><button>Save</button></p></form>${m.in ? `<p><a href="/community/artist/${esc(me.id)}">See your page</a> <span class="dim">It shows your songs and sounds too.</span></p>` : '<p class="dim">Your page appears once you are in the community.</p>'}`],
    ['ways', 'Ways in', 'key', `<p class="dim">${esc(me.email || 'No email on this account')}</p>${w.results.map(x => `<div class="row"><span>${esc(name[x.provider] || x.provider)}</span><span class="dim">since ${date(x.at)}</span></div>`).join('')}<div class="row"><span>Passkeys: ${p.results.length}</span></div><div class="ways"><button class="by passkey" id="pk" data-make="1" data-t="${ticket}">${inside('passkey', 'Add a passkey')}</button>${ready(env).filter(x => !have.has(x)).map(x => `<form method="post" action="/account/add"><input type="hidden" name="way" value="${x}"><button class="by ${x}">${inside(x, (x === 'microsoft' ? 'Sign in with ' : 'Continue with ') + SERVICES[x].name)}</button></form>`).join('')}</div><p id="said" class="dim"></p>`],
    ['computers', 'Computers and browsers', 'app', c.results.map(x => `<div class="row"><span>${esc(x.computer)}${x.key === s.key ? ' <span class="tag">this one</span>' : ''}<br><span class="dim">last used ${date(x.seen)}</span></span>${button('/account/signout', 'Sign out', { at: x.key })}</div>`).join('') + button('/account/signout-all', 'Sign out everywhere')],
    ['news', 'News by email', 'mail', me.email ? `<form method="post" action="/account/news"><label><input type="checkbox" name="news" value="yes"${me.news_at ? ' checked' : ''}> Email me Fortuan news</label><button>Save</button></form>` : '<p class="dim">Needs an email address.</p>'],
    ...(m.in ? [['community', 'Community', 'people', `<p><a href="/community">Open the forum</a> · <a href="/community/music">Music and sounds</a></p>${m.owner ? `<form method="post" action="/account/invite" class="line"><input type="email" name="email" placeholder="Email to invite" aria-label="Email to invite" required><button>Invite</button></form><p class="dim">Only you and the people you invite can enter.</p><p class="dim">Shared files: ${((await community.used(env)) / 1e6).toFixed(1)} of ${community.total(env) / 1e6} MB. Sharing pauses when full.</p>` : ''}`]] : []),
    ['data', 'Your data', 'disk', `<p><a class="b" href="/account/data">Download everything kept about you</a></p><form method="post" action="/account/delete"><label for="sure">Type DELETE to remove your account, its posts and shared files</label><div class="line"><input id="sure" name="sure" autocomplete="off"><button class="bad">Delete account</button></div></form><p class="dim">Your songs on your computers are not touched.</p>`]
  ];
  const box = ([id, label, icon, body]) => `<section class="box" id="${id}">${title(icon, label)}${body}</section>`;
  // Side menu: one section shown at a time.
  const body = LAYOUT === 'side' ? `<div class="side one"><nav>${parts.map(x => `<a href="#${x[0]}">${x[1]}</a>`).join('')}</nav><div>${parts.map(box).join('')}</div></div>`
    : LAYOUT === 'cards' ? `<div class="cards">${parts.map(box).join('')}</div>` : parts.map(box).join('');
  return shell('Account', body, { who: me.artist || me.email || '', community: m.in, said: SAID[said] || '', script: passkey.SCRIPT });
}

// Everything under /account. ops: what worker.js already does for the app.
export async function web(env, req, url, ops) {
  const path = url.pathname, m = req.method;
  if (m === 'POST' && req.headers.get('origin') !== ops.origin) return page('Not saved', '<p><a href="/account">Open your account</a> and try again.</p>', { status: 403 });
  const s = await webSession(env, req);
  if (!s) {
    if (m !== 'GET' || path !== '/account') return go('/account');
    const b = await begin(env, req); if (!b) return page('Too many tries', '<p>Try again in an hour.</p>', { status: 429 });
    const res = await ops.chooser(env, b.id);
    for (const c of b.cookies) res.headers.append('set-cookie', c);
    return res;
  }
  if (m === 'GET' && path === '/account') return view(env, s, url.searchParams.get('said'));
  if (m === 'GET' && path === '/account/data') {
    const q = t => sql(env, `SELECT * FROM ${t} WHERE account = ?`, s.account);
    const [a, ways, computers, signins] = await env.DB.batch([
      sql(env, 'SELECT email, at, name, artist, bio, skills, credits, studio, visible, news_at, country, version, system, last_seen FROM accounts WHERE id = ?', s.account),
      q('ways'), sql(env, 'SELECT computer, at, seen FROM sessions WHERE account = ?', s.account), q('signins')]);
    const res = json({ account: a.results[0], ways: ways.results, computers: computers.results, signins: signins.results, community: await community.mine(env, s.account) });
    res.headers.set('content-disposition', 'attachment; filename="fortuan-account.json"');
    return res;
  }
  if (m !== 'POST') return go('/account');
  const b = await ops.input(req);
  if (path === '/account/artist') {
    const r = await ops.reserve(env, s, b);
    return go('/account?said=' + ({ 200: 'saved', 409: 'taken', 429: 'slow' }[r.status] || 'short'));
  }
  if (path === '/account/profile') {
    await sql(env, 'UPDATE accounts SET bio = ?, skills = ?, credits = ?, studio = ?, visible = ? WHERE id = ?', text(b.bio, 600), str(b.skills, 120), text(b.credits, 1000), text(b.studio, 600), ['1', '2', '3'].includes(b.visible) ? +b.visible : 3, s.account).run();
    return go('/account?said=saved#page');
  }
  if (path === '/account/news') { await saveNews(env, s.account, b.news === 'yes'); return go('/account?said=saved'); }
  if (path === '/account/add' && ready(env).includes(b.way)) {
    const n = await begin(env, req, s.account); if (!n) return go('/account?said=slow');
    return go(`/auth/${b.way}?r=${n.id}`, n.cookies);
  }
  if (path === '/account/signout') {
    await sql(env, 'DELETE FROM sessions WHERE key = ? AND account = ?', str(b.at, 60), s.account).run();
    return b.at === s.key ? go('/account', [cookie(SESSION, '', 0)]) : go('/account?said=out');
  }
  if (path === '/account/signout-all') { await ops.signOutAll(env, s.account); return go('/account', [cookie(SESSION, '', 0)]); }
  if (path === '/account/invite') {
    if (!await community.invite(env, s.account, b.email)) return go('/account');
    return go('/account?said=invited');
  }
  if (path === '/account/delete') {
    if (b.sure !== 'DELETE') return go('/account?said=confirm');
    await ops.remove(env, s.account);
    return go('/account', [cookie(SESSION, '', 0)]);
  }
  return go('/account');
}
export const text = (v, max) => typeof v === 'string' ? v.replace(/\r\n?/g, '\n').replace(/[\u0000-\u0008\u000b-\u001f\u007f-\u009f\u202a-\u202e\u2066-\u2069]/g, '').trim().slice(0, max) : '';
