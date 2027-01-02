import { esc, page } from './util.js';
import { NEWS_NOTICE } from './account-data.js';
import { SCRIPT as PASSKEY_SCRIPT } from './passkey.js';

const STYLE = `
:root{color-scheme:dark;--ink:#edf0f5;--dim:#aab4c2;--line:#303846;--panel:#1b222e;--accent:#a9c7ff}
*{box-sizing:border-box}body{margin:0;background:#111720;color:var(--ink);font:15px/1.5 system-ui,sans-serif}
main{width:min(1520px,100%);margin:auto;padding:clamp(16px,3vw,44px)}
h1,h2,h3,p{margin:0}h1{font-size:2rem;margin-bottom:16px}h2{font-size:1.15rem;margin-bottom:10px}h3{font-size:1rem}
p+p{margin-top:8px}a{color:var(--accent);text-underline-offset:.2em}
button,input,textarea{font:inherit;color:inherit;background:#141a24;border:1px solid #536078;border-radius:6px;padding:.5rem .7rem}
button{cursor:pointer;background:#293752}button:hover{background:#36476a}
button:disabled,button:disabled:hover{cursor:default;background:#222731;border-color:#48505c;color:#aab0ba}
:focus-visible{outline:2px solid #c0d5ff;outline-offset:3px}
button.danger{background:#552a34;border-color:#ba6574}
.summary{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(150px,100%),1fr));gap:10px;margin:0 0 18px}
.summary div,.card,aside{background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:14px;min-width:0}
.summary dt,.dim,small{color:var(--dim)}.summary dd{font-size:1.65rem;font-weight:650;margin:0;font-variant-numeric:tabular-nums}
.layout{display:grid;grid-template-columns:minmax(0,1fr) minmax(255px,300px);gap:14px;align-items:start}
section+section,.card+div,.more{margin-top:14px}.scroll{overflow:auto;max-height:34rem}
table{width:100%;border-collapse:collapse;font-size:.88rem;text-align:left;white-space:nowrap}
th,td{padding:9px 10px;border-bottom:1px solid var(--line);vertical-align:top}th{color:var(--dim);font-weight:550;position:sticky;top:0;background:var(--panel)}
td:first-child{max-width:19rem;overflow-wrap:anywhere;white-space:normal}tr.current td{background:#26354b}
.flag{color:#ffd9a1}.find{margin-bottom:10px}.find input{display:block;width:min(100%,26rem)}
.toolbar{display:flex;justify-content:space-between;align-items:center;gap:12px}
.notice{margin:0 0 12px;padding:10px 14px;border:1px solid #7899c5;border-radius:6px}
aside form,aside details,aside p{margin-top:10px}aside form label{display:block;margin:6px 0}
aside input:not([type=hidden]),aside textarea,aside button{width:100%}aside strong{overflow-wrap:anywhere}
summary{cursor:pointer;color:var(--accent)}textarea{min-height:110px;resize:vertical}
.more{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(280px,100%),1fr));gap:14px}
@media(max-width:850px){.layout{grid-template-columns:1fr}aside{grid-row:1}}
`;
const SCRIPT = `const input = document.getElementById('search');
const rows = [...document.querySelectorAll('#account-rows tr[data-search]')];
const empty = document.getElementById('no-match');
input.addEventListener('input', () => {
  const words = input.value.toLocaleLowerCase().trim().split(/\\s+/);
  let count = 0;
  for (const row of rows) {
    row.hidden = !words.every(word => row.dataset.search.includes(word));
    if (!row.hidden) count++;
  }
  empty.hidden = count > 0;
  document.getElementById('match-count').textContent = count + (count === 1 ? ' account' : ' accounts');
});
if (location.hash === '#actions') document.getElementById('actions').focus();
`;
const date = at => at ? new Date(at).toISOString().slice(0, 10) : '—';
const time = at => at ? new Date(at).toISOString().slice(0, 16).replace('T', ' ') : '—';
const val = value => esc(value || '—');
const names = new Intl.DisplayNames(['en'], { type: 'region' });
const country = code => code ? names.of(code) + ' (' + code + ')' : '—';
const person = (a, id) => `<a href="/users?person=${encodeURIComponent(a.id)}#actions"${a.id === id ? ' aria-current="true"' : ''}>${val(a.email || a.name || 'Account without email')}</a>`;
const flags = a => a.flags.length ? a.flags.join(', ') : 'OK';
const form = (action, a, content) => `<form action="/users/action" method="post"><input type="hidden" name="action" value="${action}"><input type="hidden" name="id" value="${esc(a.id)}">${content}</form>`;
const table = (headers, rows, empty, id = '') => `<div class="scroll"><table><thead><tr>${headers.map(h => `<th scope="col">${h}</th>`).join('')}</tr></thead>
  <tbody${id ? ` id="${id}"` : ''}>${rows || `<tr><td colspan="${headers.length}">${empty}</td></tr>`}</tbody></table></div>`;
const cells = values => '<tr>' + values.map(v => '<td>' + val(v) + '</td>').join('') + '</tr>';

function panel(a, owners, values) {
  if (!a) return '<p class="dim">Choose an account or a sign-in attempt.</p>';
  const resend = a.pending ? form('resend', a, `<input type="hidden" name="request" value="${esc(a.pending)}"><button>Resend sign-in mail</button>`)
    : '<p><button disabled>Resend sign-in mail</button><small>User must start sign-in again.</small></p>';
  const confirmed = a.email || 'DELETE';
  const remove = a.email && owners.includes(a.email) ? '' : `<details><summary>Delete account</summary><p>Deletes account data and signs out its computers.</p>
    ${form('delete', a, `<label for="confirm">Type <strong>${esc(confirmed)}</strong> to confirm</label><input id="confirm" name="confirm" required autocomplete="off"><button class="danger">Delete account</button>`)}</details>`;
  const write = a.email && a.news_at && a.news_notice === NEWS_NOTICE
    ? `<details${values.subject || values.body ? ' open' : ''}><summary>Write to them</summary><p>Fortuan news · opted in ${date(a.news_at)}</p>
      ${form('write', a, `<label for="subject">Subject</label><input id="subject" name="subject" maxlength="120" required value="${esc(values.subject || '')}">
       <label for="message">Message</label><textarea id="message" name="message" maxlength="2500" required>${esc(values.body || '')}</textarea><button>Send news</button>`)}</details>`
    : '<p class="dim">News mail is off.</p>';
  return `<strong>${val(a.email || a.name || 'Account without email')}</strong>
    ${resend}${a.attempt ? '<p class="dim">No account yet.</p>' : form('signout', a, '<button>Sign out all</button><small>Offline computers sign out when they reconnect.</small>') +
    form('export', a, '<button>Export data</button>') + write + remove}`;
}

export function dashboard(data, id, { message = '', values = {}, owners, enrol = '', status = 200, headers }) {
  const { rows, help, joined, recent, counts, journal } = data;
  const selected = rows.find(a => a.id === id) || help.find(a => a.id === id);
  const counters = [['Accounts', rows.length], ['New This Week', data.week], ['Active 7 Days', data.active], ['Need Help', help.length], ['Countries', data.countries]];
  const accountRows = rows.map(a => {
    const fields = [a.email, a.name, country(a.country), date(a.at), time(a.last_seen), a.version, a.system, flags(a)];
    return `<tr data-search="${esc(fields.join(' ').toLocaleLowerCase())}"${a.id === id ? ' class="current"' : ''}><td>${person(a, id)}</td>
      ${fields.slice(1).map((field, i) => `<td${i === 6 && a.flags.length ? ' class="flag"' : ''}>${val(field)}</td>`).join('')}</tr>`;
  }).join('') + (rows.length ? '<tr id="no-match" hidden><td colspan="8">No matching accounts.</td></tr>' : '<tr id="no-match"><td colspan="8">No accounts yet.</td></tr>');
  const body = `<div class="toolbar"><p class="dim">Times in UTC</p><form method="post" action="/users/logout"><button>Sign out of Users</button></form></div>
  <dl class="summary">${counters.map(([label, total]) => `<div><dt>${label}</dt><dd>${total}</dd></div>`).join('')}</dl>
  ${message ? `<p class="notice" role="status">${esc(message)}</p>` : ''}
  ${enrol ? `<p class="notice"><button id="pk" data-make="1" data-t="${enrol}">Add passkey</button> <span id="said" role="status">Sign in next time without a code.</span></p>` : ''}
  <div class="layout"><div>
    <section class="card"><h2>Accounts</h2><label class="find" for="search">Search accounts
      <input id="search" type="search" autocomplete="off" placeholder="Email, country, version…"></label>
      <p class="dim" id="match-count" aria-live="polite"></p>
      ${table(['Email', 'Name', 'Country', 'Joined', 'Last Seen', 'Version', 'System', 'State'], accountRows, '', 'account-rows')}</section>
    <section class="card"><h2>Needs Help</h2>
      ${table(['Email', 'State', 'Last Seen'], help.map(a => `<tr><td>${person(a, id)}</td><td class="flag">${esc(flags(a))}</td><td>${time(a.last_seen)}</td></tr>`).join(''), 'Nobody needs help.')}
      ${data.version ? `<small>Current version for this list · ${esc(data.version)}</small>` : ''}</section>
  </div><aside id="actions" tabindex="-1"><h2>Actions</h2>${panel(selected, owners, values)}</aside></div>
  <div class="more">
    <article class="card"><h2>Recent Sign-ups</h2>${table(['Time', 'Email', 'Way In', 'Computer'], joined.map(a => cells([time(a.at), a.email, a.joined_by, a.joined_on])).join(''), 'No sign-ups yet.')}</article>
    <article class="card"><h2>Recent Sign-ins</h2>${table(['Time', 'Email', 'Way In', 'Computer'], recent.map(a => cells([time(a.at), a.email, a.method, a.computer])).join(''), 'No sign-ins recorded.')}</article>
    <article class="card"><h2>Daily App Count</h2><p class="dim">${data.countEnabled ? 'Approximate opt-in count · today so far' : 'Daily count is off.'}</p>
      ${table(['Day', 'Reports'], counts.map(a => cells([a.day, String(a.total)])).join(''), 'No reports yet.')}</article>
    <article class="card"><h2>Recent Owner Actions</h2>${table(['Time', 'Action', 'Result'], journal.map(a => cells([time(a.at), a.action, a.result])).join(''), 'No actions recorded.')}</article>
  </div>`;
  return page('Users', body, { style: STYLE, script: enrol ? SCRIPT + PASSKEY_SCRIPT : SCRIPT, headers, status, privatePage: true });
}
