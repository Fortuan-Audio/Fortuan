// node check.mjs [address]: the download section lists every system, and every file behind it answers. wrangler runs it before each
// publish (build.command in wrangler.jsonc) and stops when it fails; with an address it reads the page that is online.
import fs from 'node:fs'; import Site from './src/render.cjs';
export const SYSTEMS = { Windows: ['store', 'exe'], Mac: ['mac'], Linux: ['snap', 'deb', 'rpm', 'appimage'], 'Fortuan OS': ['os', 'osimg'] };
// what is missing from the download section of this page, as sentences
export function missing(html) {
  const from = html.indexOf('data-part="get"'), part = from < 0 ? '' : html.slice(from, html.indexOf('</section>', from)), text = part.replace(/<[^>]*>/g, '\n'), out = [];
  for (const [name, keys] of Object.entries(SYSTEMS)) {
    if (!text.split('\n').some(l => l.trim() === name)) out.push(name + ' is not in the download section');
    for (const k of keys) if (!part.includes(`href="${Site.LINK[k]}" data-get="${k}"`)) out.push(`${name}: no link to ${k}`);
  }
  return out;
}
// '' when it answers with the file or the store's page, else why not
async function answers(key) {
  const file = Site.LINK[key].includes('/releases/latest/download/'); let why = '';
  for (let n = 0; n < 3; n++) {
    if (n) await new Promise(r => setTimeout(r, 3000 * n));
    try {
      const r = await fetch(Site.LINK[key], { headers: { range: 'bytes=0-0', 'user-agent': 'Mozilla/5.0' }, signal: AbortSignal.timeout(20000) }); r.body?.cancel();
      const size = Number(r.headers.get('content-range')?.split('/')[1] || r.headers.get('content-length'));
      if (r.ok && (!file || size > 1e6)) return ''; why = r.ok ? `only ${size} bytes` : 'answer ' + r.status;
    } catch (e) { why = e.cause?.code || e.message; }
  }
  return `${key}: ${why}, ${Site.LINK[key]}`;
}
if (import.meta.url === 'file://' + fs.realpathSync(process.argv[1] || '.')) {
  const site = process.argv[2], start = JSON.parse(fs.readFileSync(new URL('./content.json', import.meta.url)));
  const html = site ? await (await fetch(site + '/?check=' + Date.now())).text() : Site.page(start.site, start.downloads).html;
  const bad = [...missing(html), ...(await Promise.all(Object.values(SYSTEMS).flat().map(answers))).filter(Boolean)];
  console.log(bad.length ? 'NOT RIGHT:\n  ' + bad.join('\n  ') : `All ${Object.keys(SYSTEMS).length} systems are there and their downloads answer.`);
  process.exitCode = bad.length ? 1 : 0;
}
