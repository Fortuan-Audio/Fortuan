/* Which version is each file really? A release may carry an older file along (on 2 Jan 2027 "1.873" still held the Windows
   installer of 1.871), so the version of a file is the OLDEST release in a row that holds the very same bytes (sha256). */
const FILES = { 'win.exe': 'Fortuan-Windows-Setup.exe', 'mac.pkg': 'Fortuan-macOS.pkg', 'linux.deb': 'Fortuan-Linux.deb', 'linux.rpm': 'Fortuan-Linux.rpm', 'linux.appimage': 'Fortuan-Linux.AppImage' };
const number = tag => (/^fortuan-(\d+\.\d+)-build\d+$/.exec(tag || '') || [])[1];

export function truth(releases, store, snap) {
  const rel = (Array.isArray(releases) ? releases : []).filter(r => r && !r.draft && !r.prerelease && number(r.tag_name)).sort((a, b) => a.published_at < b.published_at ? 1 : -1);
  const out = { win: {}, mac: {}, linux: {} };
  for (const [key, file] of Object.entries(FILES)) {
    let digest = '', version = '';
    for (const r of rel) {
      const a = (r.assets || []).find(x => x.name === file); if (!a || !a.digest) { if (digest) break; continue; }
      if (!digest) digest = a.digest; if (a.digest !== digest) break; version = number(r.tag_name);
    }
    const [sys, kind] = key.split('.'); if (version) out[sys][kind] = version;
  }
  const m = /PackageFullName"\s*:\s*"[^"]*?_(\d+)\.(\d+)\.\d+\.\d+_/.exec(typeof store == 'string' ? store : ''); if (m) out.win.store = m[1] + '.' + m[2];
  const s = (snap?.['channel-map'] || []).find(c => c?.channel?.name === 'stable' && /^\d+\.\d+$/.test(c.version)); if (s) out.linux.snap = s.version;
  return out;
}
// "v1.873 [new Files] IAMF export. A song goes out as..." -> ["IAMF export", "A song goes out as..."]; new things first, repairs last
export function news(manifest) {
  const rows = String(manifest?.changes || '').split('\n').map(l => /^v(\d+\.\d+) \[(new|better|fixed)[^\]]*\] (.+?[^.])\. (.+)$/.exec(l)).filter(Boolean).filter(m => m[1] === manifest.version);
  const rank = { new: 0, better: 1, fixed: 2 };
  return { newsver: rows.length ? manifest.version : '', news: rows.map((m, i) => [rank[m[2]], i, m[3], m[4]]).sort((a, b) => a[0] - b[0] || a[1] - b[1]).slice(0, 12).map(m => [m[2], m[3]]) };
}
// the release's own page (docs/releases/<version>.json, kept by Builds Central) wins over the list when it is there
export const told = page => (Array.isArray(page?.lines) ? page.lines : []).filter(l => typeof l == 'string' && l.trim()).slice(0, 12).map(l => { const m = /^(.{3,60}?[^.])[.:] (.+)$/.exec(l.trim()); return m ? [m[1], m[2]] : [l.trim(), '']; });
// "1.877 sha256:...": which version the disk image of Fortuan OS really is
export const osver = t => (/^(\d+\.\d+) sha256:/.exec(typeof t == 'string' ? t : '') || [])[1];
// GitHub answers only 60 questions an hour per address, and Cloudflare's addresses are shared: when it stays silent, the app's own
// update lists (plain downloads, one per system) tell the version instead
export function listed(mac, win, linux) {
  const v = m => /^\d+\.\d+$/.test(m?.version) ? m.version : '', w = v(win), l = v(linux);
  return { win: w ? { exe: w } : {}, mac: v(mac) ? { pkg: v(mac) } : {}, linux: l ? { deb: l, rpm: l, appimage: l } : {} };
}
const LISTS = 'https://github.com/Fortuan421/Fortuan/releases/download/update-lists/fortuan-native-manifest-';
const get = async (url, opt, kind) => { try { const r = await fetch(url, { ...opt, signal: AbortSignal.timeout(9000) }); return r.ok ? await r[kind]() : null; } catch { return null; } };
export async function collect(before = {}) {
  const [releases, store, snap, manifest, os] = await Promise.all([
    get('https://api.github.com/repos/Fortuan421/Fortuan/releases?per_page=30', { headers: { 'user-agent': 'fortuan-website', accept: 'application/vnd.github+json' } }, 'json'),
    get('https://displaycatalog.mp.microsoft.com/v7.0/products/9P05V47HX6KB?market=US&languages=en-us', {}, 'text'),
    get('https://api.snapcraft.io/v2/snaps/info/fortuan?fields=version', { headers: { 'Snap-Device-Series': '16' } }, 'json'),
    get('https://github.com/Fortuan421/Fortuan/releases/latest/download/fortuan-native-manifest.json', {}, 'json'),
    get('https://github.com/Fortuan421/Fortuan/releases/latest/download/Fortuan-OS-MacBook.version', {}, 'text')]);
  const now = truth(releases, store, snap);
  if (!releases) { const l = listed(...await Promise.all(['mac', 'win', 'linux'].map(k => get(LISTS + k + '.json', {}, 'json')))); for (const k in l) now[k] = { ...now[k], ...l[k] }; }
  const n = news(manifest);
  if (n.newsver) { const own = told(await get(`https://raw.githubusercontent.com/Fortuan421/Fortuan/main/docs/releases/${n.newsver}.json`, {}, 'json')); if (own.length) n.news = own; }
  now.os = osver(os) ? { img: osver(os) } : {};
  // a source that does not answer keeps what was known before
  const d = { at: new Date().toISOString() }; for (const k of ['win', 'mac', 'linux', 'os']) d[k] = { ...(before[k] || {}), ...now[k] };
  return { ...d, ...(n.news.length ? n : { newsver: before.newsver || '', news: before.news || [] }), fresh: { github: !!releases, store: !!store, snap: !!snap, notes: n.news.length > 0 } };
}
