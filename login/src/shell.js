// The look of the signed-in website pages: Fortuan's flat dark. One place, so a new pick changes all of them.
import { esc, page } from './util.js';
import * as brands from './brands.js';

// Fortuan's flat theme: grey for the tools, colour only where it says something.
const STYLE = `:root{color-scheme:dark;--well:#0e0f10;--ground:#161618;--box:#1e1f20;--control:#292a2c;--line:#2d2e2f;--ink:#e4e4e6;--dim:#acacad;--accent:#4c8dff;--fill:#2f6fe6;--k:#acacad}
*{box-sizing:border-box}body{margin:0;background:var(--ground);color:var(--ink);font:15px/1.5 Inter,system-ui,sans-serif;font-variant-numeric:tabular-nums;overflow-wrap:anywhere}
header{display:flex;flex-wrap:wrap;gap:16px;align-items:center;padding:12px 18px;background:var(--box);border-bottom:1px solid var(--line)}
header a{color:var(--dim);text-decoration:none;padding:3px 0}header a[aria-current]{color:var(--ink);border-bottom:2px solid var(--accent)}header .who{margin-left:auto;color:var(--dim);font-size:13px}
.logo{width:36px;height:17px;border-radius:9px;background:var(--ink);position:relative;margin-right:8px}.logo:after{content:"";position:absolute;right:-7px;top:0;width:3px;height:17px;border-radius:2px;background:var(--ink)}
main{max-width:980px;margin:0 auto;padding:20px 16px 60px}h1{font-size:22px;font-weight:600;margin:0 0 14px}h2{font-size:15px;font-weight:600;margin:0 0 10px;display:flex;align-items:center;gap:8px}h2 svg,a.b svg{width:18px;height:18px;flex:none;fill:none;stroke:var(--k);stroke-width:1.6;stroke-linecap:round;stroke-linejoin:round}
.box{background:var(--box);border:1px solid var(--line);border-radius:3px;padding:14px;margin-bottom:12px;min-width:0}
.k-sound{--k:#3fc5b4}.k-song{--k:#e8af56}.k-preset{--k:#b18cff}.k-midi{--k:#79c65a}.k-how{--k:#4c8dff}.k-feedback{--k:#e8af56}.k-together{--k:#79c65a}.k-sounds{--k:#3fc5b4}.k-flag{--k:#ee5955}
.box[class*=" k-"]{border-left:3px solid var(--k)}svg.wave{display:block;width:100%;height:56px;fill:var(--k);background:var(--well);border-radius:1px}
.side{display:grid;grid-template-columns:170px minmax(0,1fr);gap:14px;align-items:start}.one section{display:none}.one section:target,.one>div:not(:has(:target))>section:first-child{display:block}.side nav{position:sticky;top:12px}.side nav a{display:block;padding:7px 10px;color:var(--dim);text-decoration:none;border-radius:1px}.side nav a:hover{background:var(--control);color:var(--ink)}
.cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(300px,1fr));gap:12px;align-items:start}.cards .box{margin:0}
@media(max-width:700px){.side{grid-template-columns:minmax(0,1fr)}.side nav{position:static;display:flex;flex-wrap:wrap}}
form{margin:0}input,select,textarea,button,a.b{font:inherit;color:inherit;background:var(--well);border:1px solid var(--line);border-radius:1px;padding:7px 10px;max-width:100%}
textarea{width:100%;min-height:90px;resize:vertical}button,a.b{background:var(--control);cursor:pointer;text-decoration:none;display:inline-flex;align-items:center;gap:6px}button.main{background:var(--fill);border-color:var(--fill);color:#fff}button.bad{border-color:#ee5955;color:#ee5955}a.b[aria-current]{border-color:var(--k)}
label{display:block;margin:8px 0 3px;color:var(--dim);font-size:13px}.line{display:flex;flex-wrap:wrap;gap:8px;align-items:center}.row{display:flex;flex-wrap:wrap;justify-content:space-between;gap:8px;align-items:center;border-top:1px solid var(--line);padding:9px 0}.row:first-of-type{border-top:0}
.dim{color:var(--dim);font-size:13px}.tag{font-size:12px;border-radius:1px;padding:1px 8px;background:var(--control);color:var(--ink)}.box .tag{border-bottom:2px solid var(--k)}.said{border:1px solid var(--accent);border-radius:1px;padding:8px 12px;margin-bottom:12px}a{color:var(--accent)}audio{width:100%;height:36px;margin-top:8px}p{margin:6px 0}.text{white-space:pre-wrap}`;

export const HEADERS = { 'x-robots-tag': 'noindex, nofollow, noarchive', 'referrer-policy': 'same-origin' };
const ICONS = { user: 'M12 12a4 4 0 100-8 4 4 0 000 8zM4 21c1-5 5-6 8-6s7 1 8 6', key: 'M14 10a5 5 0 11-1.5-3.6A5 5 0 0114 10zm-1 2l8 8m-3-3l-2 2', app: 'M3 5h18v14H3zM3 9h18', disk: 'M5 4h11l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6', mail: 'M3 6h18v12H3zM3 7l9 7 9-7', people: 'M9 11a3.5 3.5 0 100-7 3.5 3.5 0 000 7zM2 20c1-5 4-6 7-6s6 1 7 6M17 11a3 3 0 100-6M18 14c3 0 4 2 4 5', wave: 'M3 12h2l2-6 3 13 3-16 3 14 2-5h3', chat: 'M4 5h16v11H9l-5 4z', eye: 'M2 12s4-7 10-7 10 7 10 7-4 7-10 7S2 12 2 12zM12 15a3 3 0 100-6 3 3 0 000 6z', flag: 'M5 21V4h13l-3 4 3 4H5', keys: 'M3 5h18v14H3zM9 5v9M15 5v9M9 14v5M15 14v5', dial: 'M12 21a9 9 0 100-18 9 9 0 000 18zM12 12l4-5' };
export const icon = name => `<svg viewBox="0 0 24 24" aria-hidden="true"><path d="${ICONS[name]}"/></svg>`;
export const title = (name, text) => `<h2>${icon(name)}${esc(text)}</h2>`;
export const button = (action, label, fields = {}, kind = '') => `<form method="post" action="${action}">${Object.entries(fields).map(([k, v]) => `<input type="hidden" name="${k}" value="${esc(v)}">`).join('')}<button${kind ? ` class="${kind}"` : ''}>${esc(label)}</button></form>`;

// A signed-in page. `community` shows its tabs only to those who may enter.
export function shell(name, body, { who = '', community = false, said = '', status = 200, script = '' } = {}) {
  const link = (to, text) => `<a href="${to}"${text === name ? ' aria-current="page"' : ''}>${text}</a>`;
  const nav = `<header><i class="logo"></i>${link('/account', 'Account')}${community ? link('/community', 'Forum') + link('/community/music', 'Music and sounds') + link('/community/send', 'Send') : ''}<a href="https://fortuan421.com">Website</a><span class="who">${esc(who)}</span></header>`;
  const res = page(name, body, { status, style: STYLE + brands.STYLE + '.ways{max-width:320px}', script, headers: HEADERS, privatePage: true, oauth: true, media: true });
  // page() puts its own heading; the header goes in front of it.
  return new Response(res.body && new ReadableStream({
    async start(c) {
      const html = (await new Response(res.body).text()).replace('<main>', () => nav + '<main>' + (said ? `<p class="said" role="status">${esc(said)}</p>` : ''));
      c.enqueue(new TextEncoder().encode(html)); c.close();
    }
  }), { status, headers: res.headers });
}
