// Sending a file straight from one member's computer to another's (WebRTC). The server only passes the two
// handshakes along and never sees the file, so a song of any size costs it a few kilobytes.
// Both need the page open. Where no direct road exists between them, a cloud link is the way.
import { HOUR, MIN, allow, esc, json, random, sql, str } from './util.js';
import { shell, title } from './shell.js';

const LIFE = 15 * MIN, MOST = 500e6;
const NAME = `COALESCE(a.artist, 'Member ' || substr(a.id, 1, 4))`;
const sdp = v => typeof v === 'string' && v.startsWith('v=0') && v.length < 12000 ? v : '';

export const forgetting = (env, id) => [sql(env, 'DELETE FROM direct WHERE sender = ?1 OR receiver = ?1', id)];

// Who can be sent to: members, not anybody who blocked you or whom you blocked.
const people = async (env, me, owners) => (await sql(env, `SELECT a.id, ${NAME} AS name FROM accounts a
  WHERE a.id <> ?1 AND (a.email IN (SELECT email FROM members) OR a.email IN (SELECT value FROM json_each(?2)))
  AND NOT EXISTS (SELECT 1 FROM blocks b WHERE (b.account = ?1 AND b.blocked = a.id) OR (b.account = a.id AND b.blocked = ?1))
  ORDER BY name LIMIT 500`, me, JSON.stringify(owners)).all()).results;

export async function handle(env, me, owners, path, req, url, input) {
  const now = Date.now();
  if (req.method === 'GET') {
    if (path === 'send/people') return json({ people: await people(env, me, owners) });
    if (path === 'send/inbox') return json({ files: (await sql(env, `SELECT d.id, ${NAME} AS "from", d.name, d.size, d.offer FROM direct d JOIN accounts a ON a.id = d.sender
      WHERE d.receiver = ? AND d.answer IS NULL AND d.until > ? ORDER BY d.until`, me, now).all()).results });
    if (path === 'send/state') {
      const d = await sql(env, 'SELECT answer FROM direct WHERE id = ? AND sender = ? AND until > ?', url.searchParams.get('id') || '', me, now).first();
      return d ? json({ answer: d.answer }) : json({ error: 'Gone' }, 410);
    }
    return null;
  }
  const b = await input(req, 24000);
  if (path === 'send') {
    const name = str(b.name, 120).replace(/[/\\"]/g, ''), size = +b.size, offer = sdp(b.offer);
    if (!name || !offer || !(size > 0 && size <= MOST)) return json({ error: 'Pick a file up to 500 MB' }, 400);
    if (!(await people(env, me, owners)).some(p => p.id === b.to)) return json({ error: 'Pick a person' }, 400);
    if (!await allow(env, 'direct:' + me, 30, HOUR)) return json({ error: 'Too many, try in an hour' }, 429);
    const id = random(12);
    await env.DB.batch([sql(env, 'DELETE FROM direct WHERE until < ? OR (sender = ? AND receiver = ?)', now, me, b.to),
      sql(env, 'INSERT INTO direct (id, sender, receiver, name, size, offer, until) VALUES (?,?,?,?,?,?,?)', id, me, b.to, name, size, offer, now + LIFE)]);
    return json({ id });
  }
  if (path === 'send/answer') {
    const answer = sdp(b.answer);
    const r = answer && await sql(env, 'UPDATE direct SET answer = ? WHERE id = ? AND receiver = ? AND answer IS NULL AND until > ?', answer, str(b.id, 40), me, now).run();
    return r?.meta.changes ? json({ ok: true }) : json({ error: 'Gone' }, 410);
  }
  if (path === 'send/done') {
    await sql(env, 'DELETE FROM direct WHERE id = ? AND (sender = ?2 OR receiver = ?2)', str(b.id, 40), me).run();
    return json({ ok: true });
  }
  return null;
}

export async function view(env, me, owners, who) {
  const list = await people(env, me, owners);
  return shell('Send', `<form class="box k-song" id="send">${title('people', 'Send a file to a person')}<label for="to">To</label><select id="to" required>${list.map(p => `<option value="${esc(p.id)}">${esc(p.name)}</option>`).join('')}</select><label for="f">File, up to 500 MB</label><input id="f" type="file" required><p><button class="main"${list.length ? '' : ' disabled'}>Send</button></p><p id="said" role="status">${list.length ? '' : 'Nobody to send to yet.'}</p><p class="dim">It goes straight from your computer to theirs and is not kept here. Both keep this page open. They see your network address, as in a video call.</p></form>
    <section class="box k-sound">${title('disk', 'Coming to you')}<div id="in"><p class="dim">Nothing yet.</p></div></section>`, { ...who, script: SCRIPT });
}

// The browser's side. Handshakes are whole (no trickling), so one message each way is enough.
const SCRIPT = `const $=id=>document.getElementById(id),say=t=>$('said').textContent=t,wait=ms=>new Promise(r=>setTimeout(r,ms));
const api=async(p,body)=>{const r=await fetch('/community/'+p,body?{method:'POST',headers:{'content-type':'application/json'},body:JSON.stringify(body)}:{});return r.json()};
const peer=()=>new RTCPeerConnection({iceServers:[{urls:'stun:stun.cloudflare.com:3478'}]});
const whole=async(pc,d)=>{await pc.setLocalDescription(d);if(pc.iceGatheringState!=='complete')await new Promise(r=>{pc.onicegatheringstatechange=()=>pc.iceGatheringState==='complete'&&r();setTimeout(r,4000)});return pc.localDescription.sdp};
const FAIL='No direct road between your computers. Share a cloud link instead.',mb=n=>(n/1e6).toFixed(1)+' MB';
let busy=false;
$('send').onsubmit=async e=>{e.preventDefault();if(busy)return;const x=$('f').files[0];if(!x)return;busy=true;const pc=peer();
try{const ch=pc.createDataChannel('file');ch.binaryType='arraybuffer';ch.bufferedAmountLowThreshold=1e6;
const made=await api('send',{to:$('to').value,name:x.name,size:x.size,offer:await whole(pc,await pc.createOffer())});if(made.error)throw made.error;
say('Waiting for them to press Receive. Keep this page open.');
let a;for(let i=0;i<300&&!a;i++){await wait(3000);const s=await api('send/state?id='+made.id);if(s.error)throw 'Not picked up in time.';a=s.answer}if(!a)throw 'Not picked up in time.';
await pc.setRemoteDescription({type:'answer',sdp:a});
await new Promise((ok,no)=>{ch.onopen=ok;setTimeout(()=>no(FAIL),20000)});
for(let at=0;at<x.size;at+=16384){if(ch.bufferedAmount>4e6)await new Promise((r,no)=>{ch.onbufferedamountlow=r;ch.onclose=()=>no('The other side went away.')});ch.send(await x.slice(at,at+16384).arrayBuffer());if(!(at%1048576))say('Sending '+mb(at)+' of '+mb(x.size))}
await new Promise((ok,no)=>{ch.onmessage=ok;ch.onclose=()=>no('The other side went away.')});say('Sent.');api('send/done',{id:made.id})}
catch(err){say(typeof err==='string'?err:'Did not go through. Try again.')}pc.close();busy=false};
async function receive(f,line){const pc=peer();try{line.textContent='Connecting';
pc.ondatachannel=e=>{const ch=e.channel;ch.binaryType='arraybuffer';const parts=[];let got=0;ch.onmessage=m=>{parts.push(m.data);got+=m.data.byteLength;line.textContent=mb(got)+' of '+mb(f.size);
if(got>=f.size){ch.send('ok');const a=document.createElement('a');a.href=URL.createObjectURL(new Blob(parts));a.download=f.name;a.className='b';a.textContent='Save '+f.name;line.replaceChildren(a);setTimeout(()=>pc.close(),2000)}}};
await pc.setRemoteDescription({type:'offer',sdp:f.offer});const r=await api('send/answer',{id:f.id,answer:await whole(pc,await pc.createAnswer())});if(r.error)throw 0;
setTimeout(()=>{if(pc.connectionState!=='connected'&&line.textContent==='Connecting')line.textContent=FAIL},20000)}catch(e){line.textContent='Did not go through. Ask them to send again.'}}
const seen=new Set();
async function look(){if(!document.hidden){const r=await api('send/inbox').catch(()=>({}));for(const f of r.files||[]){if(seen.has(f.id))continue;if(!seen.size)$('in').replaceChildren();seen.add(f.id);
const row=document.createElement('div'),text=document.createElement('span'),line=document.createElement('span'),go=document.createElement('button');row.className='row';text.textContent=f.from+': '+f.name+' ('+mb(f.size)+')';go.textContent='Receive';go.onclick=()=>receive(f,line);line.append(go);row.append(text,line);$('in').append(row)}}
setTimeout(look,8000)}look();`;
