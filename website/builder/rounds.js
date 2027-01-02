'use strict';
/* Rounds: the shared rounds script for every pick page of Fortuan (Ilja, 30 Dec 2026).
   Three rounds are lined up: the open one never changes, the two behind it are chosen again after every answer.
   No AI, no network, no drawing. A page brings its questions, its saving and its look. How to load it: memory picker-pages.md.

   const R = Rounds.start({
     size: 5,                          // questions in a round
     saved: [docs],                    // the round documents saved before: {n, at, items, done, held}
     items: () => [{id, topic, back, seen, need, ...yours}],
                                       // every question that may be asked NOW, looked up again after each answer. Leave out what is decided.
                                       // back: it returns after "not sure" (give it another choice or situation). seen: 1 asked before, 2 asked last round. need: [ids to answer first]
     value: x => 0..1,                 // what an answer would teach. Rounds.teach(taste, x) does this from qualities
     answered: (item, i, n) => bool,   // is question i of round n answered
     save: (n, doc|null) => {}         // keep the round, null = remove it
   });
   R.n  R.items  R.next ([[...],[...]])  R.left (still in stock, both next rounds counted)  R.low (Claude must write more)  R.full  R.empty
   R.refresh()  after every answer, undo and new stock        R.go()  close this round, open the next
   R.back()     the round before opens again, answers kept    R.held  true: Ilja went back to it, so never close it by yourself */
const Rounds=(()=>{
const AHEAD=2;
// The lined-up rounds. Same questions and answers in, same rounds out.
function plan({items,size=5,ahead=AHEAD,value=()=>.5,busy=[],done=()=>false}){
 const out=[],used=new Set(busy),all=items.map((x,i)=>({x,i,v:Math.max(0,Math.min(1,+value(x)||0))}));
 for(let r=0;r<ahead;r++){const round=[],topics={};let back=0;
  while(round.length<size){let best=null,bs=-1e9;
   for(const c of all){const{x}=c;if(used.has(x.id)||(x.need||[]).some(k=>!done(k)))continue;
    // what came back goes first, but never fills more than half a round; new ones go before ones asked earlier; one of each topic
    const tier=x.back?(back<Math.ceil(size/2)?3:-1):x.seen==2?0:x.seen?1:2,s=tier*10+c.v*2-(topics[x.topic]||0)*1.5-c.i*1e-4;if(s>bs){bs=s;best=c}}
   if(!best)break;used.add(best.x.id);if(best.x.back)back++;topics[best.x.topic]=(topics[best.x.topic]||0)+1;round.push(best.x)}
  if(!round.length)break;out.push(round)}
 return out}
// A small taste for pages without Design Lab's: which end of each quality wins, and how sure. events = the lab-events of CONNECT.md
function taste(events){const t={};for(const e of events||[]){if(!e?.won||!e.lost?.length||e.none)continue;for(const l of e.lost)for(const q of new Set([...Object.keys(e.won.q||{}),...Object.keys(l.q||{})])){const d=(+e.won.q?.[q]||0)-(+l.q?.[q]||0);if(!d)continue;const x=t[q]??={s:0,n:0},w=(e.same?.2:1)/e.lost.length;x.s+=e.same?0:d*w;x.n+=Math.abs(d)*w}}
 return Object.fromEntries(Object.entries(t).map(([q,x])=>[q,{v:x.n?x.s/x.n:0,sure:Math.abs(x.s)/(x.n+1.5)}]))}
// How much an answer teaches: choices far apart on a quality the taste is not sure about. x.q = the qualities of each choice
function teach(t,x){const L=(x.q||[]).filter(Boolean);if(L.length<2)return.5;let s=0,m=0;for(const q of new Set(L.flatMap(Object.keys))){const v=L.map(o=>+o[q]||0),far=(Math.max(...v)-Math.min(...v))/2;s+=far*(1-(t?.[q]?.sure||0));m+=far}return m?Math.min(1,.7*s/m+.3*Math.min(1,s)):.4}
function start(o){const size=o.size||5,docs=new Map((o.saved||[]).filter(d=>Number.isInteger(d?.n)&&Array.isArray(d.items)&&d.items.length).map(d=>[d.n,{...d}]));
 const save=d=>o.save(d.n,{...d}),ans=(d,i)=>!!o.answered(d.items[i],i,d.n),any=d=>d.items.some((_,i)=>ans(d,i));
 const S={n:0,items:[],next:[],left:0,low:false,cur:null,
  refresh(){const busy=[...docs.values()].filter(d=>!d.done).flatMap(d=>d.items.filter((_,i)=>!ans(d,i)).map(x=>x.id)),all=o.items().filter(x=>!busy.includes(x.id));
   S.next=plan({items:all,size,ahead:AHEAD,value:o.value,busy,done:o.done||(()=>true)});S.left=all.length;S.low=all.length<size*3;return S},
  // the first round that is not closed; when there is none, the first lined-up one opens, exactly as it stood
  open(line){let d=[...docs.values()].filter(d=>!d.done).sort((a,b)=>a.n-b.n)[0];if(!d){if(!line){S.refresh();line=S.next[0]}if(line){d={n:Math.max(o.from||0,...docs.keys())+1,at:Date.now(),items:line,done:0};docs.set(d.n,d);save(d)}}
   S.cur=d||null;S.n=d?d.n:Math.max(o.from||0,...docs.keys())+1;S.items=d?d.items:[];return S.refresh()},
  go(){const d=S.cur,line=S.refresh().next[0];if(d){d.done=Date.now();d.held=0;save(d)}return S.open(line)},
  // an accidental "next" loses nothing: the round before opens as it was; the one left goes back into the stock unless it has answers
  back(){const p=docs.get(S.n-1);if(!p)return S;const d=S.cur;if(d&&!any(d)){docs.delete(d.n);o.save(d.n,null)}p.done=0;p.held=1;save(p);return S.open()},
  keep(x){if(S.cur){Object.assign(S.cur,x);save(S.cur)}return S},
  get canBack(){return docs.has(S.n-1)},get held(){return!!S.cur?.held},get empty(){return!S.cur},get full(){return!!S.cur&&S.items.every((_,i)=>ans(S.cur,i))},
  get docs(){return docs}};
 return S.open()}
return{plan,start,taste,teach,AHEAD}})();
if(typeof module!='undefined')module.exports=Rounds;
