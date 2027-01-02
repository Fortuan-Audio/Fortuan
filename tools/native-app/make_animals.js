// Writes native/app/arrange/animals_data.inc from the drawings in docs/assistant/team/animals.js.
//   node tools/native-app/make_animals.js
'use strict';
const fs = require('fs'), path = require('path'), vm = require('vm');
const root = path.join(__dirname, '../..');
const A = vm.runInNewContext(fs.readFileSync(path.join(root, 'docs/assistant/team/animals.js'), 'utf8') + ';ANIMALS');
const keys = ['fennec', 'bat', 'owl', 'cat', 'ibis', 'jackal', 'octopus', 'axolotl',
  'falcon', 'scarab', 'cobra', 'hippo', 'croc', 'frog', 'hare', 'raven', 'bear', 'spider', 'bee', 'dolphin', 'whale', 'elephant', 'lyrebird', 'tortoise', 'peacock', 'horse', 'chameleon', 'rooster', 'woodpecker', 'butterfly'];  // the order of ui::Animal
const n = v => (Number.isInteger(v) ? v + '.f' : v + 'f');
const list = L => (L.length ? '{' + L.map(d => JSON.stringify(d)).join(',\n     ') + '}' : '{}');
const out = keys.map(k => {
  const a = A[k];
  return `  {0xff${a.ink.slice(1)},  // ${k}
    ${list(a.s)},
    ${list(a.m)},
    {${a.e.map(e => `{${e.map(n).join(', ')}}`).join(', ')}},
    ${list(a.f)},
    {${a.move.map(m => `{${m[0]}, ${m.slice(1).map(n).join(', ')}}`).join(', ')}},
    ${(a.b || []).length ? '{' + a.b.map(([d, v]) => `{${JSON.stringify(d)}, ${n(v)}}`).join(',\n     ') + '}' : '{}'}},`;
});
fs.writeFileSync(path.join(root, 'native/app/arrange/animals_data.inc'),
  `// Made by tools/native-app/make_animals.js from docs/assistant/team/animals.js. Do not edit.\n${out.join('\n')}\n`);
