// The same server on any machine with Node 22: DB=login.db ORIGIN=https://... node node.js
// Put it behind HTTPS. Secrets come from the environment, under the same names.
// It listens on this machine only (HOST names another address). A proxy elsewhere: PROXY=its address (commas for more).
import { createServer } from 'node:http';
import { gzipSync } from 'node:zlib';
import worker from './src/worker.js';
import { open } from './src/sqlite.js';
import { folder } from './src/files.js';
import { random, sha } from './src/util.js';

const db = process.env.DB || 'login.db';
// Shared files go beside the database unless FILES names a folder.
const env = { ...process.env, DB: open(db), FILES: folder(process.env.FILES || db + '.files') };
if (!env.ORIGIN) throw new Error('Set ORIGIN');

// The caller's address: the proxy's own entry at the end of X-Forwarded-For, and only from the proxy.
const proxies = new Set(['127.0.0.1', '::1', ...(process.env.PROXY || '').split(',').map(s => s.trim()).filter(Boolean)]);
const plain = a => (a || 'local').replace(/^::ffff:/, '');
function caller(q) {
  const from = plain(q.socket.remoteAddress);
  return proxies.has(from) && String(q.headers['x-forwarded-for'] || '').split(',').pop().trim() || from;
}

// What Cloudflare does for the Worker (wrangler.jsonc, "ratelimits"): 20 writes a minute for each address.
const counts = new Map(), salt = random();
setInterval(() => counts.clear(), 60000);
env.LIMIT = { limit: async ({ key }) => {
  const bucket = await sha(salt + ':' + key);
  const count = (counts.get(bucket) || 0) + 1;
  counts.set(bucket, count);
  return { success: count <= 20 };
} };

createServer(async (q, r) => {
  try {
    const parts = []; let size = 0;
    // Only a signed-in browser or app may send a file; everything else stays small.
    const most = /^(\/api)?\/community\/share$/.test(q.url) && /__Host-fs=|^Bearer /.test(q.headers.cookie || q.headers.authorization || '') ? 3.5e6 : 200000;
    for await (const c of q) { if ((size += c.length) > most) { r.writeHead(413).end(); return; } parts.push(c); }
    const headers = new Headers(Object.entries(q.headers).filter(([, v]) => typeof v === 'string'));
    // Never trust what a caller says its address is.
    const url = new URL(q.url, env.ORIGIN);
    if (url.pathname === '/api/daily-run') headers.delete('cf-connecting-ip');
    else headers.set('cf-connecting-ip', caller(q));
    const res = await worker.fetch(new Request(url, { method: q.method, headers, body: size ? Buffer.concat(parts) : undefined }), env);
    const out = Object.fromEntries(res.headers); if (res.headers.has('set-cookie')) out['set-cookie'] = res.headers.getSetCookie();
    let body = Buffer.from(await res.arrayBuffer());
    // Pages and answers travel packed; sound is already what it is.
    if (body.length > 1000 && /^(text\/html|application\/json)/.test(out['content-type'] || '') && /\bgzip\b/.test(q.headers['accept-encoding'] || '')) {
      body = gzipSync(body); out['content-encoding'] = 'gzip'; out.vary = 'accept-encoding'; delete out['content-length'];
    }
    r.writeHead(res.status, out).end(body);
  } catch (e) { console.error(e); r.writeHead(500).end(); }
}).listen(+(process.env.PORT || 8787), process.env.HOST || '127.0.0.1');
setInterval(() => worker.scheduled(null, env).catch(e => console.error(e)), 864e5);
