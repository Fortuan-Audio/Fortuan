// node builder/build.mjs: puts the builder together in builder/out, ready to publish as the artifact "Website Builder"
import fs from 'node:fs'; const at = p => new URL(p, import.meta.url), out = at('./out/'); fs.rmSync(out, { recursive: true, force: true }); fs.mkdirSync(new URL('img/', out), { recursive: true });
const cp = (a, b) => fs.copyFileSync(at(a), new URL(b, out));
for (const f of ['index.html', 'builder.css', 'builder.js', 'rounds.js', 'view.html', 'view.js']) cp('./' + f, f);
cp('../src/render.cjs', 'render.js'); for (const f of ['site.css', 'live.js', 'inter.woff2']) cp('../public/' + f, f);
for (const f of fs.readdirSync(at('../public/img/'))) if (f.endsWith('.webp')) cp('../public/img/' + f, 'img/' + f);
fs.writeFileSync(new URL('data.js', out), 'window.SITE_DATA=' + JSON.stringify(JSON.parse(fs.readFileSync(at('../content.json')))).replace(/</g, '\\u003c') + ';\n'); console.log(fs.readdirSync(out).join(' '));
