// The website's sign-in, account page and community.
import test, { beforeEach } from 'node:test'; import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync } from 'node:fs'; import { tmpdir } from 'node:os'; import { join } from 'node:path';
import worker from '../src/worker.js';
import { open } from '../src/sqlite.js';
import { folder } from '../src/files.js';
import { TEXT } from '../src/privacy.js';

let env, mails;
const FETCH = async (url, init) => {
  if (url.endsWith('/token')) return Response.json({ access_token: 'a', id_token: 'x.' + Buffer.from(JSON.stringify({ aud: 'cid', sub: 'g1', exp: Date.now() / 1000 + 60, iss: 'https://accounts.google.com', email: 'g@x.co', email_verified: true })).toString('base64url') + '.y' });
  if (!url.includes('resend')) return Response.json({});
  mails.push(init.body); return Response.json({ id: 'r' + mails.length }); };
beforeEach(() => {
  mails = [];
  env = { DB: open(':memory:'), FILES: folder(mkdtempSync(join(tmpdir(), 'share-'))), FETCH, ORIGIN: 'https://id.test', MAIL_FROM: 'Fortuan <a@id.test>', RESEND_KEY: 'k', OWNER_EMAIL: 'owner@x.co', GOOGLE_ID: 'cid', GOOGLE_SECRET: 's' };
});

// A browser: keeps cookies, says where its forms come from.
function browser() {
  const jar = {};
  return async function at(path, form, headers = {}) {
    const body = form instanceof FormData ? form : form && new URLSearchParams(form);
    const res = await worker.fetch(new Request('https://id.test' + path, { method: form ? 'POST' : 'GET', body,
      headers: { 'user-agent': 'Mozilla/5.0 (Macintosh; Intel Mac OS X) Chrome/140', cookie: Object.entries(jar).map(([k, v]) => k + '=' + v).join('; '), ...(form ? { origin: 'https://id.test' } : {}), ...headers } }), env);
    for (const c of res.headers.getSetCookie()) { const [k, v] = c.split(';')[0].split('='); if (v) jar[k] = v; else delete jar[k]; }
    return res;
  };
}
const codeIn = m => /ype this code on the sign-in page: (\d{3}) (\d{3})/.exec(m).slice(1).join('');
async function signIn(email) {
  const at = browser(), first = await (await at('/account')).text(), id = /name="r" value="([\w-]+)"/.exec(first)[1];
  await at('/in', { r: id, email });
  const done = await at('/in/code', { r: id, code: codeIn(mails.at(-1)) });
  assert.equal(done.status, 303, await done.clone().text()); assert.equal(done.headers.get('location'), '/account');
  return at;
}
const text = async res => (await res).text();

test('website: a mailed code signs this browser in, and the account page works', async () => {
  const at = await signIn('a@b.co'), page = await text(at('/account'));
  assert.match(page, /Chrome on Mac/); assert.match(page, /this one/); assert.doesNotMatch(page, /Open the forum/);
  assert.equal((await at('/account/artist', { name: 'Vera' })).headers.get('location'), '/account?said=saved');
  assert.match(await text(at('/account')), /value="Vera"/);
  assert.equal((await at('/account/artist', { name: 'Evil' }, { origin: 'https://other.test' })).status, 403);
  const data = await (await at('/account/data')).json(); assert.equal(data.account.email, 'a@b.co'); assert.equal(data.computers.length, 1);
  assert.equal((await at('/account/delete', { sure: 'no' })).headers.get('location'), '/account?said=confirm');
  await at('/account/delete', { sure: 'DELETE' });
  assert.match(await text(at('/account')), /Email me a sign-in mail/);
});

test('website: another browser cannot use the mail button', async () => {
  const at = browser(), id = /name="r" value="([\w-]+)"/.exec(await text(at('/account')))[1];
  await at('/in', { r: id, email: 'a@b.co' });
  const link = /href=\\"https:\/\/id\.test(\/o\/[\w-]+)/.exec(mails.at(-1))[1], other = browser();
  assert.match(await text(other(link)), /Type the code/);
  assert.equal((await at(link)).headers.get('location'), '/account');
});

test('website: a sign-in link sent to somebody else is refused', async () => {
  const attacker = browser(), id = /name="r" value="([\w-]+)"/.exec(await text(attacker('/account')))[1];
  assert.equal((await browser()('/auth/google?r=' + id)).status, 403);
  await attacker('/in', { r: id, email: 'a@b.co' });
  assert.equal((await browser()('/in/code', { r: id, code: codeIn(mails.at(-1)) })).status, 403);
});

test('community: closed until invited; post, reply, share, report, block, judge', async () => {
  const owner = await signIn('owner@x.co'), friend = await signIn('f@x.co');
  assert.equal((await friend('/community')).status, 403);
  assert.equal((await friend('/account/invite', { email: 'f@x.co' })).headers.get('location'), '/account');
  assert.equal((await friend('/community')).status, 403);
  await owner('/account/invite', { email: 'f@x.co' });
  assert.equal((await friend('/community')).status, 200);

  const where = (await friend('/community/post', { room: 'how', title: 'How <b>?', body: 'Help' })).headers.get('location');
  assert.match(where, /^\/community\/post\//);
  const post = where.split('/').pop();
  assert.equal((await owner('/community/reply', { post, body: 'Like this' })).status, 303);
  let page = await text(owner(where)); assert.match(page, /How &lt;b&gt;\?/); assert.match(page, /Like this/); assert.doesNotMatch(page, /f@x\.co/);

  const form = new FormData(); form.set('title', 'Kick'); form.set('about', ''); form.set('file', new File(['RIFFdata'], 'kick.wav'));
  assert.equal((await friend('/community/share', form)).headers.get('location'), '/community/music?said=shared');
  const file = /\/community\/file\/([\w-]+)/.exec(await text(owner('/community/music')))[1];
  const got = await owner('/community/file/' + file); assert.equal(got.headers.get('content-type'), 'audio/wav'); assert.match(got.headers.get('content-disposition'), /attachment/); assert.equal(await got.text(), 'RIFFdata');
  const piece = await owner('/community/file/' + file, undefined, { range: 'bytes=4-' }); assert.equal(piece.status, 206); assert.equal(await piece.text(), 'data'); assert.equal(piece.headers.get('content-range'), 'bytes 4-7/8');
  assert.equal((await browser()('/community/file/' + file)).status, 200);  // on a public artist page
  const bad = new FormData(); bad.set('title', 'x'); bad.set('file', new File(['<script>'], 'x.html'));
  assert.match((await friend('/community/share', bad)).headers.get('location'), /error=kind/);

  // A long song never reaches the server: its preview, wave and a link do.
  const long = new FormData(); long.set('title', 'Song'); long.set('file', new File([new Uint8Array(3e6)], 'song.wav'));
  assert.match((await friend('/community/share', long)).headers.get('location'), /error=link/);
  long.set('preview', new File(['RIFFshort'], 'preview.wav')); long.set('peaks', 'A_'.repeat(20)); long.set('link', 'https://drive.example/s');
  assert.equal((await friend('/community/share', long)).headers.get('location'), '/community/music?said=shared');
  page = await text(owner('/community/music')); assert.match(page, /class="wave"/); assert.match(page, /From their cloud/);
  const cut = /\/community\/preview\/([\w-]+)/.exec(page)[1];
  assert.equal(await (await owner('/community/preview/' + cut)).text(), 'RIFFshort');
  assert.equal((await owner('/community/file/' + cut)).status, 404);
  const script = new FormData(); script.set('title', 'x'); script.set('link', 'javascript:alert(1)');
  assert.match((await friend('/community/share', script)).headers.get('location'), /error=file/);
  env.SHARE_TOTAL = '10';
  const more = new FormData(); more.set('title', 'x'); more.set('file', new File(['x'.repeat(50)], 'a.mid'));
  assert.match((await friend('/community/share', more)).headers.get('location'), /error=paused/);

  await friend('/community/report', { kind: 'reply', id: /name="kind" value="reply"><input type="hidden" name="id" value="([\w-]+)"/.exec(await text(friend(where)))[1] });
  page = await text(owner('/community/reports')); assert.match(page, /Like this/);
  const report = /action="\/community\/judge"><input type="hidden" name="id" value="([\w-]+)"/.exec(page)[1];
  assert.equal((await friend('/community/judge', { id: report, hide: '1' })).status, 303);
  assert.match(await text(friend(where)), /Like this/);
  await owner('/community/judge', { id: report, hide: '1' });
  assert.doesNotMatch(await text(friend(where)), /Like this/);

  const other = (await owner('/community/post', { room: 'how', title: 'Mine', body: 'x' })).headers.get('location');
  const who = /\/community\/artist\/([\w-]+)/.exec(await text(friend(other)))[1];
  await friend('/community/block', { who });
  assert.doesNotMatch(await text(friend('/community?room=how')), /Mine/);

  await friend('/account/delete', { sure: 'DELETE' });
  assert.doesNotMatch(await text(owner('/community?room=how')), /How &lt;b/);
  assert.equal((await owner('/community/file/' + file)).status, 404);
});

test('community: direct sending passes only the handshake, between members only', async () => {
  const owner = await signIn('owner@x.co'), friend = await signIn('f@x.co'), stranger = await signIn('s@x.co');
  await owner('/account/invite', { email: 'f@x.co' });
  const people = await (await owner('/community/send/people')).json(); assert.equal(people.people.length, 1);
  const post = async (at, path, body) => (await at(path, body)).json();
  const offer = 'v=0 offer', made = await post(owner, '/community/send', { to: people.people[0].id, name: 'song.wav', size: '100', offer });
  assert(made.id, JSON.stringify(made));
  assert.equal((await stranger('/community/send/inbox')).status, 403);
  const inbox = await (await friend('/community/send/inbox')).json(); assert.equal(inbox.files[0].offer, offer);
  await post(friend, '/community/send/answer', { id: made.id, answer: 'v=0 answer' });
  assert.equal((await (await owner('/community/send/state?id=' + made.id)).json()).answer, 'v=0 answer');
  assert.equal((await (await friend('/community/send/state?id=' + made.id)).json()).error, 'Gone');
  await post(friend, '/community/send/done', { id: made.id });
  assert.equal((await owner('/community/send/state?id=' + made.id)).status, 410);
  assert.match(await text(owner('/community/send')), /Send a file to a person/);
});

test('artist page: everyone sees it unless members only or hidden; the forum stays closed', async () => {
  const owner = await signIn('owner@x.co'), nobody = browser();
  await owner('/account/profile', { bio: 'Producer', skills: 'Mixing', credits: 'Night Drive', studio: 'Push 1', visible: '3' });
  const form = new FormData(); form.set('title', 'Kick'); form.set('file', new File(['RIFFdata'], 'kick.wav'));
  await owner('/community/share', form);
  const id = /\/community\/artist\/([\w-]+)/.exec(await text(owner('/account')))[1];
  let page = await text(nobody('/community/artist/' + id));
  for (const word of ['Producer', 'Mixing', 'Night Drive', 'Push 1', 'Kick']) assert.match(page, new RegExp(word));
  assert.doesNotMatch(page, /Delete|Report|owner@x\.co|\/community\/post/);
  const file = /\/community\/file\/([\w-]+)/.exec(page)[1];
  assert.equal((await nobody('/community/file/' + file)).status, 200);
  assert.equal((await nobody('/community')).status, 303);
  for (const visible of ['2', '1']) {
    await owner('/account/profile', { bio: 'Producer', visible });
    assert.equal((await nobody('/community/artist/' + id)).status, 303);
    assert.equal((await nobody('/community/file/' + file)).status, 303);
  }
  // Somebody who signed in only in the app has no page to show.
  const outsider = await signIn('s@x.co'), other = (await (await outsider('/account/data')).json()).account;
  assert.equal(other.visible, null);
  const sid = (await env.DB.prepare('SELECT id FROM accounts WHERE email = ?').bind('s@x.co').first()).id;
  assert.equal((await nobody('/community/artist/' + sid)).status, 303);
});

test('privacy page says what PRIVACY.md says about accounts', async () => {
  const md = readFileSync(new URL('../../PRIVACY.md', import.meta.url), 'utf8').replace(/\r/g, '');
  const section = md.slice(md.indexOf('## Fortuan Account'), md.indexOf('## Feedback')).split('\n\n').slice(1).map(p => p.trim()).filter(Boolean);
  assert.deepEqual(TEXT, section);
  assert.match(await text(browser()('/privacy')), /mailto:hello@fortuan421\.com/);
});

test('community: the app uses the same community with its own key', async () => {
  const api = (path, body, key) => worker.fetch(new Request('https://id.test' + path, { method: body ? 'POST' : 'GET', body: body && JSON.stringify(body), headers: { ...(body ? { 'content-type': 'application/json' } : {}), ...(key ? { authorization: 'Bearer ' + key } : {}) } }), env);
  const start = await (await api('/api/start', { computer: 'MacBook' })).json();
  await api('/api/mail', { id: start.id, email: 'owner@x.co' });
  await api('/api/code', { id: start.id, code: /ype this code in Fortuan: (\d{3}) (\d{3})/.exec(mails.at(-1)).slice(1).join('') });
  const { key: session } = await (await api('/api/wait', null, start.wait)).json();
  assert.equal((await api('/api/community/rooms')).status, 401);
  assert.equal((await (await api('/api/community/rooms', null, session)).json()).rooms.length, 4);
  const made = await (await api('/api/community/post', { room: 'feedback', title: 'Mix', body: 'Listen' }, session)).json();
  assert.equal((await (await api('/api/community/post?id=' + made.id, null, session)).json()).post.title, 'Mix');
});

// Out to Google and back, in the same browser: no number to compare.
async function google(at, go) {
  const state = new URL(go.headers.get('location')).searchParams.get('state');
  let res = await at('/auth/google/back?code=c&state=' + state);
  if (res.status === 303 && res.headers.get('location').startsWith('/l/')) res = await at(res.headers.get('location'), {});
  return res;
}
test('website: Google signs this browser in, and can be added to a mail account', async () => {
  const at = browser(), id = /name="r" value="([\w-]+)"/.exec(await text(at('/account')))[1];
  const done = await google(at, await at('/auth/google?r=' + id));
  assert.equal(done.headers.get('location'), '/account', await done.clone().text());
  assert.match(await text(at('/account')), /g@x\.co/);

  const other = await signIn('a@b.co');
  await env.DB.prepare('DELETE FROM ways WHERE provider = ?').bind('google').run();
  const add = await other('/account/add', { way: 'google' });
  assert.match(add.headers.get('location'), /^\/auth\/google\?r=/);
  const added = await google(other, await other(add.headers.get('location')));
  assert.equal(added.headers.get('location'), '/account?said=added', await added.clone().text());
  assert.match(await text(other('/account')), /Google/);
});
