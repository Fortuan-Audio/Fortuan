import test from 'node:test'; import assert from 'node:assert/strict'; import fs from 'node:fs';
import { truth, news, told, osver } from '../src/downloads.js'; import worker from '../src/worker.js'; import Site from '../src/render.cjs';
const start = JSON.parse(fs.readFileSync(new URL('../content.json', import.meta.url)));
const rel = (v, b, at, files) => ({ tag_name: `fortuan-${v}-build${b}`, published_at: at, assets: Object.entries(files).map(([name, digest]) => ({ name, digest })) });
const E = 'Fortuan-Windows-Setup.exe', M = 'Fortuan-macOS.pkg';
test('a release that carries an old Windows file along does not make it new', () => {
  const t = truth([rel('1.873', 2008, '2027-01-02T06', { [E]: 'w1', [M]: 'm3' }), rel('1.872', 2000, '2027-01-01', { [E]: 'w1', [M]: 'm2' }), rel('1.871', 1990, '2026-12-31', { [E]: 'w1', [M]: 'm1' }), rel('1.870', 1980, '2026-12-30', { [E]: 'w0' })]);
  assert.equal(t.win.exe, '1.871'); assert.equal(t.mac.pkg, '1.873'); });
test('drafts, trials and other tags do not count', () => assert.equal(truth([{ ...rel('1.9', 1, '2027', { [M]: 'x' }), draft: true }, { ...rel('1.8', 1, '2027', { [M]: 'x' }), prerelease: true }, { tag_name: 'update-lists', assets: [] }]).mac.pkg, undefined));
test('broken answers give nothing instead of an error', () => assert.deepEqual(truth(null, null, {}), { win: {}, mac: {}, linux: {} }));
test('Store and Snap versions are read', () => { const t = truth([], '"PackageFullName":"x.Fortuan_1.871.0.0_x64__abc"', { 'channel-map': [{ channel: { name: 'stable' }, version: '1.873' }] }); assert.equal(t.win.store, '1.871'); assert.equal(t.linux.snap, '1.873'); });
test('what is new: new things first', () => assert.deepEqual(news({ version: '1.9', changes: 'v1.9 [fixed] A bug. Gone\nv1.9 [new Files] Export. A song goes out\nv1.8 [new] Old. Old' }).news, [['Export', 'A song goes out'], ['A bug', 'Gone']]));
test('the release page lines', () => { assert.deepEqual(told({ lines: ['Export. A song goes out.', 'Only this', 7] }), [['Export', 'A song goes out.'], ['Only this', '']]); assert.deepEqual(told(null), []); });
test('typed words never become markup', () => { const S = Site.clean(start.site); for (const k in Site.TEXT) S.text[k] = '<img src=x onerror=alert(1)>"\''; assert.ok(!Site.page(Site.clean(S), start.downloads).html.includes('<img src=x')); });
test('any input gives a whole page', () => { for (const S of [null, {}, { order: ['get', 'nope', 'get'], off: { hero: 1, get: 1 }, pick: { TH: 99 }, col: { hero: 'x' } }]) { const h = Site.page(Site.clean(S), start.downloads).html; assert.ok(h.includes('data-part="hero"') && h.includes('data-part="get"')); } });
test('every choice draws a page with every download', () => { for (const c of Site.CHOICES) for (const o of c.o) { const S = Site.clean(start.site); S.pick[c.c] = o[0]; const h = Site.page(Site.clean(S), start.downloads).html; for (const k of ['exe', 'mac', 'deb', 'rpm', 'appimage']) assert.ok(h.includes('/get/' + k) || h.includes(Site.LINK[k]), c.c + o[0] + ' ' + k); } });
const shell = fs.readFileSync(new URL('../public/shell.html', import.meta.url), 'utf8'), env = { STATE: { get: async () => null }, ASSETS: { fetch: async () => new Response(shell) } }, go = u => worker.fetch(new Request(u), env);
test('the second domain leads to the first', async () => { for (const h of ['fortuanaudio.com', 'www.fortuanaudio.com', 'www.fortuan421.com']) { const r = await go(`https://${h}/get/pkg?a=1`); assert.equal(r.status, 301); assert.equal(r.headers.get('location'), 'https://fortuan421.com/get/pkg?a=1'); } });
test('download links lead to the files, unknown ones to the list', async () => { for (const k in Site.LINK) assert.equal((await go('https://fortuan421.com/get/' + k)).headers.get('location'), Site.LINK[k]); for (const k of ['nothing', 'constructor']) assert.equal((await go('https://fortuan421.com/get/' + k)).headers.get('location'), 'https://fortuan421.com/#get'); });
test('the page is filled in and closed to foreign scripts', async () => { const r = await go('https://fortuan421.com/'), h = await r.text(); assert.ok(h.includes('data-part="get"') && !h.includes('<!--page-->')); assert.match(r.headers.get('content-security-policy'), /script-src 'self'/); });
test('the version of the Fortuan OS image', () => { assert.equal(osver('1.877 sha256:47ab'), '1.877'); for (const x of [null, '', 'Not Found', '<html>']) assert.equal(osver(x), undefined); });
test('Fortuan OS is a card under the three, in every kind of download list', () => { for (const n of [1, 2, 3]) { const S = Site.clean(start.site); S.pick.DL = n; const h = Site.page(S, { ...start.downloads, os: { img: '1.877' } }).html, c = h.slice(h.indexOf('id="os"'), h.indexOf('</article>', h.indexOf('id="os"'))); for (const x of ['>1.877<', Site.LINK.os, Site.LINK.osimg, 'A test build', 'Install it', 'Use it', 'macOS asks once']) assert.ok(c.includes(x), x); } });
test('a site saved with the old Fortuan OS part still draws', () => { const S = { ...start.site, order: ['hero', 'get', 'os', 'more'], off: { os: 1 } }; assert.ok(!Site.clean(S).order.includes('os')); assert.ok(Site.page(S, start.downloads).html.includes('id="os"')); });

test('when GitHub does not answer, the update lists tell the versions', async () => {
  const was = globalThis.fetch, mac = { version: '1.878' }, win = { version: '1.877' };
  globalThis.fetch = async u => { const k = /update-lists\/.*-(\w+)\.json$/.exec(u)?.[1]; return k === 'mac' ? Response.json(mac) : k === 'win' ? Response.json(win) : new Response('', { status: 403 }); };
  try {
    const { collect } = await import('../src/downloads.js');
    const d = await collect({ win: { exe: '1.870', store: '1.871' }, mac: { pkg: '1.870' }, linux: { deb: '1.870', snap: '1.875' } });
    assert.deepEqual([d.mac, d.win, d.linux], [{ pkg: '1.878' }, { exe: '1.877', store: '1.871' }, { deb: '1.870', snap: '1.875' }]);
  } finally { globalThis.fetch = was; }
});

test('the lines for the terminal lead to scripts this site serves, as text', async () => {
  const h = Site.page(Site.clean(start.site), start.downloads).html, was = globalThis.fetch, lines = [...h.matchAll(/<code>([^<]+)<\/code>/g)].map(m => /https:\/\/\S+/.exec(m[1])[0]);
  assert.equal(lines.length, 2);
  try {
    globalThis.fetch = async u => new Response(u.endsWith('.sh') ? '#!/bin/sh\nx' : '# Installs Fortuan on Windows');
    for (const u of lines) { const r = await go(u); assert.equal(r.status, 200); assert.match(r.headers.get('content-type'), /^text\/plain/); }
    globalThis.fetch = async () => new Response('<html>busy</html>');
    for (const u of lines) { const r = await go(u); assert.equal(r.status, 302); assert.equal(r.headers.get('location'), 'https://github.com/Fortuan421/Fortuan/releases/latest/download' + new URL(u).pathname); }
  } finally { globalThis.fetch = was; }
});

test('Sign in stands in the top bar, whatever bar is chosen', () => { for (const n of [1, 2]) { const S = Site.clean(start.site); S.pick.HD = n; const h = Site.page(S, start.downloads).html; assert.ok(h.slice(0, h.indexOf('</header>')).includes('href="https://login.fortuan421.com/account">Sign in<')); } });

test('the check before each publish sees a system that dropped out', async () => {
  const { missing } = await import('../check.mjs');
  for (const n of [1, 2, 3]) { const S = Site.clean(start.site); S.pick.DL = n; assert.deepEqual(missing(Site.page(S, start.downloads).html), []); }
  const h = Site.page(Site.clean(start.site), start.downloads).html, a = h.indexOf('<article class="sys osbox"'), without = h.slice(0, a) + h.slice(h.indexOf('</article>', a) + 10);
  assert.ok(missing(without).includes('Fortuan OS is not in the download section')); assert.equal(missing('').length, 13);
});
