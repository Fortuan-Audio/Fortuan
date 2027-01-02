import { DAY, HOUR, MIN, addresses, allow, esc, json, page, random, sha, sql, str } from './util.js';
import { send, state, used } from './mail.js';
import { SERVICES } from './services.js';
import { used as verifyPasskey, SCRIPT as PASSKEY_SCRIPT } from './passkey.js';
import { NEWS_NOTICE, UTC_DAY, unsubscribeLink, versionParts } from './account-data.js';
import { dashboard } from './users-page.js';

export const PRIVATE = { 'x-robots-tag': 'noindex, nofollow, noarchive', 'referrer-policy': 'same-origin' };
const PROOF = '__Host-fortuan-owner-proof', SESSION = '__Host-fortuan-owner';
const signedFor = 30 * MIN, proofFor = 10 * MIN;
const readCookie = (req, name) => new RegExp('(?:^|;\\s*)' + name + '=([\\w-]{43})(?:;|$)').exec(req.headers.get('cookie') || '')?.[1];
const cookie = (name, value, life) => `${name}=${value}; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age=${life / 1000}`;
const view = (title, body, status = 200, options = {}) => page(title, body, { ...options, status, privatePage: true, headers: { ...PRIVATE, ...options.headers } });
const api = (data, status = 200) => {
  const res = json(data, status);
  res.headers.set('x-robots-tag', PRIVATE['x-robots-tag']);
  return res;
};
const redirect = (to, cookies = []) => {
  const response = new Response(null, { status: 303, headers: { ...PRIVATE, location: to, 'cache-control': 'no-store', 'referrer-policy': 'no-referrer' } });
  for (const value of cookies) response.headers.append('set-cookie', value);
  return response;
};

// Enough to know which inbox to open, not enough to learn the address.
const masked = email => email[0] + '…' + email.slice(email.indexOf('@'));
const among = list => 'a.email IN (' + list.map(() => '?').join(',') + ')';
const hasPasskey = async (env, owners) => !!await sql(env, `SELECT 1 FROM passkeys p JOIN accounts a ON a.id = p.account WHERE ${among(owners)}`, ...owners).first();

// The passkey button shows only when the owner has one, so nobody is sent to a phone that holds nothing.
const signIn = (message = '', { code = false, status = 200, headers, passkey = false } = {}) => {
  const body = `${message ? `<p role="status">${esc(message)}</p>` : ''}
    <form method="post" action="/users/mail"><button>Send owner code</button></form>
    ${code ? '<form method="post" action="/users/code"><label for="code">Six-digit code</label><input id="code" name="code" inputmode="numeric" autocomplete="one-time-code" pattern="[0-9]{6}" maxlength="6" required autofocus><button class="main">Sign in</button></form>' : ''}
    ${passkey ? '<button id="pk">Use passkey</button><p id="said" class="q" role="status"></p>' : ''}`;
  const script = !passkey ? '' : PASSKEY_SCRIPT.replace('/passkey/challenge', '/users/challenge').replace('/passkey/use', '/users/passkey')
    .replace("userVerification:'preferred'}});", "userVerification:'required'}});");
  return view('Owner Sign-in', body, status, { script, headers });
};

async function active(env, req, email) {
  const token = readCookie(req, SESSION);
  return token && sql(env, 'SELECT key FROM owner_sessions WHERE key = ? AND email = ? AND until > ?', await sha(token), email, Date.now()).first();
}

async function begin(env, req, owners, mail) {
  const email = owners[0], known = await hasPasskey(env, owners);
  // Rate-limit by purpose and owner, with no network address in owner proof storage.
  if (!await allow(env, `owner-${mail ? 'code' : 'passkey'}:${email}`, mail ? 4 : 30, HOUR))
    return mail ? signIn(known ? 'Too many codes sent. Use a passkey or wait an hour.' : 'Too many codes sent. Wait an hour.', { code: !!readCookie(req, PROOF), status: 429, passkey: known }) : api({ error: 'Too many passkey attempts. Try again later.' }, 429);
  const token = random(), key = await sha(token), challenge = mail ? null : random();
  const code = mail ? String(crypto.getRandomValues(new Uint32Array(1))[0] % 1000000).padStart(6, '0') : null;
  await sql(env, 'INSERT INTO owner_proofs (key, email, challenge, code, until) VALUES (?,?,?,?,?)',
    key, email, challenge, code ? await sha(token + ':' + code) : null, Date.now() + proofFor).run();
  const headers = { 'set-cookie': cookie(PROOF, token, proofFor) };
  if (!mail) {
    const response = api({ challenge });
    response.headers.set('set-cookie', headers['set-cookie']);
    return response;
  }
  const text = `Owner sign-in code: ${code}\n\nIt expires in 10 minutes.`;
  // The same code to every owner address: whichever inbox is at hand works.
  let sent = false;
  for (const to of owners) if (await send(env, { to, subject: 'Fortuan owner sign-in', text, html: `<p>${esc(text)}</p>` })) sent = true;
  if (!sent) return signIn(known ? 'Code did not go out. Try again or use a passkey.' : 'Code did not go out. Try again.', { status: 503, passkey: known });
  // A page of its own: a reload or a way back shows the code field again and sends no second mail.
  return redirect('/users?code=sent', [headers['set-cookie']]);
}

async function finish(env, req, owners, body, origin, mail) {
  const email = owners[0], token = readCookie(req, PROOF), now = Date.now(), key = token && await sha(token);
  const known = await hasPasskey(env, owners);
  const fail = (message, status = 401) => mail ? signIn(message, { code: !!token, status, passkey: known }) : api({ error: message }, status);
  if (!key) return fail('Start owner sign-in again.');
  if (mail && !/^\d{6}$/.test(String(body.code || ''))) return fail('Enter all six digits.', 400);
  const proof = await sql(env, `UPDATE owner_proofs SET tries = tries + 1
    WHERE key = ? AND email = ? AND until > ? AND tries < ? AND ${mail ? 'code' : 'challenge'} IS NOT NULL RETURNING *`,
    key, email, now, mail ? 5 : 1).first();
  if (!proof) return fail('Sign-in expired. Start again.');
  if (mail) {
    if (await sha(token + ':' + body.code) !== proof.code) return fail('Wrong code. Check owner inbox.');
  } else {
    const k = await sql(env, 'SELECT p.* FROM passkeys p JOIN accounts a ON a.id = p.account WHERE p.id = ? AND ' + among(owners), str(body.id, 400), ...owners).first();
    try {
      if (!k) return fail('Use a passkey from the owner account.');
      await verifyPasskey(body, k, proof.challenge, origin, { verifyUser: true });
    } catch { return fail('Owner passkey could not be verified.'); }
  }
  if (!(await sql(env, 'DELETE FROM owner_proofs WHERE key = ? AND until > ? RETURNING key', key, Date.now()).first()))
    return fail('Sign-in expired. Start again.');
  const session = random();
  await sql(env, 'INSERT INTO owner_sessions (key, email, until) VALUES (?,?,?)', await sha(session), email, Date.now() + signedFor).run();
  const cookies = [cookie(SESSION, session, signedFor), cookie(PROOF, '', 0)];
  if (mail) return redirect('/users', cookies);
  const res = api({ next: '/users' });
  for (const value of cookies) res.headers.append('set-cookie', value);
  return res;
}

const weekStart = now => {
  const date = new Date(now);
  return Date.UTC(date.getUTCFullYear(), date.getUTCMonth(), date.getUTCDate() - (date.getUTCDay() + 6) % 7);
};
const method = name => ({ mail: 'Email', passkey: 'Passkey', computer: 'Signed-in computer' })[name] || SERVICES[name]?.name || 'Unknown';
const older = (value, threshold) => {
  const parts = versionParts(value), newer = versionParts(threshold);
  if (!parts || !newer) return false;
  for (let i = 0; i < 4; i++) {
    const delta = (parts[i] || 0) - (newer[i] || 0);
    if (delta) return delta < 0;
  }
  return false;
};

async function overview(env) {
  const now = Date.now();
  const [accounts, recent, attempts, counts, journal] = await env.DB.batch([
    sql(env, `SELECT a.*, (SELECT MAX(at) FROM signins WHERE account = a.id) AS last_in
      FROM accounts a ORDER BY at DESC, id`),
    sql(env, `SELECT s.at, a.email, s.method, s.computer FROM signins s
      JOIN accounts a ON a.id = s.account WHERE s.at >= ? ORDER BY s.at DESC LIMIT 10`, now - 30 * DAY),
    sql(env, `SELECT sm.*, r.computer, r.until, s.state
      FROM signin_mail sm LEFT JOIN requests r ON r.id = sm.request AND r.approved IS NULL
      LEFT JOIN sends s ON s.id = (SELECT id FROM sends WHERE request = sm.request AND at >= sm.at ORDER BY at DESC, rowid DESC LIMIT 1)
      WHERE sm.at >= ? ORDER BY sm.at DESC, sm.request`, now - DAY),
    sql(env, 'SELECT day, total FROM daily_runs ORDER BY day DESC LIMIT 7'),
    sql(env, 'SELECT at, action, result FROM owner_actions ORDER BY at DESC, rowid DESC LIMIT 10')
  ]);
  const latest = new Map(), pending = new Map();
  for (const attempt of attempts.results) {
    if (!latest.has(attempt.email)) latest.set(attempt.email, attempt);
    if (attempt.until > now && !pending.has(attempt.email)) pending.set(attempt.email, attempt);
  }
  const addressBook = new Set(accounts.results.map(a => a.email));
  const rows = accounts.results.map(a => {
    const attempt = latest.get(a.email);
    const flags = [];
    if (attempt?.state === 'bounced' && attempt.at >= (a.last_in || a.last_seen || 0)) flags.push('Bounced');
    if (!a.last_seen) flags.push(a.joined_by ? 'Never got in' : 'No sign-in recorded');
    if (older(a.version, env.CURRENT_VERSION)) flags.push('Old version');
    if (a.last_seen && a.last_seen < now - 7 * DAY) flags.push('Quiet');
    return { ...a, flags, pending: pending.get(a.email)?.request, joined_by: method(a.joined_by) };
  });
  const prospects = [...latest.values()].filter(a => !addressBook.has(a.email) && (a.state === 'bounced' || now - a.at >= 15 * MIN))
    .map(a => {
      const request = pending.get(a.email)?.request;
      return { id: request || a.request, email: a.email, flags: a.state === 'bounced' ? ['Bounced', 'Never got in'] : ['Never got in'], pending: request, attempt: true };
    });
  return {
    rows, help: [...rows.filter(a => a.flags.length), ...prospects],
    recent: recent.results.map(a => ({ ...a, method: method(a.method) })),
    joined: rows.slice(0, 10), counts: counts.results, journal: journal.results,
    week: rows.filter(a => a.at >= weekStart(now)).length,
    active: rows.filter(a => a.last_seen >= now - 7 * DAY).length,
    countries: new Set(rows.map(a => a.country).filter(Boolean)).size, today: UTC_DAY(),
    countEnabled: env.DAILY_COUNT === '1', version: versionParts(env.CURRENT_VERSION) ? env.CURRENT_VERSION : ''
  };
}

const log = (env, action, target, result) => sql(env, 'INSERT INTO owner_actions (at, action, target, result) VALUES (?,?,?,?)', Date.now(), action, target, result);
const actions = { resend: 'Resend sign-in mail', signout: 'Sign out all', export: 'Export data', delete: 'Delete account', write: 'Write to them' };

async function exportData(env, a) {
  const [, ways, computers, passkeys, signins, attempts, actionsTaken] = await env.DB.batch([
    log(env, actions.export, a.id, 'Exported'),
    sql(env, 'SELECT provider, at FROM ways WHERE account = ?', a.id),
    sql(env, 'SELECT computer, at, seen FROM sessions WHERE account = ?', a.id),
    sql(env, 'SELECT at FROM passkeys WHERE account = ?', a.id),
    sql(env, 'SELECT computer, method, at FROM signins WHERE account = ? ORDER BY at DESC', a.id),
    sql(env, `SELECT m.at, s.state FROM signin_mail m LEFT JOIN sends s ON s.id =
      (SELECT id FROM sends WHERE request = m.request AND at >= m.at ORDER BY at DESC, rowid DESC LIMIT 1)
      WHERE m.email = ? ORDER BY m.at DESC`, a.email),
    sql(env, 'SELECT at, action, result FROM owner_actions WHERE target = ? ORDER BY at DESC', a.id)
  ]);
  const { id, ...account } = a;
  const response = api({ account, ways: ways.results, computers: computers.results, passkeys: passkeys.results, signins: signins.results, mail: attempts.results, ownerActions: actionsTaken.results });
  response.headers.set('content-disposition', 'attachment; filename="fortuan-account.json"');
  return response;
}

async function action(env, req, b, ops, owners) {
  if (!Object.hasOwn(actions, b.action)) return view('Action Unavailable', '<p>Choose an action on the Users page.</p>', 400);
  const id = str(b.id, 64), a = await sql(env, 'SELECT * FROM accounts WHERE id = ?', id).first();
  const back = '/users?person=' + encodeURIComponent(id);
  const answer = (message, status = 200, values = {}) => showUsers(env, id, { message, values, status });
  if (b.action === 'resend') {
    const request = str(b.request, 64);
    const attempt = await sql(env, 'SELECT email FROM signin_mail WHERE request = ? AND at > ?', request, Date.now() - DAY).first();
    const email = a?.email || (!a && id === request ? attempt?.email : null);
    if (!email || email !== attempt?.email) return answer('Start a new sign-in before resending.', 409);
    await log(env, actions.resend, id, 'Requested').run();
    const error = await ops.resend(env, req, email, request);
    await log(env, actions.resend, id, error ? 'Failed' : 'Sent').run();
    return answer(error || 'Sign-in mail sent.', error ? 409 : 200);
  }
  if (!a) return answer('Account is gone.', 404);
  if (b.action === 'export') return exportData(env, a);
  if (b.action === 'signout') {
    await ops.signOutAll(env, id, log(env, actions.signout, id, 'Signed out'));
    return owners.includes(a.email) ? redirect('/users', [cookie(SESSION, '', 0)]) : answer('All server sessions signed out.');
  }
  if (b.action === 'delete') {
    if (owners.includes(a.email)) return answer('Keep the owner account for access to Users.', 409);
    if (b.confirm !== (a.email || 'DELETE')) return answer('Type the account email or confirmation word shown.', 400);
    await ops.remove(env, id, log(env, actions.delete, null, 'Deleted'));
    return showUsers(env, '', { message: 'Account deleted.' });
  }
  const subject = str(b.subject, 121), body = typeof b.message === 'string' ? b.message.trim() : '';
  if (!subject || subject.length > 120 || !body || body.length > 2500)
    return answer('Enter a subject (up to 120 characters) and a message (up to 2,500).', 400, { subject, body });
  if (!a.email || !a.news_at || a.news_notice !== NEWS_NOTICE) return answer('This account has not opted in to news.', 409);
  if (!await allow(env, 'news:' + id, 1, MIN) || used(await state(env)) >= 0.7)
    return answer('Mail is busy. Try again later.', 429, { subject, body });
  await log(env, actions.write, id, 'Requested').run();
  const path = await unsubscribeLink(env, a);
  if (!path) {
    await log(env, actions.write, id, 'Consent withdrawn').run();
    return answer('This account has turned off news mail.', 409);
  }
  const url = ops.origin + path;
  const sent = await send(env, { to: a.email, subject, text: `${body}\n\nFortuan news · Unsubscribe: ${url}`,
    html: `<p>${esc(body).replace(/\r?\n/g, '<br>')}</p><p>Fortuan news · <a href="${esc(url)}">Unsubscribe</a></p>` });
  await log(env, actions.write, id, sent ? 'Sent' : 'Failed').run();
  return sent ? redirect(back + '&sent=1') : answer('News mail did not go out.', 503, { subject, body });
}

// A ticket to save the owner's first passkey. The owner has just proved the address, so it gets an account.
async function ownerEnrol(env, email) {
  const now = Date.now();
  await sql(env, 'INSERT INTO accounts (id, email, at, joined_by, last_seen) VALUES (?,?,?,?,?) ON CONFLICT(email) DO NOTHING', crypto.randomUUID(), email, now, 'mail', now).run();
  const { id } = await sql(env, 'SELECT id FROM accounts WHERE email = ?', email).first();
  const ticket = random();
  await sql(env, "INSERT INTO tickets (key, request, kind, subject, until) VALUES (?,?,'enrol',?,?)", await sha(ticket), 'owner-' + id, id, now + signedFor).run();
  return ticket;
}

async function showUsers(env, id, options = {}) {
  const owners = addresses(env.OWNER_EMAIL);
  const enrol = await hasPasskey(env, owners) ? '' : await ownerEnrol(env, owners[0]);
  const data = await overview(env);
  return dashboard(data, id, { ...options, owners, enrol, headers: PRIVATE });
}

export async function users(env, req, url, ops) {
  const owners = addresses(env.OWNER_EMAIL), owner = owners[0], path = url.pathname;
  if (!owner || url.origin !== ops.origin) return view('Page Unavailable', '', 404);
  if (req.method === 'POST' && req.headers.get('origin') !== ops.origin)
    return view('Request Refused', '<p>Open Users and try again.</p>', 403);
  if (req.method === 'POST') {
    if (env.LIMIT && !(await env.LIMIT.limit({ key: 'fortuan-users' })).success)
      return api({ error: 'Too many requests. Wait a minute.' }, 429);
    if (path === '/users/mail' || path === '/users/challenge') return begin(env, req, owners, path.endsWith('/mail'));
    if (path === '/users/code' || path === '/users/passkey')
      return finish(env, req, owners, await ops.input(req), ops.origin, path.endsWith('/code'));
  }
  const session = await active(env, req, owner);
  if (!session) {
    const code = !!readCookie(req, PROOF);
    const sent = code && url.searchParams.get('code') === 'sent';
    return signIn(sent ? `Code sent to ${owners.map(masked).join(', ')}. It works for 10 minutes.` : '', { code, status: 401, passkey: await hasPasskey(env, owners) });
  }
  if (req.method === 'GET' && path === '/users')
    return showUsers(env, str(url.searchParams.get('person'), 64), { message: url.searchParams.get('sent') === '1' ? 'News mail sent.' : '' });
  if (req.method === 'POST' && path === '/users/logout') {
    await sql(env, 'DELETE FROM owner_sessions WHERE key = ?', session.key).run();
    return redirect('/users', [cookie(SESSION, '', 0)]);
  }
  if (req.method === 'POST' && path === '/users/action') return action(env, req, await ops.input(req, 25000), ops, owners);
  return view('Page Unavailable', '', 404);
}
