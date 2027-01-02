import test, { after, beforeEach } from 'node:test'; import assert from 'node:assert/strict'; import { readFileSync, readdirSync } from 'node:fs'; import { fileURLToPath } from 'node:url';
import { createHash, createHmac, generateKeyPairSync, sign } from 'node:crypto';
import worker from '../src/worker.js';
import { send, state, judge, SERVICES } from '../src/mail.js';

// The same tests run on a local D1 and, with STORE=sqlite, on the other host's store.
let DB;
// AbortSignal.timeout alone does not keep Node running; the local D1 does, plain SQLite does not.
const alive = setInterval(() => {}, 1000); after(() => clearInterval(alive));
if (process.env.STORE === 'sqlite') DB = (await import('../src/sqlite.js')).open(':memory:');
else {
  process.env.CLOUDFLARE_CF_FETCH_ENABLED = 'false'; process.env.WRANGLER_SEND_METRICS = 'false';
  const { getPlatformProxy } = await import('wrangler');
  const proxy = await getPlatformProxy({ configPath: fileURLToPath(new URL('../wrangler.jsonc', import.meta.url)), persist: false, remoteBindings: false });
  after(() => proxy.dispose());
  DB = proxy.env.DB;
  for (const f of readdirSync(new URL('../migrations/', import.meta.url)).sort())
    for (const s of readFileSync(new URL('../migrations/' + f, import.meta.url), 'utf8').replace(/--.*$/gm, '').split(';')) if (s.trim()) await DB.prepare(s).run();
}
const q = (s, ...v) => DB.prepare(s).bind(...v);

// Stand-ins for every outside service.
let mails = [], down = {}, people = {}, jwt = {}, appleSent;
const HOSTS = { 'api.resend.com': 'resend', 'api.mailjet.com': 'mailjet', 'api.smtp2go.com': 'smtp2go', 'api.brevo.com': 'brevo', 'api.ahasend.com': 'ahasend', 'email.eu-central-1.amazonaws.com': 'ses' };
const FETCH = async (url, init) => {
  const h = new URL(url).hostname, mail = HOSTS[h];
  if (mail) {
    if (down[mail] === 'hang') return new Promise((_, no) => init.signal.addEventListener('abort', () => no(new Error('timeout'))));
    if (down[mail]) return new Response('', { status: down[mail] });
    const ref = 'ref-' + mails.length;
    mails.push({ by: mail, body: init.body, ref, sid: JSON.parse(init.body).Messages?.[0].CustomID });
    return Response.json({ id: ref, messageId: ref, MessageId: ref, data: mail === 'ahasend' ? [{ id: ref, status: 'queued' }] : { email_id: ref, succeeded: 1 } });
  }
  if (h === 'appleid.apple.com') appleSent = init.body;
  if (url.endsWith('/token') || url.endsWith('access_token')) return Response.json({ access_token: 'a', id_token: 'x.' + Buffer.from(JSON.stringify(jwt)).toString('base64url') + '.y' });
  if (url.endsWith('/user/emails')) return Response.json(people.emails);
  return Response.json(people.user);
};
const HOOK = 'whsec_' + Buffer.from('resend-secret').toString('base64');
const appleKeys = await crypto.subtle.generateKey({ name: 'ECDSA', namedCurve: 'P-256' }, true, ['sign', 'verify']);
const applePem = `-----BEGIN PRIVATE KEY-----\\n${Buffer.from(await crypto.subtle.exportKey('pkcs8', appleKeys.privateKey)).toString('base64')}\\n-----END PRIVATE KEY-----`;
const ENV = { DB, FETCH, SES_KEY_ID: 'AKID', SES_SECRET: 's', HOOK_KEY: 'hk', RESEND_HOOK: HOOK, AHASEND_HOOK: 'aha-whsec-s', AHASEND_KEY: 'k', AHASEND_ACCOUNT: 'acc', ORIGIN: 'https://id.test', MAIL_FROM: 'Fortuan <signin@id.test>', OWNER_KEY: 'o', RESEND_KEY: 'k', MAILJET_KEY: 'k', MAILJET_SECRET: 's', SMTP2GO_KEY: 'k', BREVO_KEY: 'k',
  ...Object.fromEntries(['GOOGLE', 'MICROSOFT', 'DISCORD'].flatMap(p => [[p + '_ID', 'cid'], [p + '_SECRET', 's']])),
  APPLE_ID: 'cid', APPLE_TEAM: 'TEAM1', APPLE_KEY_ID: 'KEY1', APPLE_KEY: applePem };
beforeEach(async () => { mails = []; down = {}; for (const t of ['accounts', 'ways', 'passkeys', 'sessions', 'requests', 'tickets', 'hits', 'mail', 'sends', 'signin_mail', 'signins', 'owner_proofs', 'owner_sessions', 'owner_actions', 'daily_runs']) await q('DELETE FROM ' + t).run(); });

const call = (method, path, body, headers = {}) => worker.fetch(new Request('https://id.test' + path, { method, body: body && JSON.stringify(body), headers: { ...(body ? { 'content-type': 'application/json' } : {}), ...headers } }), ENV);
const bearer = k => ({ authorization: 'Bearer ' + k });
const start = async (key, computer = 'MacBook') => (await call('POST', '/api/start', { computer }, key ? bearer(key) : {})).json();
const wait = async r => (await call('GET', '/api/wait', null, bearer(r.wait))).json();
const codeIn = m => /ype this code(?: in Fortuan)?: (\d{3}) (\d{3})/.exec(m.body).slice(1).join('');
const enter = (r, code = codeIn(mails.at(-1))) => call('POST', '/api/code', { id: r.id, code });
const ask = (r, email) => call('POST', '/api/mail', { id: r.id, email });
const signIn = async (email = 'a@b.co', key) => { const r = await start(key); await ask(r, email); await enter(r); return wait(r); };
async function oauth(p, r) {
  const go = await call('GET', `/auth/${p}?r=${r.id}`), state = new URL(go.headers.get('location')).searchParams.get('state');
  const back = await call('GET', `/auth/${p}/back?code=c&state=${state}`, null, { cookie: go.headers.get('set-cookie').split(';')[0] });
  return back.status === 303 ? call('POST', back.headers.get('location')) : back;
}
const jwtFor = (sub, more) => jwt = { aud: 'cid', sub, exp: Date.now() / 1000 + 60, ...more };

test('Apple: its answer is posted, with a secret signed for it', async () => {
  const r = await start(), go = await call('GET', `/auth/apple?r=${r.id}`), to = new URL(go.headers.get('location'));
  assert.equal(to.host, 'appleid.apple.com'); assert.equal(to.searchParams.get('response_mode'), 'form_post');
  assert(!to.searchParams.has('code_challenge'));
  const cookie = go.headers.get('set-cookie').split(';')[0]; assert(go.headers.get('set-cookie').includes('SameSite=None'));
  jwtFor('a1', { iss: 'https://appleid.apple.com', email: 'x1@privaterelay.appleid.com', email_verified: 'true' });
  const post = headers => worker.fetch(new Request('https://id.test/auth/apple/back', { method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded', ...headers },
    body: new URLSearchParams({ code: 'c', state: to.searchParams.get('state') }).toString() }), ENV);
  assert.equal((await post({})).status, 410);  // another browser
  assert.equal((await call('GET', '/auth/apple/back?code=c&state=' + to.searchParams.get('state'), null, { cookie })).status, 404);
  const back = await post({ cookie }); assert.equal(back.status, 303);
  await call('POST', back.headers.get('location'));
  assert.equal((await wait(r)).email, 'x1@privaterelay.appleid.com');
  const [head, body, signature] = appleSent.get('client_secret').split('.'), read = t => JSON.parse(Buffer.from(t, 'base64url'));
  assert.deepEqual(read(head), { alg: 'ES256', kid: 'KEY1' }); assert.equal(read(body).iss, 'TEAM1'); assert.equal(read(body).sub, 'cid');
  assert(await crypto.subtle.verify({ name: 'ECDSA', hash: 'SHA-256' }, appleKeys.publicKey, Buffer.from(signature, 'base64url'), Buffer.from(head + '.' + body)));
  assert(!appleSent.has('code_verifier'));
});

test('the code signs in once, with nothing to press in the mail', async () => {
  const r = await start(); await ask(r, 'A@B.co');
  const m = mails.at(-1), code = codeIn(m);
  // No port given: no button to press, only the code.
  assert(!m.body.includes('/o/') && !m.body.includes('<a '));  // only the logo is fetched
  assert.equal((await wait(r)).state, 'waiting');
  assert.equal((await enter(r, `${code.slice(0, 3)} ${code.slice(3)}`)).status, 200);
  assert.equal((await enter(r)).status, 410);
  const s = await wait(r);
  assert.equal(s.state, 'in'); assert.equal(s.email, 'a@b.co');
  assert.equal((await wait(r)).state, 'gone');
  assert.equal((await call('GET', '/api/me', null, bearer(s.key))).status, 200);
});
test('wrong, late and guessed codes get nothing', async () => {
  const r = await start(); await ask(r, 'a@b.co');
  const wrong = String((+codeIn(mails[0]) + 1) % 1e6).padStart(6, '0');
  // Another sign-in's code is no use here.
  const other = await start(); await ask(other, 'c@d.co');
  assert.equal((await enter(r, codeIn(mails[1]) === codeIn(mails[0]) ? wrong : codeIn(mails[1]))).status, 400);
  for (let i = 0; i < 4; i++) assert.equal((await enter(r, wrong)).status, 400);
  assert.equal((await enter(r, codeIn(mails[0]))).status, 429);
  await q('UPDATE tickets SET until = 0').run();
  assert.notEqual((await enter(other, codeIn(mails[1]))).status, 200);
  await q('UPDATE requests SET until = 0').run();
  assert.equal((await wait(r)).state, 'gone');
  assert.equal((await wait({ wait: 'x'.repeat(43) })).state, 'gone');
});
test('the browser page takes the code and offers a passkey without asking for one', async () => {
  const r = await start(), form = body => worker.fetch(new Request('https://id.test' + body[0], { method: 'POST', body: new URLSearchParams(body[1]) }), ENV);
  const asked = await (await form(['/in', { r: r.id, email: 'a@b.co' }])).text();
  assert(asked.includes('autocomplete="one-time-code"'));
  const done = await (await form(['/in/code', { r: r.id, code: codeIn(mails.at(-1)) }])).text();
  assert(done.includes('Go back to Fortuan') && done.includes('(optional)'));
  assert.equal((await wait(r)).state, 'in');
});
test('every mail service failing, one by one and all', async () => {
  const names = SERVICES.map(s => s.name);
  for (let i = 0; i < names.length; i++) {
    down = Object.fromEntries(names.slice(0, i).map(n => [n, 500])); await q('DELETE FROM mail').run(); await q('DELETE FROM hits').run();
    assert.equal((await ask(await start(), 'a@b.co')).status, 200); assert.equal(mails.at(-1).by, names[i]);
  }
  down = Object.fromEntries(names.map(n => [n, 500]));
  const a = await ask(await start(), 'c@d.co');
  assert.equal(a.status, 503); assert((await a.json()).error);
});
test('a silent service is passed over, a full one rests, a broken one rests', async () => {
  down = { ses: 'hang' };
  assert.equal(await send(ENV, { to: 'a@b.co', subject: 's', text: 't', html: 'h' }, { wait: 50 }), 'brevo');
  down = { ses: 429 }; await q('DELETE FROM mail').run(); await send(ENV, { to: 'a@b.co' });
  assert((await state(ENV))[0].resting);
  down = { ses: 500 }; await q('DELETE FROM mail').run();
  for (let i = 0; i < 3; i++) await send(ENV, { to: 'a@b.co' });
  assert((await state(ENV))[0].resting);
});
test('the day\'s limit is never passed, and the last part is kept for people with an account', async () => {
  const day = new Date().toISOString().slice(0, 10); await q('DELETE FROM mail').run();
  const fill = async (name, n) => q('INSERT OR REPLACE INTO mail (day, provider, sent) VALUES (?,?,?)', day, name, n).run();
  await signIn('old@b.co');
  await fill('ses', 1000); await fill('resend', 100); await fill('mailjet', 200); await fill('smtp2go', 200); await fill('brevo', 300); await fill('ahasend', 0);
  const before = mails.length;
  const stranger = await (await ask(await start(), 'new@b.co')).json(), known = await (await ask(await start(), 'old@b.co')).json();
  assert.deepEqual(stranger, known); assert.equal(mails.length, before + 1);
  await fill('ahasend', 200);
  assert.equal((await ask(await start(), 'old@b.co')).status, 503); assert.equal(mails.length, before + 1);
});
test('a few links per address an hour', async () => {
  for (let i = 0; i < 5; i++) assert.equal((await ask(await start(), 'a@b.co')).status, 200);
  assert.equal((await ask(await start(), 'a@b.co')).status, 429);
});
test('a service\'s verified address joins the same account; unverified and Microsoft ones never do', async () => {
  const mine = await signIn('victim@b.co'), accounts = async () => (await q('SELECT COUNT(*) AS n FROM accounts').first()).n;
  jwtFor('g1', { iss: 'https://accounts.google.com', email: 'victim@b.co', email_verified: true });
  let r = await start(); await oauth('google', r); assert.equal((await wait(r)).email, 'victim@b.co'); assert.equal(await accounts(), 1);
  jwtFor('m1', { iss: 'https://login.microsoftonline.com/x/v2.0', email: 'victim@b.co', email_verified: true });
  r = await start(); await oauth('microsoft', r); assert.equal((await wait(r)).email, ''); assert.equal(await accounts(), 2);
  people = { user: { id: 7, verified: false, email: 'victim@b.co' }, emails: [{ email: 'victim@b.co', primary: true, verified: false }] };
  r = await start(); await oauth('discord', r); assert.equal((await wait(r)).email, '');
  assert.equal(await accounts(), 3);
  // From a signed-in computer a way can be added, but not one that belongs to somebody else.
  people = { user: { id: 8 } };
  r = await start(mine.key); await oauth('discord', r); assert.equal((await wait(r)).state, 'added'); assert.equal(await accounts(), 3);
  r = await start(mine.key); assert.equal((await oauth('microsoft', r)).status, 409);
});
test('a service sign-in cannot be finished in another browser', async () => {
  const r = await start(), go = await call('GET', `/auth/google?r=${r.id}`), s = new URL(go.headers.get('location')).searchParams.get('state');
  assert.equal((await call('GET', `/auth/google/back?code=c&state=${s}`)).status, 410);
});
test('a signed-in computer lets a new one in, without mail', async () => {
  const a = await signIn(), r = await start(null, 'Studio PC'), sent = mails.length;
  assert.equal((await call('POST', '/api/letin', { number: '000000x' }, bearer(a.key))).status, 404);
  assert.deepEqual(await (await call('POST', '/api/letin', { number: r.number }, bearer(a.key))).json(), { computer: 'Studio PC' });
  assert.equal((await wait(r)).state, 'waiting');
  await call('POST', '/api/letin', { number: r.number, yes: true }, bearer(a.key));
  assert.equal((await wait(r)).state, 'in');
  // No link was mailed; only the notice of a new computer.
  assert.equal(mails.length, sent + 1); assert(mails.at(-1).body.includes('New sign-in'));
});
test('computer approval reports a conflict when the request is approved during confirmation', async () => {
  const first = await signIn(), second = await signIn('second@example.test'), pending = await start();
  const competing = await q('SELECT id FROM accounts WHERE email = ?', 'second@example.test').first();
  const env = { ...ENV, DB: {
    batch: statements => DB.batch(statements),
    prepare(sql) {
      if (!sql.startsWith('SELECT * FROM requests WHERE number =')) return DB.prepare(sql);
      return { bind: (...args) => ({ async all() {
        const found = await q(sql, ...args).all();
        await q("UPDATE requests SET approved = ?, method = 'computer' WHERE id = ?", competing.id, found.results[0].id).run();
        return found;
      } }) };
    }
  } };
  const response = await worker.fetch(new Request('https://id.test/api/letin', {
    method: 'POST', headers: { ...bearer(first.key), 'content-type': 'application/json' },
    body: JSON.stringify({ number: pending.number, yes: true })
  }), env);
  assert.equal(response.status, 409);
  assert.equal((await wait(pending)).email, second.email);
});
test('a passkey is made after a link and then signs in without mail', async () => {
  for (const [type, alg, options] of [['ec', -7, { namedCurve: 'P-256' }], ['rsa', -257, { modulusLength: 2048 }]]) {
    const pair = generateKeyPairSync(type, options), hash = v => createHash('sha256').update(v).digest(), id = Buffer.from('credential-' + type + '-0123456789').toString('base64url');
    const data = Buffer.concat([hash('id.test'), Buffer.from([1, 0, 0, 0, 0])]), client = (t, challenge, origin = 'https://id.test') => Buffer.from(JSON.stringify({ type: t, challenge, origin }));
    let r = await start(); await ask(r, type + '@b.co');
    const done = await (await worker.fetch(new Request('https://id.test/in/code', { method: 'POST', body: new URLSearchParams({ r: r.id, code: codeIn(mails.at(-1)) }) }), ENV)).text(), t = /data-t="([\w-]+)"/.exec(done)[1];
    let c = (await (await call('POST', '/passkey/challenge', { t })).json()).challenge;
    assert.equal((await call('POST', '/passkey/add', { t, id, alg, client: client('webauthn.create', c).toString('base64url'), data: data.toString('base64url'), key: pair.publicKey.export({ type: 'spki', format: 'der' }).toString('base64url') })).status, 200);
    const use = async (origin) => {
      r = await start(); c = (await (await call('POST', '/passkey/challenge', { t: r.id })).json()).challenge;
      const cd = client('webauthn.get', c, origin), signature = sign('sha256', Buffer.concat([data, hash(cd)]), pair.privateKey);
      return call('POST', '/passkey/use', { t: r.id, id, client: cd.toString('base64url'), data: data.toString('base64url'), signature: signature.toString('base64url') });
    };
    for (let i = 0; i < 4; i++) { const ok = await use(); assert.equal(ok.status, 200); await call('POST', (await ok.json()).next); assert.equal((await wait(r)).email, type + '@b.co'); }
    assert.equal((await use('https://evil.test')).status, 400);
  }
});
test('sign out here, everywhere, and delete the account', async () => {
  const a = await signIn(), b = await signIn(), me = k => call('GET', '/api/me', null, bearer(k)).then(r => r.status);
  await call('POST', '/api/signout', null, bearer(a.key)); assert.equal(await me(a.key), 401); assert.equal(await me(b.key), 200);
  const c = await signIn(); await call('POST', '/api/signout-all', null, bearer(c.key)); assert.equal(await me(b.key), 401);
  const d = await signIn(); await call('DELETE', '/api/account', null, bearer(d.key));
  for (const t of ['accounts', 'ways', 'sessions']) assert.equal((await q('SELECT COUNT(*) AS n FROM ' + t).first()).n, 0);
});
test('a reserved artist name is one account\'s alone', async () => {
  const a = await signIn('a@b.co'), b = await signIn('c@d.co');
  const claim = (k, name) => call('POST', '/api/artist', { name }, bearer(k.key));
  assert.equal((await claim(a, '  Night   Owl ')).status, 200);
  assert.equal((await (await call('GET', '/api/me', null, bearer(a.key))).json()).artist, 'Night Owl');
  assert.equal((await claim(b, 'night-owl')).status, 409);
  assert.equal((await claim(b, '!')).status, 400);
  assert.equal((await claim(a, '')).status, 200);
  assert.equal((await claim(b, 'night-owl')).status, 200);
  await call('DELETE', '/api/account', null, bearer(b.key));
  assert.equal((await claim(a, 'Night Owl')).status, 200);
});
test('the mail shows the logo this server serves', async () => {
  const r = await start(); await ask(r, 'a@b.co');
  assert(mails.at(-1).body.includes('https://id.test/logo.png'));
  const p = await call('GET', '/logo.png');
  assert.equal(p.headers.get('content-type'), 'image/png');
  assert.equal(new Uint8Array(await p.arrayBuffer())[1], 'P'.charCodeAt(0));
});
test('a mail problem or a broken server never signs anyone out', async () => {
  const a = await signIn();
  down = Object.fromEntries(SERVICES.map(s => [s.name, 500]));
  assert.equal((await call('GET', '/api/me', null, bearer(a.key))).status, 200);
  const broken = await worker.fetch(new Request('https://id.test/api/me', { headers: bearer(a.key) }), { DB: { prepare() { throw new Error('down'); } } });
  assert.equal(broken.status, 503);
});
test('a computer\'s name cannot put code on the page or in the mail', async () => {
  const r = await start(null, '<script>x</script>'); await ask(r, 'a@b.co');
  assert(!JSON.parse(mails.at(-1).body).Content.Simple.Body.Html.Data.includes('<script>x'));
  assert(!(await (await call('GET', '/in?r=' + r.id)).text()).includes('<script>x'));
});
test('the pass can be checked without the server', async () => {
  const pair = await crypto.subtle.generateKey('Ed25519', true, ['sign', 'verify']);
  ENV.PASS_KEY = JSON.stringify(await crypto.subtle.exportKey('jwk', pair.privateKey));
  const [body, sig] = (await signIn()).pass.split('.');
  delete ENV.PASS_KEY;
  assert(await crypto.subtle.verify('Ed25519', pair.publicKey, Buffer.from(sig, 'base64url'), Buffer.from(body)));
  assert.equal(JSON.parse(Buffer.from(body, 'base64url')).email, 'a@b.co');
});
test('a new computer is told by mail and can be signed out from it', async () => {
  const first = await signIn(); assert.equal(mails.length, 1);
  const second = await signIn(); assert.equal(mails.length, 3);
  const l = /https:\/\/id\.test(\/out\/[\w-]+)/.exec(mails.at(-1).body)[1], me = k => call('GET', '/api/me', null, bearer(k)).then(r => r.status);
  await call('GET', l); assert.equal(await me(second.key), 200);
  await call('POST', l); assert.equal(await me(second.key), 401); assert.equal(await me(first.key), 200);
  assert.equal((await call('POST', l)).status, 410);
});

// What a service reports about a mail it took.
async function report(m, kind) {
  if (m.by === 'resend') {
    const body = JSON.stringify({ type: 'email.' + kind, data: { email_id: m.ref } }), at = String(Math.floor(Date.now() / 1000));
    const sig = createHmac('sha256', 'resend-secret').update(`i.${at}.${body}`).digest('base64');
    return worker.fetch(new Request('https://id.test/hook/resend', { method: 'POST', body, headers: { 'svix-id': 'i', 'svix-timestamp': at, 'svix-signature': 'v1,' + sig } }), ENV);
  }
  if (m.by === 'ahasend') {
    const body = JSON.stringify({ type: 'message.' + (kind === 'delivered' ? 'delivered' : 'bounced'), data: { id: m.ref } }), at = String(Math.floor(Date.now() / 1000));
    const sig = createHmac('sha256', 'aha-whsec-s').update(`i.${at}.${body}`).digest('base64');
    return worker.fetch(new Request('https://id.test/hook/ahasend', { method: 'POST', body, headers: { 'webhook-id': 'i', 'webhook-timestamp': at, 'webhook-signature': 'v1,' + sig } }), ENV);
  }
  const events = { ses: { Type: 'Notification', Message: JSON.stringify({ eventType: kind === 'delivered' ? 'Delivery' : 'Bounce', mail: { messageId: m.ref } }) }, mailjet: [{ event: kind === 'delivered' ? 'sent' : 'bounce', CustomID: m.sid }], smtp2go: { event: kind === 'delivered' ? 'delivered' : 'bounce', email_id: m.ref }, brevo: { event: kind === 'delivered' ? 'delivered' : 'hard_bounce', 'message-id': m.ref } };
  return call('POST', `/hook/${m.by}/hk`, events[m.by]);
}
const age = ms => q('UPDATE sends SET at = at - ?', ms).run();

test('the two groups take turns, and a whole group may fail', async () => {
  assert.deepEqual(SERVICES.map(s => s.group), ['other', 'cloudflare', 'other', 'cloudflare', 'other', 'other']);
  for (const group of ['cloudflare', 'other']) {
    await q('DELETE FROM mail').run(); await q('DELETE FROM hits').run();
    down = Object.fromEntries(SERVICES.filter(s => s.group === group).map(s => [s.name, 500]));
    const r = await start();
    for (let i = 0; i < 2; i++) { assert.equal((await ask(r, 'a@b.co')).status, 200); assert.notEqual(SERVICES.find(s => s.name === mails.at(-1).by).group, group); }
  }
});
test('accepted but late: the same sign-in goes once more through the other group', async () => {
  const r = await start(); await ask(r, 'a@b.co'); assert.equal(mails[0].by, 'ses');
  await wait(r); assert.equal(mails.length, 1);
  await age(31e3);
  await wait(r); await wait(r); await call('GET', '/api/sent?r=' + r.id);
  assert.equal(mails.length, 2); assert.equal(mails[1].by, 'brevo');
  await age(60e3); await wait(r); assert.equal(mails.length, 2);
  // Either code works, once.
  assert.equal((await enter(r, codeIn(mails[0]))).status, 200); assert.equal((await enter(r, codeIn(mails[1]))).status, 410);
});
test('a delivered mail is not sent twice, a refused address shows at once', async () => {
  let r = await start(); await ask(r, 'a@b.co'); assert.equal((await report(mails.at(-1), 'delivered')).status, 200);
  await age(31e3); assert.equal((await wait(r)).mail, 'delivered'); assert.equal(mails.length, 1);
  for (const s of SERVICES) {
    await q('DELETE FROM mail').run(); await q('DELETE FROM hits').run();
    down = Object.fromEntries(SERVICES.filter(x => x !== s).map(x => [x.name, 500]));
    r = await start(); await ask(r, 'b@b.co'); await report(mails.at(-1), 'bounced');
    assert.equal((await wait(r)).mail, 'bounced', s.name);
  }
});
test('a report nobody signed changes nothing', async () => {
  const r = await start(); await ask(r, 'a@b.co');
  assert.equal((await call('POST', '/hook/mailjet/wrong', [{ event: 'sent', CustomID: mails[0].sid }])).status, 404);
  assert.equal((await call('POST', '/hook/resend', { type: 'email.delivered' })).status, 404);
  assert.equal((await wait(r)).mail, 'sent');
});
test('send again takes another service, and then the ways without mail come first', async () => {
  const r = await start(), page = async () => (await call('GET', '/in?r=' + r.id)).text(), first = h => h.indexOf('class="by google"') < h.indexOf('<form');
  await ask(r, 'a@b.co'); assert(!first(await page()));
  await ask(r, 'a@b.co'); assert.notEqual(mails[0].by, mails[1].by); assert(first(await page()));
});
test('a service that keeps bringing mail late rests', async () => {
  for (let i = 0; i < 5; i++) await q("INSERT INTO sends (id, request, provider, ref, at) VALUES (?, 'x', 'ses', ?, ?)", 'i' + i, 'i' + i, Date.now() - 120e3).run();
  assert(await judge(ENV, 'ses')); assert((await state(ENV))[0].resting);
  await ask(await start(), 'a@b.co'); assert.equal(mails.at(-1).by, 'brevo');
});
test('a refused sender falls back to the second address', async () => {
  let n = 0; const fetcher = async (u, init) => new Response('{}', { status: n++ ? 200 : 403 });
  assert.equal(await send({ ...ENV, SES_KEY_ID: '', BREVO_KEY: '', MAIL_FROM2: 'login@other.test' }, { to: 'a@b.co' }, { fetcher }), 'mailjet'); assert.equal(n, 2);
});
test('any subset of services works, one alone too', async () => {
  for (const s of SERVICES) {
    await q('DELETE FROM mail').run();
    const only = { DB, FETCH, MAIL_FROM: ENV.MAIL_FROM, ...Object.fromEntries(s.keys.map(k => [k, 'k'])) };
    assert.equal(await send(only, { to: 'a@b.co', subject: 's', text: 't', html: 'h' }), s.name);
  }
});
test('Amazon asks to confirm its reports, and only Amazon is visited', async () => {
  const seen = [], env = { ...ENV, FETCH: async u => { seen.push(u); return new Response(''); } };
  for (const SubscribeURL of ['https://sns.eu-central-1.amazonaws.com/?Action=ConfirmSubscription', 'https://evil.test/x'])
    await worker.fetch(new Request('https://id.test/hook/ses/hk', { method: 'POST', body: JSON.stringify({ Type: 'SubscriptionConfirmation', SubscribeURL }) }), env);
  assert.deepEqual(seen, ['https://sns.eu-central-1.amazonaws.com/?Action=ConfirmSubscription']);
});
// The mail's button, for an app that listens on its own computer.
const startAt = async port => (await call('POST', '/api/start', { computer: 'MacBook', port })).json();
const button = () => /https:\/\/id\.test\/o\/([\w-]+)/.exec(mails.at(-1).body)[1];
const press = (r, t) => call('POST', '/api/open', { t }, bearer(r.wait));
test('the button leads to the app on the same computer and signs it in, once', async () => {
  const r = await startAt(51234); await ask(r, 'a@b.co');
  const t = button(), body = mails.at(-1).body;
  const html = JSON.parse(body).Content.Simple.Body.Html.Data;
  assert(html.indexOf('Sign in to Fortuan</a>') < html.indexOf('Button not working?<br>Type this code in Fortuan'));
  // A scanner may open it as often as it likes.
  for (let i = 0; i < 3; i++) assert.equal((await call('GET', '/o/' + t)).headers.get('location'), 'http://127.0.0.1:51234/signin?t=' + t);
  assert.equal((await wait(r)).state, 'waiting');
  assert.equal((await press(r, t)).status, 200);
  assert.equal((await press(r, t)).status, 410);
  assert.equal((await wait(r)).email, 'a@b.co');
});
test('a tricked press lets nobody else in', async () => {
  const attacker = await startAt(51234); await ask(attacker, 'victim@b.co');
  const t = button(), victim = await startAt(51234);
  // The victim's app gets the key, but it is not for their sign-in; without the asker's key it is useless.
  assert.equal((await press(victim, t)).status, 410);
  assert.equal((await call('POST', '/api/open', { t })).status, 410);
  // Nor does the older press-to-approve page take it.
  assert.equal((await call('POST', '/l/' + t)).status, 410);
  assert.equal((await wait(attacker)).state, 'waiting');
  assert.equal((await press(attacker, t)).status, 200);
});
test('pressed elsewhere, or with Fortuan closed, the button shows our page', async () => {
  const from = ip => ({ 'cf-connecting-ip': ip });
  const r = await (await call('POST', '/api/start', { computer: 'MacBook', port: 51234 }, from('203.0.113.5'))).json(); await ask(r, 'a@b.co');
  assert(!JSON.stringify(await ENV.DB.prepare('SELECT * FROM requests').first()).includes('203.0.113'));
  const t = button(), open = headers => call('GET', '/o/' + t, null, headers);
  const other = await open(from('198.51.100.9')), text = await other.text();
  assert.equal(other.status, 200); assert(text.includes('in Fortuan on MacBook')); assert(text.includes('http://127.0.0.1:51234/signin?t=' + t));
  // The same address, or one of the other kind, goes straight on.
  assert.equal((await open(from('203.0.113.5'))).status, 302);
  assert.equal((await open(from('2001:db8::1'))).status, 302);
  await ENV.DB.prepare('UPDATE requests SET polled = ?').bind(Date.now() - 120e3).run();
  assert.equal((await open(from('203.0.113.5'))).status, 200);
  await wait(r);
  assert.equal((await open(from('203.0.113.5'))).status, 302);
});
test('on a phone the button says to use the code, and a bad port gives no button', async () => {
  const r = await startAt(51234); await ask(r, 'a@b.co');
  const phone = await call('GET', '/o/' + button(), null, { 'user-agent': 'iPhone' });
  assert.equal(phone.status, 200); assert((await phone.text()).includes('Type the code'));
  for (const port of [80, '51234', 70000]) { await ask(await startAt(port), 'b@b.co'); assert(!mails.at(-1).body.includes('/o/')); }
});

const OWNER = 'owner@example.test';
const MEMBER = 'member@example.test';
const usersEnv = { ...ENV, OWNER_EMAIL: OWNER, CURRENT_VERSION: '1.873' };
const browser = (method, path, body, session, from = 'https://id.test', env = usersEnv) =>
  worker.fetch(new Request('https://id.test' + path, { method, body: body && new URLSearchParams(body),
    headers: { ...(session ? { cookie: session } : {}), ...(from ? { origin: from } : {}) } }), env);
const cookieOf = (res, name) => res.headers.getSetCookie().find(c => c.startsWith(name + '='))?.split(';')[0];
async function ownerProof() {
  const res = await browser('POST', '/users/mail', { email: MEMBER });
  const mail = JSON.parse(mails.at(-1).body);
  assert.deepEqual(mail.Destination.ToAddresses, [OWNER]);
  return { proof: cookieOf(res, '__Host-fortuan-owner-proof'), code: /code: (\d{6})/.exec(mail.Content.Simple.Body.Text.Data)[1] };
}
async function ownerBrowser() {
  const { proof, code } = await ownerProof();
  const res = await browser('POST', '/users/code', { code }, proof);
  assert.equal(res.status, 303);
  return cookieOf(res, '__Host-fortuan-owner');
}

test('Users requires a verified owner browser with no public or cross-origin actions', async () => {
  const member = await signIn(MEMBER);
  const deny = await worker.fetch(new Request('https://id.test/users', { headers: bearer(member.key) }), usersEnv);
  assert.equal(deny.status, 401);
  assert.match(deny.headers.get('x-robots-tag'), /noindex/);
  assert(!((await deny.text()).includes(MEMBER)));
  assert.equal((await browser('POST', '/users/action', { action: 'delete' })).status, 401);
  assert.equal((await browser('POST', '/users/mail', {}, '', 'https://elsewhere.test')).status, 403);
  const { proof, code } = await ownerProof();
  assert.equal((await browser('POST', '/users/code', { code })).status, 401);
  const res = await browser('POST', '/users/code', { code }, proof);
  const owner = cookieOf(res, '__Host-fortuan-owner');
  assert.match(res.headers.getSetCookie()[0], /Secure; HttpOnly; SameSite=Strict; Max-Age=1800/);
  assert.equal((await browser('POST', '/users/code', { code }, proof)).status, 401);
  const list = await browser('GET', '/users', null, owner);
  assert.equal(list.status, 200);
  assert.equal(list.headers.get('cache-control'), 'no-store');
  assert.match(list.headers.get('content-security-policy'), /form-action 'self';/);
  assert.match(await list.text(), /member@example\.test/);
  assert.equal((await browser('POST', '/users/action', { action: 'delete' }, owner, 'https://elsewhere.test')).status, 403);
  assert.equal((await browser('GET', '/users', null, owner, null, { ...usersEnv, OWNER_EMAIL: MEMBER })).status, 401);
  assert.equal((await browser('GET', '/users', null, owner, null, ENV)).status, 404);
  assert.equal((await browser('POST', '/users/logout', {}, owner)).status, 303);
  assert.equal((await browser('GET', '/users', null, owner)).status, 401);
});

test('a sent code keeps its field on reload, and passkey shows only when there is one', async () => {
  const first = await (await browser('GET', '/users')).text();
  assert(!first.includes('Use passkey'));
  const before = mails.length;
  const res = await browser('POST', '/users/mail', {});
  assert.equal(res.status, 303);
  assert.equal(res.headers.get('location'), '/users?code=sent');
  const proof = cookieOf(res, '__Host-fortuan-owner-proof');
  for (let i = 0; i < 2; i++) {
    const text = await (await browser('GET', '/users?code=sent', null, proof)).text();
    assert.match(text, /Code sent to o…@example\.test/);
    assert.match(text, /name="code"/);
    assert(!text.includes(OWNER));
  }
  assert.equal(mails.length, before + 1);
  const inside = await (await browser('GET', '/users', null, await ownerBrowser())).text();
  const ticket = /data-t="([\w-]{43})"/.exec(inside)[1];
  const challenge = await (await call('POST', '/passkey/challenge', { t: ticket })).json();
  assert(challenge.challenge && challenge.user);
  await q("INSERT INTO passkeys SELECT ?, id, -7, 'key', at FROM accounts WHERE email = ?", 'p'.repeat(32), OWNER).run();
  assert((await (await browser('GET', '/users')).text()).includes('Use passkey'));
  assert(!(await (await browser('GET', '/users', null, await ownerBrowser())).text()).includes('Add passkey'));
});

test('owner passkey requires the owner credential and local user verification', async () => {
  await signIn(OWNER);
  await signIn(MEMBER);
  const data = Buffer.alloc(37);
  Buffer.from(createHash('sha256').update('id.test').digest()).copy(data);
  const pair = generateKeyPairSync('ec', { namedCurve: 'prime256v1' });
  const key = pair.publicKey.export({ type: 'spki', format: 'der' }).toString('base64url');
  const ownerId = 'o'.repeat(32), memberId = 'm'.repeat(32);
  for (const [id, email] of [[ownerId, OWNER], [memberId, MEMBER]])
    await q('INSERT INTO passkeys SELECT ?, id, -7, ?, at FROM accounts WHERE email = ?', id, key, email).run();
  const authenticate = async (id, flags) => {
    const challenge = await browser('POST', '/users/challenge', {});
    const proof = cookieOf(challenge, '__Host-fortuan-owner-proof');
    const client = Buffer.from(JSON.stringify({ type: 'webauthn.get', challenge: (await challenge.json()).challenge, origin: 'https://id.test' }));
    data[32] = flags;
    const signature = sign('sha256', Buffer.concat([data, createHash('sha256').update(client).digest()]), pair.privateKey);
    return browser('POST', '/users/passkey', { id, client: client.toString('base64url'), data: data.toString('base64url'), signature: signature.toString('base64url') }, proof);
  };
  assert.equal((await authenticate(memberId, 5)).status, 401);
  assert.equal((await authenticate(ownerId, 1)).status, 401);
  const ok = await authenticate(ownerId, 5);
  assert.equal(ok.status, 200);
  assert.equal((await browser('GET', '/users', null, cookieOf(ok, '__Host-fortuan-owner'))).status, 200);
});

test('Users collects sign-up and sign-in once, keeps presence daily, and shows who needs help', async () => {
  const owner = await ownerBrowser();
  const r = await (await call('POST', '/api/start', { computer: '<script>Test computer</script>', version: '1.872', country: 'be', system: 'macOS' })).json();
  await ask(r, MEMBER);
  assert.equal((await enter(r)).status, 200);
  const [a, b] = await Promise.all([wait(r), wait(r)]);
  const key = a.key || b.key;
  assert(key);
  assert.deepEqual([a.state, b.state].sort(), ['gone', 'in']);
  const account = await q('SELECT * FROM accounts WHERE email = ?', MEMBER).first();
  assert.equal(account.country, 'BE');
  assert.equal((await q('SELECT COUNT(*) AS n FROM signins WHERE account = ?', account.id).first()).n, 1);
  assert.equal((await call('POST', '/api/presence', { version: '1.874', country: 'NL', system: 'Linux' }, bearer(key))).status, 200);
  assert.equal((await q('SELECT version FROM accounts WHERE id = ?', account.id).first()).version, '1.872');

  const pending = await start();
  await ask(pending, 'bounce@example.test');
  await q("UPDATE sends SET state = 'bounced' WHERE request = (SELECT request FROM signin_mail WHERE email = ?)", 'bounce@example.test').run();
  const html = await (await browser('GET', '/users', null, owner)).text();
  for (const term of ['Recent Sign-ups', 'Recent Sign-ins', 'Needs Help', 'Belgium (BE)', 'Old version', 'Bounced', 'Never got in', '&lt;script&gt;Test computer&lt;/script&gt;'])
    assert(html.includes(term), term);
  assert(!html.includes('<script>Test computer'));

  await q('UPDATE accounts SET details_at = 0, last_seen = 0 WHERE id = ?', account.id).run();
  await call('POST', '/api/presence', { version: '1.874', country: 'NL', system: 'Linux' }, bearer(key));
  const updated = await q('SELECT * FROM accounts WHERE id = ?', account.id).first();
  assert.deepEqual([updated.country, updated.version, updated.system], ['NL', '1.874', 'Linux']);
  assert(updated.last_seen > 0);
});

test('several owner addresses: each gets the same code, and none of their accounts can be deleted', async () => {
  const env = { ...usersEnv, OWNER_EMAIL: OWNER + ', second@example.test' }, before = mails.length;
  let res = await browser('POST', '/users/mail', {}, null, undefined, env);
  assert.equal(res.status, 303);
  const got = mails.slice(before).map(m => /code: (\d{6})/.exec(JSON.parse(m.body).Content.Simple.Body.Text.Data)[1]);
  assert.equal(got.length, 2); assert.equal(got[0], got[1]);
  const proof = cookieOf(res, '__Host-fortuan-owner-proof');
  res = await browser('POST', '/users/code', { code: got[0] }, proof, undefined, env);
  assert.equal(res.status, 303);
  const id = 's'.repeat(32);
  await q('INSERT INTO accounts (id, email, at, joined_by) VALUES (?,?,?,?)', id, 'second@example.test', Date.now(), 'mail').run();
  res = await browser('POST', '/users/action', { action: 'delete', id, confirm: 'second@example.test' }, cookieOf(res, '__Host-fortuan-owner'), undefined, env);
  assert.equal(res.status, 409);
});

test('owner resend is tied to a live attempt, and export, sign-out and delete are logged', async () => {
  const owner = await ownerBrowser();
  const member = await signIn(MEMBER);
  const { id } = await q('SELECT id FROM accounts WHERE email = ?', MEMBER).first();
  const pending = await start();
  await ask(pending, MEMBER);
  const { request } = await q('SELECT request FROM signin_mail WHERE email = ?', MEMBER).first();
  const post = (action, other = {}) => browser('POST', '/users/action', { action, id, ...other }, owner);
  const before = mails.length;
  assert.equal((await post('resend', { request: 'fake' })).status, 409);
  assert.equal(mails.length, before);
  assert.equal((await post('resend', { request })).status, 200);
  assert.equal(mails.length, before + 1);
  const file = await post('export'), text = await file.text();
  assert.match(file.headers.get('content-disposition'), /attachment/);
  assert.match(text, /member@example\.test/);
  assert(!text.includes(member.key));
  assert.equal((await post('signout')).status, 200);
  assert.equal((await call('GET', '/api/me', null, bearer(member.key))).status, 401);
  assert.equal((await post('delete', { confirm: 'wrong' })).status, 400);
  assert.equal((await post('delete', { confirm: MEMBER })).status, 200);
  assert.equal(await q('SELECT id FROM accounts WHERE id = ?', id).first(), null);
  assert.equal(await q('SELECT request FROM signin_mail WHERE email = ?', MEMBER).first(), null);
  assert.equal(await q('SELECT at FROM signins WHERE account = ?', id).first(), null);
  assert.deepEqual((await q('SELECT DISTINCT action FROM owner_actions ORDER BY action').all()).results.map(r => r.action),
    ['Delete account', 'Export data', 'Resend sign-in mail', 'Sign out all']);
  assert.equal(await q('SELECT target FROM owner_actions WHERE target IS NOT NULL').first(), null);
});

test('Users can resend an earlier live attempt after the latest attempt expires', async () => {
  const owner = await ownerBrowser();
  await ask(await start(), MEMBER);
  const { request } = await q('SELECT request FROM signin_mail WHERE email = ?', MEMBER).first();
  await q('UPDATE signin_mail SET at = at - 1000 WHERE request = ?', request).run();
  await ask(await start(), MEMBER);
  await q('UPDATE requests SET until = 0 WHERE id <> ?', request).run();
  await q("UPDATE sends SET state = 'bounced' WHERE request <> ?", request).run();

  const list = await (await browser('GET', '/users', null, owner)).text();
  const path = /href="(\/users\?person=[\w-]+)#actions"[^>]*>member@example\.test/.exec(list)?.[1];
  assert(path);
  const panel = await (await browser('GET', path, null, owner)).text();
  const form = /name="action" value="resend"><input type="hidden" name="id" value="([\w-]+)"><input type="hidden" name="request" value="([\w-]+)"/.exec(panel);
  assert(form);
  assert.equal(form[2], request);
  const before = mails.length;
  assert.equal((await browser('POST', '/users/action', { action: 'resend', id: form[1], request: form[2] }, owner)).status, 200);
  assert.equal(mails.length, before + 1);
});

test('a completed email addition clears its sign-in attempt', async () => {
  const member = await signIn(MEMBER);
  const add = await start(member.key);
  const other = 'other@example.test';
  assert.equal((await ask(add, other)).status, 200);
  assert.equal((await enter(add)).status, 200);
  assert.equal((await wait(add)).state, 'added');
  assert(await q("SELECT account FROM ways WHERE provider = 'mail' AND subject = ?", other).first());
  assert.equal(await q('SELECT request FROM signin_mail WHERE email = ?', other).first(), null);
});

test('news is opt-in, can only be sent with consent, and an unsubscribe link works', async () => {
  const owner = await ownerBrowser();
  const r = await start();
  await ask(r, MEMBER);
  const signed = await browser('POST', '/in/code', { r: r.id, code: codeIn(mails.at(-1)) });
  const html = await signed.text();
  assert.match(html, /type="checkbox" name="news" value="yes">/);
  const token = /action="\/news\/choice">\s*<input type="hidden" name="t" value="([^"]+)"/.exec(html)[1];
  const { id } = await q('SELECT id FROM accounts WHERE email = ?', MEMBER).first();
  const write = () => browser('POST', '/users/action', { action: 'write', id, subject: 'Test news', message: 'A test update' }, owner);
  assert.equal((await write()).status, 409);
  assert.equal((await browser('POST', '/news/choice', { t: token, news: 'yes' }, null, 'https://elsewhere.test')).status, 403);
  assert.equal((await browser('POST', '/news/choice', { t: token, news: 'yes' })).status, 200);
  assert.equal((await write()).status, 303);
  const mail = JSON.parse(mails.at(-1).body).Content.Simple.Body.Text.Data;
  const path = /id\.test(\/news\/out\/[\w-]+)/.exec(mail)[1];
  assert.equal((await browser('GET', path)).status, 200);
  assert((await q('SELECT news_at FROM accounts WHERE id = ?', id).first()).news_at);
  assert.equal((await browser('POST', path, {})).status, 200);
  assert.equal((await q('SELECT news_at FROM accounts WHERE id = ?', id).first()).news_at, null);
  assert.equal((await write()).status, 409);
  assert.equal((await browser('POST', path, {})).status, 410);
});

test('the opt-in daily endpoint only keeps a day and total and rejects identifying payloads', async () => {
  const post = (body, extra = {}, env = { ...usersEnv, DAILY_COUNT: '1' }) => worker.fetch(
    new Request('https://id.test/api/daily-run', { method: 'POST', body,
      headers: { 'content-type': 'text/plain', 'cf-connecting-ip': '192.0.2.1', ...extra } }), env);
  assert.equal((await post('1', {}, usersEnv)).status, 404);
  assert.equal((await post('1', { cookie: 'account=anything' })).status, 400);
  assert.equal((await post('1', { authorization: 'Bearer anything' })).status, 400);
  assert.equal((await post('{"id":"device"}')).status, 400);
  assert.deepEqual((await Promise.all([post('1'), post('1')])).map(res => res.status), [204, 204]);
  assert.deepEqual({ ...await q('SELECT * FROM daily_runs').first() }, { day: new Date().toISOString().slice(0, 10), total: 2 });
});

test('Users migration keeps accounts, sign-in times and pending mail and blanks the former IP field', async () => {
  const { DatabaseSync } = await import('node:sqlite');
  const old = new DatabaseSync(':memory:');
  try {
    const dir = new URL('../migrations/', import.meta.url);
    const files = readdirSync(dir).sort();
    const migration = '0005_users.sql';
    for (const f of files.slice(0, files.indexOf(migration))) old.exec(readFileSync(new URL(f, dir), 'utf8'));
    const now = Date.now();
    old.prepare("INSERT INTO accounts VALUES ('legacy', 'legacy@example.test', ?)").run(now - 200);
    old.prepare("INSERT INTO sessions VALUES ('key', 'legacy', 'Test computer', ?, ?)").run(now - 100, now);
    old.prepare("INSERT INTO requests (id,wait,number,computer,until,ip) VALUES ('old','wait','123456','Test computer',?,'192.0.2.1')").run(now + 600000);
    const code = old.prepare("INSERT INTO tickets (key, request, kind, subject, email, until) VALUES (?, 'old', 'code', ?, ?, ?)");
    code.run('older', 'first@example.test', 'first@example.test', now + 660000);
    code.run('latest', 'legacy@example.test', 'legacy@example.test', now + 720000);
    old.exec(readFileSync(new URL(migration, dir), 'utf8'));
    assert.equal(old.prepare("SELECT last_seen FROM accounts WHERE id = 'legacy'").get().last_seen, now);
    assert.deepEqual({ ...old.prepare('SELECT * FROM signins').get() },
      { account: 'legacy', at: now - 100, method: null, computer: 'Test computer' });
    assert.equal(old.prepare('SELECT ip FROM requests').get().ip, null);
    assert.deepEqual({ ...old.prepare('SELECT request, email, at FROM signin_mail').get() },
      { request: 'old', email: 'legacy@example.test', at: now - 180000 });
  } finally { old.close(); }
});
