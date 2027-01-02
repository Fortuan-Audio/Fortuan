/* fortuan421.com on Cloudflare's free plan: the page, /downloads.json (newest version per system) and /get/<file> (links that never change).
   Every 20 minutes it looks for a new version, so a release shows on the page without anybody publishing the page again. */
import { collect } from './downloads.js';
import site from './render.cjs';
import start from '../content.json' with { type: 'json' };
const HOME = 'fortuan421.com';
// /install.sh and /install.ps1: the newest release's own scripts, as text anybody can read. If GitHub gives something else, the visitor is sent there
const SCRIPT = { '/install.sh': '#!/bin/sh', '/install.ps1': '# Installs Fortuan' };
async function script(path) {
  const from = 'https://github.com/Fortuan421/Fortuan/releases/latest/download' + path;
  try {
    const r = await fetch(from, { signal: AbortSignal.timeout(9000) }), t = r.ok ? await r.text() : '';
    if (t.startsWith(SCRIPT[path]) && t.length < 60000) return new Response(t, { headers: { 'content-type': 'text/plain; charset=utf-8', 'cache-control': 'public, max-age=60', 'x-content-type-options': 'nosniff' } });
  } catch { /* below */ }
  return Response.redirect(from, 302);
}
async function known(env) { try { return JSON.parse(await env.STATE.get('downloads')) || start.downloads; } catch { return start.downloads; } }
export default {
  async scheduled(_, env) {
    const old = await known(env), d = await collect(old), bare = x => JSON.stringify({ ...x, at: 0, fresh: 0 });
    if (bare(d) !== bare(old)) await env.STATE.put('downloads', JSON.stringify(d));   // the free plan allows 1000 writes a day
  },
  async fetch(req, env) {
    const u = new URL(req.url);
    if (['www.' + HOME, 'fortuanaudio.com', 'www.fortuanaudio.com'].includes(u.hostname)) return Response.redirect('https://' + HOME + u.pathname + u.search, 301);
    if (u.pathname === '/downloads.json') return Response.json(await known(env), { headers: { 'cache-control': 'public, max-age=300', 'access-control-allow-origin': '*' } });
    if (Object.hasOwn(SCRIPT, u.pathname)) return script(u.pathname);
    const g = /^\/get\/([a-z]+)$/.exec(u.pathname);
    if (g) return Object.hasOwn(site.LINK, g[1]) ? Response.redirect(site.LINK[g[1]], 302) : Response.redirect('https://' + HOME + '/#get', 302);
    if (u.pathname === '/' || u.pathname === '/index.html') {
      const shell = await env.ASSETS.fetch(new URL('/shell', req.url)); if (!shell.ok) return shell;
      const p = site.page(start.site, await known(env));
      const html = (await shell.text()).replace('<!--cls-->', () => p.cls).replace('<!--page-->', () => p.html);
      return new Response(html, { headers: { 'content-type': 'text/html; charset=utf-8', 'cache-control': 'public, max-age=300', 'content-security-policy': "default-src 'none'; img-src 'self'; style-src 'self' 'unsafe-inline'; font-src 'self'; script-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'", 'x-content-type-options': 'nosniff', 'referrer-policy': 'strict-origin-when-cross-origin', 'strict-transport-security': 'max-age=31536000' } });
    }
    return env.ASSETS.fetch(req);
  }
};
