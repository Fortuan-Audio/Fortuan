export const MIN = 60e3, HOUR = 36e5, DAY = 864e5;
const enc = new TextEncoder();
export const bytes = s => enc.encode(s);
export const b64 = b => btoa(String.fromCharCode(...new Uint8Array(b))).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
export const unb64 = s => Uint8Array.from(atob(String(s).replace(/-/g, '+').replace(/_/g, '/')), c => c.charCodeAt(0));
export const random = (n = 32) => b64(crypto.getRandomValues(new Uint8Array(n)));
export const sha = async s => b64(await crypto.subtle.digest('SHA-256', typeof s === 'string' ? bytes(s) : s));
export const str = (v, max) => typeof v === 'string' ? v.replace(/[\u0000-\u001f\u007f-\u009f\u200e\u200f\u202a-\u202e\u2066-\u2069]/g, '').trim().slice(0, max) : '';
export const esc = s => String(s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
export const address = v => { const a = str(v, 255).toLowerCase(); return a.length < 255 && /^[^\s@<>",;]+@[^\s@<>",;]+\.[^\s@<>",;]{2,}$/.test(a) ? a : ''; };
// OWNER_EMAIL may name several addresses, commas between. The first is the one the owner's sessions and warnings use.
export const addresses = v => [...new Set(String(v || '').split(',').map(address).filter(Boolean))];

export const sql = (env, q, ...v) => env.DB.prepare(q).bind(...v);

// True while `key` was used fewer than `max` times in `span`; counts this use.
export async function allow(env, key, max, span) {
  const k = await sha(key), now = Date.now();
  const r = await sql(env, 'INSERT INTO hits (k, at) SELECT ?1, ?2 WHERE (SELECT COUNT(*) FROM hits WHERE k = ?1 AND at > ?3) < ?4', k, now, now - span, max).run();
  return !!r.meta.changes;
}

const HEADERS = { 'cache-control': 'no-store', 'x-content-type-options': 'nosniff', 'referrer-policy': 'no-referrer', 'strict-transport-security': 'max-age=31536000' };
export const json = (v, status = 200) => new Response(JSON.stringify(v), { status, headers: { ...HEADERS, 'content-type': 'application/json' } });

// Plain pages; how they look is Ilja's pick, still to come.
export function page(title, body, { status = 200, script = '', headers = {}, style = '', privatePage = false, oauth = !privatePage, media = false, extra = '' } = {}) {
  const nonce = random(12);
  const html = `<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>${esc(title)} · Fortuan</title>${privatePage ? '<meta name="robots" content="noindex,nofollow,noarchive">' : ''}
<style nonce="${nonce}">${style || `body{font:16px/1.5 system-ui,sans-serif;background:#14161b;color:#e8e9ec;margin:0;display:grid;place-items:center;min-height:100vh}
main{width:min(340px,90vw);text-align:center}h1{font-size:20px}input,button,a.b{box-sizing:border-box;width:100%;font:inherit;padding:11px;margin:5px 0;border-radius:9px;border:1px solid #3a3e47;background:#1d2027;color:inherit;display:block;text-decoration:none;cursor:pointer}
button.main{background:#e8e9ec;color:#14161b;border-color:#e8e9ec}.n{font-size:34px;letter-spacing:6px;font-variant-numeric:tabular-nums}.q{color:#9a9ea8;font-size:14px}input[type=checkbox]{display:inline;width:auto;margin-right:.45em;accent-color:#b9d1ff}`}${extra}</style>
<main><h1>${esc(title)}</h1>${body}</main>${script ? `<script nonce="${nonce}">${script}</script>` : ''}</html>`;
  return new Response(html, { status, headers: { ...HEADERS, ...headers, 'content-type': 'text/html; charset=utf-8', 'content-security-policy': `default-src 'none'; style-src 'nonce-${nonce}'; script-src 'nonce-${nonce}'; connect-src 'self'; img-src 'self'; font-src 'self'; form-action 'self'${!oauth ? '' : ' https://accounts.google.com https://github.com https://discord.com https://login.microsoftonline.com'}${media ? "; media-src 'self'" : ''}; frame-ancestors 'none'; base-uri 'none'` } });
}
