// The bug watch: a plain script, no AI (docs/bugs/README.md). It reads crash reports and what the nightly robots found, knows
// from docs/bugs/ledger.json what was seen before, and makes a branch `bug/<id>` for the most urgent new one. A repair run
// picks that up and opens the pull request.
//   node tools/bugs/watch.mjs reports OUT      WATCH_URL, WATCH_KEY: crash reports people sent -> OUT/<id>.json
//   node tools/bugs/watch.mjs monkey OUT LOG   a failed random-clicks run -> OUT/<id>.json
//   node tools/bugs/watch.mjs looks OUT DIR    findings.txt and changes.json of the picture run -> OUT/<id>.json
//   node tools/bugs/watch.mjs open OUT         GITHUB_TOKEN, GITHUB_REPOSITORY: opens the first ones, within the day's limit
//   node tools/bugs/watch.mjs text FILE        the pull request's text for docs/bugs/open/<id>.json
//   node tools/bugs/watch.mjs check            the ledger is whole (every fixed bug has its test and its lesson)
import { readFileSync, writeFileSync, mkdirSync, readdirSync, existsSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { symbolise, group } from '../../feedback/desk/crashes.js';
import { names } from '../../feedback/tools/names.mjs';

const ROOT = fileURLToPath(new URL('../../', import.meta.url));
export const LIMIT = { open: 2, day: 3 };        // findings nobody was on yet, and new ones in 24 hours: a flood cannot eat the usage
const ENOUGH = { crash: 1, froze: 2, late: 3, slow: 3 };  // reports before it counts: slow sound can be one busy computer
export const idOf = key => createHash('sha256').update(key).digest('hex').slice(0, 8);
const hash12 = id => createHash('sha256').update(id).digest('hex').slice(0, 12);  // the id itself lets anyone delete the report

export const ledger = () => JSON.parse(readFileSync(join(ROOT, 'docs/bugs/ledger.json'), 'utf8'));
export const newer = (a, b) => { const x = a.split('.').map(Number), y = b.split('.').map(Number); return (x[0] - y[0] || (x[1] || 0) - (y[1] || 0) || (x[2] || 0) - (y[2] || 0)) >= 0; };

// ---- only words the app itself has: a report is written by a stranger, and an AI reads what comes out of here
let known;
function appWords() {
  if (known) return known;
  known = new Set();
  const walk = d => { for (const f of readdirSync(d, { withFileTypes: true })) {
    if (f.isDirectory()) { if (f.name !== 'tests' && f.name !== 'res') walk(join(d, f.name)); }
    else if (/\.(cpp|h|inc)$/.test(f.name)) for (const m of readFileSync(join(d, f.name), 'utf8').matchAll(/"((?:[^"\\\n]|\\.){2,87})"/g)) known.add(m[1].trim());
  } };
  walk(join(ROOT, 'native/app'));
  return known;
}
// "-3.0s edit: Volume *" stays if "Volume" is a text of the app; anything else becomes "(a step)"
export function cleanStep(s, words = appWords()) {
  const m = /^(-\d{1,6}\.\ds )(command |edit: |window )?([^\n]{1,88}?)( x\d{1,6})?$/.exec(s);
  if (!m) return '(a step)';
  const text = m[3].replace(/[*\d]+/g, ' ').replace(/\s+/g, ' ').trim();
  const ok = !text || words.has(m[3]) || words.has(text) || [...text.split(' ')].length <= 2 && text.split(' ').every(w => words.has(w));
  return ok ? m[0] : `${m[1]}${m[2] || ''}(a step)${m[4] || ''}`;
}
const STATE = /^(no song|\d{1,5} tracks, (playing|stopped)(, Live)?(, Mixer open)?(, piano roll open)?)$/;
const WHAT = /^(SIG[A-Z]{3,5}|write fault|jump fault|read fault|stack overflow|illegal instruction|division by zero|C\+\+ exception|exception|abort|\d{1,7} (sound gaps|slow pictures) in \d{1,5} min)( (at )?0x[0-9a-f]{1,16})?$/;
export const clean = (c, words) => ({
  ...c, what: WHAT.test(c.what) ? c.what : c.kind, thread: /^[\w .-]{1,24}$/.test(c.thread) && (c.thread === 'main' || (words || appWords()).has(c.thread)) ? c.thread : 'another',
  now: STATE.test(c.now) ? c.now : '', ver: /^\d+(\.\d+){1,2}$/.test(c.ver) ? c.ver : '0.0', trail: c.trail.map(s => cleanStep(s, words)),
  stack: c.stack.filter(s => /^[\w.-]{1,40}\+0x[0-9a-f]{1,16}$/.test(s))
});

// What the ledger says about a finding: undefined = new
export function inLedger(l, key) { return l.bugs.find(b => b.keys.includes(key)); }

// Groups of crashes -> findings that need somebody
export function pick(groups, l) {
  const out = [];
  for (const g of groups) {
    const own = g.kind !== 'crash' || g.crashes[0].frames.some(f => f.name);
    if (!own) continue;                          // nothing of ours in it, or made up: no name was found in a released build
    if (g.kind === 'froze' && g.name.includes('(a step)')) continue;
    let list = g.crashes;
    const b = inLedger(l, g.key);
    if (b) {
      if (b.state !== 'fixed') continue;
      list = list.filter(c => newer(c.ver, b.fixedIn));  // it came back in a version that has the repair
    }
    if (list.length < ENOUGH[g.kind]) continue;
    const c = list[0];
    out.push({
      id: idOf(g.key), key: g.key, from: 'reports', kind: g.kind, name: g.name, count: list.length, back: b?.id, tag: idOf(g.key + (b ? '@' + b.fixedIn : '')),
      versions: [...new Set(list.map(x => x.ver))], systems: [...new Set(list.map(x => x.plat))].filter(x => /^[a-z]+-(arm64|x64)$/.test(x)),
      what: c.what, thread: c.thread, state: c.now, frames: c.frames.slice(0, 24).map(f => f.text), trail: c.trail.slice(-24),
      reports: list.slice(0, 200).map(x => hash12(x.id))
    });
  }
  return out;
}

// ---- the robots
export function monkey(log) {
  const seed = /seed[= ](\d+)/i.exec(log)?.[1], step = [...log.matchAll(/^step (\d+): .*$/gm)].at(-1)?.[0] || '';
  const kind = /ERROR: \w+Sanitizer: ([\w-]+)/.exec(log)?.[1] || /runtime error: ([^\n]{1,120})/.exec(log)?.[1] || /^FAIL .*$/m.exec(log)?.[0] || 'ended';
  const frames = [...log.matchAll(/^\s*#\d+ 0x[0-9a-f]+ in (.+?) ((?:\.\.)?\/\S+?)(:\d+)?(:\d+)?$/gm)].map(m => ({ fn: m[1], at: m[2].replace(/^.*?\/native\//, 'native/') + (m[3] || '') }));
  const own = frames.filter(f => f.at.startsWith('native/')).slice(0, 3).map(f => f.fn);
  const key = JSON.stringify(['robot', kind.replace(/\d+/g, '#'), ...own]);
  return { id: idOf(key), key, tag: idOf(key), from: 'robot', kind, name: own.join(' < ') || kind, count: 1, seed, step, frames: frames.slice(0, 24).map(f => `${f.fn}  ${f.at}`) };
}

// findings.txt lines "kind \t text \t where \t n": unreachable controls one by one, soft edges only as a number that may not grow
export function looks(text, before, changes) {
  const out = [], read = t => new Map(t.split('\n').filter(Boolean).map(l => { const p = l.split('\t'); return [p.slice(0, 3).join('\t'), +p[3]]; }));
  const now = read(text), old = read(before);
  const fresh = [...now].filter(([k]) => !k.startsWith('soft') && !old.has(k));
  // soft edges: a place's own number moves when something beside it is renamed or a pixel wider, so only a size's sum counts
  const sum = m => { const o = {}; for (const [k, n] of m) if (k.startsWith('soft')) { const at = k.split('\t')[0]; o[at] = (o[at] || 0) + n; } return o; };
  const was = sum(old), is = sum(now), worse = Object.keys(is).filter(at => is[at] > (was[at] || 0) * 1.03);
  const soft = [...now].filter(([k, n]) => worse.includes(k.split('\t')[0]) && n > (old.get(k) || 0)).sort((x, y) => y[1] - (old.get(y[0]) || 0) - x[1] + (old.get(x[0]) || 0)).slice(0, 40);
  const add = (kind, name, lines) => { const key = JSON.stringify(['looks', kind]); out.push({ id: idOf(key), key, tag: idOf(key + lines.join('\n')), from: 'looks', kind, name, count: lines.length, frames: lines }); };
  if (fresh.length) add('out of reach', `${fresh.length} controls cannot be clicked`, fresh.map(([k]) => k.replaceAll('\t', ' | ')));
  if (soft.length) add('soft', `More soft edges: ${worse.map(at => `${at}: ${was[at] || 0} -> ${is[at]}`).join(', ')}`, soft.map(([k, n]) => `${k.replaceAll('\t', ' | ')}: ${old.get(k) || 0} -> ${n}`));
  if (changes?.changes.length) add('pictures', `${changes.changes.length} changes in how Fortuan looks`, changes.changes.slice(0, 40).map((c, i) => `${i + 1}: ${c.in[0]}${c.in.length > 1 ? ` and ${c.in.length - 1} more` : ''}, ${c.px} px`));
  return out;
}

// ---- the branch, and the text of its pull request
export function text(f, run = '') {
  const list = (t, a) => a?.length ? `\n**${t}**\n\`\`\`\n${a.join('\n')}\n\`\`\`\n` : '';
  const from = { reports: `${f.count} crash report${f.count > 1 ? 's' : ''} from people`, robot: 'the nightly random clicks', looks: 'the nightly pictures' }[f.from];
  return `Found by the bug watch in ${from}. Read docs/bugs/FIX.md first and follow it.\n\n` +
    (f.back ? `**It came back:** bug ${f.back} in docs/bugs/ledger.json was called fixed.\n\n` : '') +
    `- What: ${f.kind}${f.what && f.what !== f.kind ? `, ${f.what}` : ''}${f.thread ? `, thread ${f.thread}` : ''}\n` +
    (f.versions ? `- Versions: ${f.versions.join(', ')}; systems: ${f.systems.join(', ')}\n` : '') + (f.state ? `- The app then: ${f.state}\n` : '') +
    (f.seed ? `- Again: fortuan_native_monkey_test --seed ${f.seed} --steps 3000, AddressSanitizer build; ${f.step}\n` : '') + (run ? `- Run: ${run}\n` : '') +
    list('Where', f.frames) + list('Last steps', f.trail) + `\nKey: \`${f.key.replaceAll('`', "'")}\`\nTag: ${f.tag}\n`;
}
const rank = { crash: 0, froze: 1, 'out of reach': 3, late: 4, slow: 5, soft: 7, pictures: 6 };
export const order = fs => [...fs].sort((a, b) => !!b.back - !!a.back || (rank[a.kind] ?? 2) - (rank[b.kind] ?? 2) || b.count - a.count);

export const OWN = 'found by the bug watch';
export async function open(findings, api, repo, run, now = Date.now()) {
  const prs = [];
  for (let page = 1; ; ++page) { const l = await api('GET', `/repos/${repo}/pulls?state=all&sort=created&direction=desc&per_page=100&page=${page}`); prs.push(...l); if (l.length < 100 || page > 2) break; }
  const bugs = prs.filter(p => p.head.ref.startsWith('bug/') && p.head.repo?.full_name === p.base.repo.full_name);
  // a finding is a branch; whoever repairs it opens the pull request. Nobody was on it yet = its newest commit is still the watch's own
  const fresh = [];
  // no slash at the end: Claude's cloud refuses such a path, and the branches could never be opened from there
  for (const r of await api('GET', `/repos/${repo}/git/matching-refs/heads/bug`)) {
    if (!r.ref.startsWith('refs/heads/bug/')) continue;
    const c = await api('GET', `/repos/${repo}/git/commits/${r.object.sha}`);
    if (c.message.includes(OWN)) fresh.push({ ref: r.ref.replace('refs/heads/', ''), at: Date.parse(c.committer.date) });
  }
  const today = new Set([...bugs.filter(p => now - Date.parse(p.created_at) < 864e5).map(p => p.head.ref), ...fresh.filter(b => now - b.at < 864e5).map(b => b.ref)]);
  let waiting = fresh.length, day = today.size;  // a repaired one waits for the next update and holds nothing up
  const done = [], main = (await api('GET', `/repos/${repo}/git/ref/heads/main`)).object.sha;
  for (const f of order(findings)) {
    if (fresh.some(b => b.ref === `bug/${f.id}`) || bugs.some(p => p.head.ref === `bug/${f.id}` && (p.state === 'open' || (p.body || '').includes(`Tag: ${f.tag}`)))) continue;  // somebody is on it, or looked and closed it
    if (waiting >= LIMIT.open || day >= LIMIT.day) { console.log(`waits: ${f.name}`); continue; }
    const ref = `bug/${f.id}`, base = await api('GET', `/repos/${repo}/git/commits/${main}`);
    const files = [];
    for (const [i, file] of (f.files || []).entries()) {
      const blob = await api('POST', `/repos/${repo}/git/blobs`, { content: readFileSync(file).toString('base64'), encoding: 'base64' });
      files.push({ path: `docs/bugs/open/${f.id}-${i + 1}.png`, mode: '100644', type: 'blob', sha: blob.sha });
    }
    const tree = await api('POST', `/repos/${repo}/git/trees`, { base_tree: base.tree.sha, tree: [...files, { path: `docs/bugs/open/${f.id}.json`, mode: '100644', type: 'blob', content: JSON.stringify({ ...f, files: undefined }, null, 1) + '\n' }] });
    const commit = await api('POST', `/repos/${repo}/git/commits`, { message: `Bug ${f.id}: ${OWN} [skip ci]`, tree: tree.sha, parents: [main] });
    await api('POST', `/repos/${repo}/git/refs`, { ref: 'refs/heads/' + ref, sha: commit.sha }).catch(() => api('PATCH', `/repos/${repo}/git/refs/heads/${ref}`, { sha: commit.sha, force: true }));
    console.log(`opened: ${ref} ${f.name}`);
    done.push(ref); ++waiting; ++day;
  }
  return done;
}

export function check(l, has) {
  const bad = [], keys = new Set();
  for (const b of l.bugs) {
    const say = t => bad.push(`${b.id}: ${t}`);
    if (!/^[0-9a-f]{8}$/.test(b.id) || !b.keys?.length || !b.title) say('needs id, keys and title');
    for (const k of b.keys || []) { if (keys.has(k)) say('a key that another bug has too'); keys.add(k); }
    if (!['fixed', 'watching', 'notabug'].includes(b.state)) say('state is fixed, watching or notabug');
    if (b.state === 'fixed') {
      if (!/^\d+\.\d+$/.test(b.fixedIn || '')) say('needs fixedIn');
      if (!b.cause || !b.lesson) say('needs cause and lesson');
      if (!b.test || !has(b.test)) say(`its test is not there: ${b.test}`);
    } else if (!b.why) say('needs why');
  }
  return bad;
}

const save = (dir, list) => { mkdirSync(dir, { recursive: true }); for (const f of list) { writeFileSync(join(dir, f.id + '.json'), JSON.stringify(f, null, 1)); console.log(`${f.from}: ${f.name} (${f.count})`); } };

async function main([cmd, out, arg]) {
  if (cmd === 'reports') {
    const base = (process.env.WATCH_URL || '').replace(/\/$/, ''), list = [];
    if (!base || !process.env.WATCH_KEY) { console.log('::notice::No WATCH_KEY yet: crash reports are not read'); return; }
    for (let since = Date.now() - 60 * 864e5, after = ''; ;) {
      const r = await fetch(`${base}/api/watch?since=${since}&after=${after}`, { headers: { authorization: 'Bearer ' + process.env.WATCH_KEY } });
      if (!r.ok) throw new Error(`the server says ${r.status}`);
      const page = (await r.json()).crashes;
      if (!page.length) break;
      list.push(...page); since = page.at(-1).at; after = page.at(-1).id;
    }
    const table = names(process.env.SYMBOLS || join(ROOT, 'build/symbols')), all = list.map(c => clean(c));
    for (const c of all) c.frames = symbolise(c.stack, c.stack.length ? await table(c) : undefined);
    console.log(`${all.length} reports`);
    const blind = all.filter(c => c.kind === 'crash' && !c.frames.some(f => f.name));
    if (blind.length) console.log(`${blind.length} cannot be read, no function names: ${[...new Set(blind.map(c => `${c.ver} build ${/^\d{1,9}$/.test(c.build) ? c.build : '?'} ${/^[a-z]+-(arm64|x64)$/.test(c.plat) ? c.plat : '?'}`))].join(', ')}`);
    save(out, pick(group(all), ledger()));
  } else if (cmd === 'monkey') {
    const f = monkey(readFileSync(arg, 'utf8')), b = inLedger(ledger(), f.key);
    if (b && b.state !== 'fixed') return console.log(`known: ${b.title}`);
    save(out, [{ ...f, back: b?.id, tag: idOf(f.key + (b ? '@' + b.fixedIn : '')) }]);
  } else if (cmd === 'looks') {
    const read = p => existsSync(p) ? readFileSync(p, 'utf8') : '';
    const l = ledger();
    const sheets = readdirSync(arg).filter(f => /^sheet-\d\.png$/.test(f)).map(f => join(arg, f));
    save(out, looks(read(join(arg, 'findings.txt')), read(join(arg, 'findings-good.txt')), process.env.PICTURES === 'no' ? null : JSON.parse(read(join(arg, 'changes.json')) || 'null')).filter(f => !inLedger(l, f.key)).map(f => f.kind === 'pictures' ? { ...f, files: sheets } : f));
  } else if (cmd === 'open') {
    if (!existsSync(out)) return;
    const api = async (method, path, body) => {
      const r = await fetch('https://api.github.com' + path, { method, body: body && JSON.stringify(body), headers: { authorization: 'Bearer ' + process.env.GITHUB_TOKEN, accept: 'application/vnd.github+json' } });
      if (!r.ok) throw new Error(`${method} ${path}: ${r.status} ${(await r.text()).slice(0, 300)}`);
      return r.json();
    };
    const list = readdirSync(out).filter(f => f.endsWith('.json')).map(f => JSON.parse(readFileSync(join(out, f), 'utf8')));
    if (list.length) await open(list, api, process.env.GITHUB_REPOSITORY, process.env.RUN_URL);
  } else if (cmd === 'text') {
    process.stdout.write(text(JSON.parse(readFileSync(out, 'utf8'))));
  } else if (cmd === 'check') {
    const cmake = readFileSync(join(ROOT, 'native/app/CMakeLists.txt'), 'utf8') + readFileSync(join(ROOT, 'native/CMakeLists.txt'), 'utf8');
    const bad = check(ledger(), t => { const [file, what] = t.split(': '); return existsSync(join(ROOT, file)) && !!what && readFileSync(join(ROOT, file), 'utf8').includes(what) && (!/_test\.cpp$/.test(file) || cmake.includes(file.split('/').at(-1))); });
    for (const b of bad) console.log('FAIL ' + b);
    if (bad.length) process.exit(1);
    console.log(`ok   ${ledger().bugs.length} bugs in the ledger`);
  } else { console.error('reports, monkey, looks, open, text or check'); process.exit(1); }
}
if (process.argv[1] === fileURLToPath(import.meta.url)) await main(process.argv.slice(2));
