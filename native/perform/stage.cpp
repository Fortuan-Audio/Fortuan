// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: the sound (see stage.h).
#include "perform/stage.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fn::perform {
namespace {
constexpr int kNear = 20;       // frames: this close to its place is in its place
constexpr double kIn = .0005;   // seconds. a pad's sound comes in
constexpr double kOut = .003;   // the one before it goes out
constexpr double kRing = .040;  // a slice whose neighbour did not come rings out
constexpr double kDrift = .007; // a long sound may be this far off the clock before it is spliced
constexpr double kCross = .008; // a splice
constexpr double kPi = 3.14159265358979;
}  // namespace

std::unique_ptr<Set> Set::make(std::shared_ptr<const Stems> a, Section s, const Learned& l, const std::vector<Vary>& v, int cols, int rows) {
  if (!a || a->stem.empty() || a->stem.size() > Stage::STEMS || a->frames < 4096 || s.len <= 0 || s.bpm <= 0 || a->rate <= 0) return nullptr;
  if (a->lead < 0 || a->pre < 0 || (!a->seamless && a->pre < a->lead)) return nullptr;
  for (auto& x : a->stem) if ((long long)x.l.size() < a->pre + a->frames || (!x.r.empty() && x.r.size() != x.l.size())) return nullptr;
  auto o = std::make_unique<Set>();
  o->fpb = a->rate * 60 / s.bpm;
  if (std::fabs(o->fpb * s.len - (double)a->frames) > 2) o->fpb = (double)a->frames / s.len;
  const double fpb = o->fpb;
  o->table = Table(s, l, v, cols, rows);
  o->late = l.late;
  auto back = o->table.backing();
  std::sort(back.begin(), back.end());
  for (int t = 0; t < (int)a->stem.size(); ++t) {
    o->first.push_back((int)o->segs.size());
    std::vector<const Slice*> in;
    for (auto& x : s.slices) if (x.stem == t && x.at >= 0 && x.at < s.len) in.push_back(&x);
    std::stable_sort(in.begin(), in.end(), [](auto* p, auto* q) { return p->at < q->at; });
    long long at = 0;
    auto put = [&](const Slice* x, long long from, long long to, bool taken) {
      if (to <= from) return;
      Set::Seg g{x ? x->id : -1, t, x ? x->kind : -1, from, to};
      g.taken = taken;
      if (x) {
        const auto h = std::lower_bound(a->holds.begin(), a->holds.end(), x->id, [](auto& p, int id) { return p.slice < id; });
        if (h != a->holds.end() && h->slice == x->id && h->a >= 0 && h->b > h->a) g.hold0 = from - a->lead + h->a, g.hold1 = from - a->lead + h->b, g.alike = h->alike;
      }
      g.large = g.hold1 <= g.hold0 && (!x || (double)(to - from) > 1.2 * fpb);
      o->segs.push_back(g);
    };
    std::vector<int> chord;  // notes that begin together are one sound: one pad has them all or none
    bool any = false;
    for (size_t i = 0; i < in.size(); ++i) {
      const long long from = std::llround(in[i]->at * fpb), next = i + 1 < in.size() ? std::llround(in[i + 1]->at * fpb) : a->frames;
      chord.push_back(in[i]->id);
      any |= !std::binary_search(back.begin(), back.end(), in[i]->id);
      if (next <= from) continue;
      const long long to = std::clamp(std::llround((in[i]->at + in[i]->len) * fpb), from + 1, next);
      put(nullptr, at, from, false);
      for (int id : chord) o->byId.push_back({id, (int)o->segs.size()});
      put(in[i], from, next - to <= 2 ? next : to, any);
      at = o->segs.back().to;
      chord.clear(); any = false;
    }
    put(nullptr, at, a->frames, false);
  }
  o->first.push_back((int)o->segs.size());
  std::sort(o->byId.begin(), o->byId.end());
  for (auto& k : l.links) {  // whose is it, and how long are its pauses
    if (k.pad < 0 || k.pad >= Table::PADS) continue;
    std::vector<long long> at, head;
    for (int id : k.heads) if (const auto it = std::lower_bound(o->byId.begin(), o->byId.end(), std::pair<int, int>{id, -1}); it != o->byId.end() && it->first == id) head.push_back(o->segs[(size_t)it->second].from);
    std::sort(head.begin(), head.end());
    for (int id : k.slices) {
      const auto it = std::lower_bound(o->byId.begin(), o->byId.end(), std::pair<int, int>{id, -1});
      if (it != o->byId.end() && it->first == id) {
        auto& g = o->segs[(size_t)it->second];
        g.pad = k.pad; at.push_back(g.from);
        if (const auto h = std::upper_bound(head.begin(), head.end(), g.from); !head.empty()) g.run = h == head.begin() ? g.from + a->frames - head.back() : g.from - *std::prev(h);
      }
    }
    std::sort(at.begin(), at.end());
    long long most = at.empty() ? 0 : at.front() + a->frames - at.back();
    for (size_t i = 1; i < at.size(); ++i) most = std::max(most, at[i] - at[i - 1]);
    o->calm[(size_t)k.pad] = (float)std::max(4., 1.5 * (double)most / fpb);
  }
  for (auto& x : a->stem) {
    double sum = 0;
    const auto& r = x.r.empty() ? x.l : x.r;
    for (size_t i = 0; i < x.l.size(); i += 8) sum += x.l[i] * x.l[i] + r[i] * r[i];
    o->loud.push_back(sum * 8 / std::max<double>(1, (double)x.l.size()));
  }
  o->stems = std::move(a);
  o->song = std::move(s);
  return o;
}

void matchVaried(Stems& a, const Section& s, const std::vector<Vary>& v) {
  a.match.assign(a.varied.size(), 1);
  if (s.len <= 0 || a.rate <= 0) return;
  // the two filters of BS.1770, for this rate
  struct Two { double b0, b1, b2, a1, a2; };
  auto shelf = [&] { const double k = std::tan(kPi * 1681.974450955533 / a.rate), q = .7071752369554196, vh = std::pow(10, 3.999843853973347 / 20), vb = std::pow(vh, .4996667741545416), n = 1 + k / q + k * k;
    return Two{(vh + vb * k / q + k * k) / n, 2 * (k * k - vh) / n, (vh - vb * k / q + k * k) / n, 2 * (k * k - 1) / n, (1 - k / q + k * k) / n}; }();
  auto high = [&] { const double k = std::tan(kPi * 38.13547087602444 / a.rate), q = .5003270373238773, n = 1 + k / q + k * k; return Two{1, -2, 1, 2 * (k * k - 1) / n, (1 - k / q + k * k) / n}; }();
  auto loud = [&](const Sound& x, long long from, long long n) {
    double sum = 0;
    for (auto* c : {&x.l, x.r.empty() ? &x.l : &x.r}) {
      double p1 = 0, p2 = 0, q1 = 0, q2 = 0;
      for (long long i = std::max(0LL, from); i < std::min<long long>(from + n, (long long)c->size()); ++i) {
        const double in = (*c)[(size_t)i], y = shelf.b0 * in + p1;
        p1 = shelf.b1 * in - shelf.a1 * y + p2; p2 = shelf.b2 * in - shelf.a2 * y;
        const double z = high.b0 * y + q1;
        q1 = high.b1 * y - high.a1 * z + q2; q2 = high.b2 * y - high.a2 * z;
        sum += z * z;
      }
    }
    return sum;
  };
  const double fpb = (double)a.frames / s.len;
  for (auto& x : v) {
    const auto k = std::lower_bound(a.varied.begin(), a.varied.end(), x.id, [](auto& p, int id) { return p.first < id; });
    const auto o = std::find_if(s.slices.begin(), s.slices.end(), [&](auto& p) { return p.id == x.of; });
    if (k == a.varied.end() || k->first != x.id || o == s.slices.end() || o->stem < 0 || o->stem >= (int)a.stem.size()) continue;
    const long long n = std::min<long long>(std::llround(o->len * fpb), (long long)k->second.l.size() - a.lead);
    const double was = loud(a.stem[(size_t)o->stem], a.pre + std::llround(o->at * fpb), n), is = loud(k->second, a.lead, n);
    if (n > 0 && was > 1e-7 && is > 1e-7) a.match[(size_t)(k - a.varied.begin())] = (float)std::clamp(std::sqrt(was / is), .25, 2.8);
  }
}

void Stage::start(Set* s) {
  fSet = s;
  fBack.fill(false);
  fHomeAt = -1; fLeaveAt = -1;
  for (auto& x : fLane) x = {};
  fSplices = fHolds = fLost = fFrame = 0;
  fSpeed = 1;
  fLast.fill(-1e9);
  fHit.fill({});
  if (!s) return;
  fClock.start(0, 60 * s->stems->rate / s->fpb);
  s->table.restart();
  for (int t = 0; t < (int)s->stems->stem.size(); ++t) {
    Lane& x = fLane[(size_t)t];
    x.next = s->first[(size_t)t];
    if ((s->segs[(size_t)x.next].taken && !fRescue) || !fBand) continue;  // the pad plays it
    begin(x, x.next, nullptr, false, 0, 0);
    x.v[(size_t)x.now].in = 0; x.v[(size_t)x.now].own = true;
    if (++x.next == s->first[(size_t)t + 1]) x.next = s->first[(size_t)t], ++x.round;
  }
}

void Stage::leave(double at) { if (fSet) fLeaveAt = std::llround(at * fSet->fpb); }
bool Stage::gone() const { return fLeaveAt >= 0 && std::all_of(fLane.begin(), fLane.begin() + (fSet ? (long)fSet->stems->stem.size() : 0), [](auto& x) { return x.left && std::none_of(x.v.begin(), x.v.end(), [](auto& v) { return v.on; }); }); }
void Stage::enter(Set* s, double at) {
  if (!s || !fSet) { start(s); return; }
  const double was = (double)std::llround(at * fSet->fpb);
  fHomeAt = fHomeAt < 0 ? -1 : std::max(0., fHomeAt - was);
  fClock.from(was / fSet->fpb, 60 * s->stems->rate / s->fpb);
  for (auto& x : fLast) x -= at;
  fHit.fill({});
  fSet = s;
  fBias = nullptr;
  fLeaveAt = -1;
  s->table.restart();
  for (auto& x : fLane) x = {};
  for (size_t t = 0; t < s->stems->stem.size(); ++t) fLane[t].next = s->first[t];
}

void Stage::swap(Set* s) {
  if (!s || !fSet || s->stems != fSet->stems || s->segs.size() != fSet->segs.size()) { start(s); return; }
  s->table.restart();
  fSet = s;
}

// one sample of a voice at place p: the variation where it lies, the stem before and behind it
inline void Stage::look(const Voice& v, int stem, long long p, float& l, float& r) const {
  const Sound* s = v.var;
  long long q = p - v.var0;
  if (!s || q < 0 || q >= (long long)s->l.size()) {
    s = &fSet->stems->stem[(size_t)stem];
    q = p + fSet->stems->pre;
    if (fSet->stems->seamless) { const long long f = fSet->stems->frames; q = fSet->stems->pre + ((p % f) + f) % f; }
    if (q < 0 || q >= (long long)s->l.size()) { l = r = 0; return; }
  }
  l = s->l[(size_t)q];
  r = s->r.empty() ? l : s->r[(size_t)q];
}

// is g what v runs into by itself, `ahead` frames from its place p?
bool Stage::goesOn(const Voice& v, const Set::Seg& g, long long p, int ahead) const {
  if (!v.on || v.ring > kNear || v.outLen || v.cross || v.seg < 0) return false;
  long long from = g.from;
  if (v.to == fSet->stems->frames && from == 0) { if (!fSet->stems->seamless) return false; from = v.to; }
  return v.to == from && std::llabs(p + ahead - from) <= kNear;
}

// onBeat: `lead` before its beat, by the clock. Otherwise now, from the beat itself (a finger)
void Stage::begin(Lane& x, int seg, const Sound* var, bool onBeat, double ref, double now, float gain) {
  const Set::Seg& g = fSet->segs[(size_t)seg];
  const Stems& a = *fSet->stems;
  const int lead = onBeat ? a.lead : 0;
  Voice* c = x.now >= 0 ? &x.v[(size_t)x.now] : nullptr;
  if (c && !var && goesOn(*c, g, c->pos, lead)) {  // one sound with the one before
    if (c->to == a.frames && g.from == 0) c->pos -= a.frames, c->var0 -= a.frames;
    c->seg = seg; c->to = g.to; c->hold0 = g.hold0; c->hold1 = g.hold1; c->alike = g.alike;
    c->ref = ref; c->slip = 0; c->ring = -1; c->own = onBeat; c->goal = gain;
    return;
  }
  if (c && c->on && c->own && !onBeat && !var && c->seg == seg && c->ring < 0 && !c->outLen && std::llabs(c->pos - g.from) < (long long)(.06 * a.rate)) {
    c->goal = gain;
    c->own = false;  // the song had just begun it: the finger takes it over
    return;
  }
  const int in = std::max(2, onBeat && lead > 8 ? lead : (int)(kIn * a.rate)), out = std::max(in, (int)(kOut * a.rate));
  if (c && c->on) c->out = 0, c->outLen = out;
  int k = 0;
  float least = 9;
  for (int i = 0; i < (int)x.v.size(); ++i) {
    const Voice& v = x.v[(size_t)i];
    const float left = !v.on ? -1 : v.outLen ? 1 - (float)v.out / (float)v.outLen : 2;
    if (left < least) least = left, k = i;
  }
  Voice& v = x.v[(size_t)k];
  v = {};
  v.on = true; v.own = onBeat; v.seg = seg; v.var = var; v.var0 = g.from - a.lead;
  v.pos = g.from - lead; v.to = g.to; v.ref = ref; v.slip = now + lead - ref;
  if (!onBeat && v.slip > 0 && v.slip <= kNear + 1) v.pos += std::llround(v.slip), v.slip = 0;  // hardly late: as if it had begun in its place
  v.hold0 = g.hold0; v.hold1 = g.hold1; v.alike = g.alike;
  if (var) v.hold0 = v.var0 + var->hold0, v.hold1 = v.var0 + var->hold1, v.alike = var->alike;
  v.in = v.inLen = in;
  v.gain = v.goal = gain;
  x.now = k;
}

void Stage::home() {
  if (!fSet || fHomeAt >= 0) return;
  const double bar = 4 * fSet->fpb, now = fClock.beat() * fSet->fpb + fSet->stems->lead + CHUNK;
  fHomeAt = (double)std::llround((std::floor(now / bar) + 1) * bar);
}

Stage::Said Stage::hit(int pad, int at, double ago, float vel) {
  Said said;
  if (!fSet) return said;
  at = std::max(0, at);
  const double sec = at / fSet->stems->rate, fpb = fSet->fpb, beat = fClock.beat() + sec * fClock.bpm() / 60;
  const Plays p = fSet->table.hit(pad, beat - ago * fClock.bpm() / 60, fYou, fReach, fOpen, fBiasVary ? fBias : nullptr);
  if (p.kind == Plays::Home) { home(); said.kind = p.kind; said.beat = beat; return said; }
  if (pad >= 0 && pad < Table::PADS) fLast[(size_t)pad] = beat, fBack[(size_t)pad] = false;
  const float hard = strength(vel);
  if (fStrict && p.kind == Plays::Variation && fSet->table.leads(pad) < 0) return said;
  said.kind = p.kind; said.beat = beat; said.base = p.base;
  for (int i = 0; i < p.n; ++i) {
    const Play& q = p.play[(size_t)i];
    const auto it = std::lower_bound(fSet->byId.begin(), fSet->byId.end(), std::pair<int, int>{q.slice, -1});
    if (it == fSet->byId.end() || it->first != q.slice) continue;
    if (said.slice < 0) said.slice = q.slice, said.vary = q.vary;
    const Set::Seg& g = fSet->segs[(size_t)it->second];
    Due d;
    d.on = true; d.seg = it->second; d.gain = hard;
    if (q.vary >= 0) {
      const auto& all = fSet->stems->varied;
      const auto k = std::lower_bound(all.begin(), all.end(), q.vary, [](auto& a, int id) { return a.first < id; });
      if (k != all.end() && k->first == q.vary && !k->second.l.empty()) {
        d.var = &k->second;
        if (const size_t i = (size_t)(k - all.begin()); i < fSet->stems->match.size()) d.gain *= fSet->stems->match[i];
      }
    }
    const double here = beat * fpb;
    if (p.kind == Plays::Song) {
      const double after = q.after - p.play[0].after;  // what follows the hit comes in its place of the song
      d.ref = (p.place + after) * fpb;
      d.at = i ? d.ref : here + std::max(0., q.after - ago * fClock.bpm() / 60) * fpb;  // the time since the finger came down is waited already
      if (std::fabs(d.at - d.ref) <= kNear) d.at = d.ref;
      if (d.at <= here) d.frame = fFrame + at;
    } else {
      d.ref = d.at = here;
      d.frame = fFrame + at;
    }
    Lane& x = fLane[(size_t)g.stem];
    Due* room = nullptr;
    bool twice = false;
    for (auto& o : x.due) {
      if (!o.on) { if (!room) room = &o; }
      else twice |= o.seg == d.seg && o.ref == d.ref && !d.var && !o.var;  // notes of one chord
    }
    if (twice) continue;
    if (p.kind == Plays::Variation) d.gain *= x.fix();
    if (room) *room = d; else ++fLost;
  }
  if (p.kind == Plays::Song && pad < Table::PADS) fHit[(size_t)pad] = {p.place * fpb, hard};
  if (p.kind == Plays::Song) fClock.hit(p.place, p.sure, fSet->late + (fBias && pad >= 0 && pad < Bias::PADS ? fBias->late[(size_t)pad].load(std::memory_order_relaxed) : 0), ago - sec, p.room);
  else if (p.kind == Plays::Variation && fSet->table.leads(pad) < 0) fClock.spare();
  return said;
}

float Stage::Lane::fix() const {
  const double r = have > 0 ? want / have : 1;
  return r > .933 && r < 1.072 ? 1.f : (float)std::clamp(std::sqrt(r), .794, 1.259);  // .3 dB is nothing; 2 dB at most
}

// over some 4 s: how loud the stem is in the song at this place, and how loud it was played
void Stage::weigh(Lane& x, int stem, const float* l, const float* r, int n) {
  const Stems& a = *fSet->stems;
  const Sound& s = a.stem[(size_t)stem];
  const double keep = std::exp(-n / (4 * a.rate)), still = fSet->loud[(size_t)stem] * a.rate * .5;  // it begins as if all was right
  if (x.have <= 0) x.want = x.have = still;
  double want = 0, have = 0;
  const long long from = a.pre + (long long)std::fmod(std::max(0., fClock.beat() * fSet->fpb), (double)a.frames), all = (long long)s.l.size();
  for (int i = 0; i < n; i += 4) {
    have += l[i] * l[i] + r[i] * r[i];
    if (from + i < all) { const float p = s.l[(size_t)(from + i)], q = s.r.empty() ? p : s.r[(size_t)(from + i)]; want += p * p + q * q; }
  }
  x.want = x.want * keep + want * 4 + still * (1 - keep) * .1;
  x.have = x.have * keep + have * 4 + still * (1 - keep) * .1;
}

// the sound stays with the clock: a held part goes round, a long one is spliced
void Stage::keepUp(Lane& x, int stem, double now, int n) {
  if (x.now < 0) return;
  Voice& v = x.v[(size_t)x.now];
  if (!v.on || v.outLen || v.cross || v.ring >= 0 || v.seg < 0) return;
  const Stems& a = *fSet->stems;
  if (v.hold1 > v.hold0 && v.pos < v.hold1 && v.pos + n >= v.hold1) {  // needed? the end of the slice by the clock against what is left of it
    const double left = (v.ref + (double)(v.to - fSet->segs[(size_t)v.seg].from) - now) / fSpeed, have = (double)(v.to - v.pos);
    const int c = std::max(8, std::min<int>((int)(.003 * a.rate), (int)(v.hold1 - v.hold0) / 2));
    if (left - have > .002 * a.rate) {
      v.old = v.pos; v.pos -= v.hold1 - v.hold0; v.cross = v.crossLen = c; v.equal = !v.alike;
      ++fHolds;
    }
    return;
  }
  const Set::Seg& g = fSet->segs[(size_t)v.seg];
  if (!g.large || v.var) return;
  const double want = (double)g.from + now - v.ref - v.slip, off = want - (double)v.pos;
  if (std::fabs(off) <= kDrift * a.rate) return;
  const int W = (int)(kCross * a.rate), reach = std::min((int)(.006 * a.rate), (int)std::fabs(off) - 1);
  const long long goal = v.pos + std::llround(off);
  if (goal - reach < g.from || goal + reach + W > v.to) return;
  if (g.slice >= 0 && v.pos - g.from < (long long)(.03 * a.rate)) return;  // not on its attack
  double best = -9;
  long long to = goal;
  const Sound& s = a.stem[(size_t)stem];
  const float* w = s.l.data() + a.pre;
  if (v.pos + W + a.pre > (long long)s.l.size() || goal + reach + W + a.pre > (long long)s.l.size()) return;
  double aa = 1e-9;
  for (int i = 0; i < W; i += 4) aa += w[v.pos + i] * w[v.pos + i];
  for (int q = -reach; q <= reach; q += 2) {
    double ab = 0, bb = 1e-9;
    for (int i = 0; i < W; i += 4) { const double y = w[goal + q + i]; ab += w[v.pos + i] * y; bb += y * y; }
    const double c = ab / std::sqrt(aa * bb) - .0002 * std::abs(q);
    if (c > best) best = c, to = goal + q;
  }
  v.old = v.pos; v.pos = to; v.cross = v.crossLen = W; v.equal = best < .6;
  ++fSplices;
}

void Stage::mix(Lane& x, int stem, float* l, float* r, int a, int b) {
  const int ring = (int)(kRing * fSet->stems->rate);
  for (auto& v : x.v) {
    if (!v.on) continue;
    int i = a;
    // the plain way: one stretch of the stem, nothing touched
    if (!v.in && !v.cross && !v.outLen && v.ring < 0 && v.gain == 1 && v.goal == 1) {
      const int n = (int)std::min<long long>(b - a, v.to + kNear - v.pos);
      for (; i < a + n; ++i) { float p, q; look(v, stem, v.pos++, p, q); l[i] += p; r[i] += q; }
    }
    for (; i < b && v.on; ++i) {
      float p, q, g = 1;
      if (v.ring < 0 && v.pos >= v.to + kNear && !v.outLen) v.ring = 0;
      if (v.ring >= 0) {  // backwards from its end, going out: the wave has no step
        if (v.ring >= ring) { v.on = false; break; }
        look(v, stem, v.to + kNear - 1 - v.ring, p, q);
        g = (float)(.5 + .5 * std::cos(kPi * v.ring / ring));
        ++v.ring;
      } else look(v, stem, v.pos++, p, q);
      if (v.cross) {
        float p2, q2;
        look(v, stem, v.old++, p2, q2);
        const float t = (float)v.cross / (float)(v.crossLen + 1);  // of the one it leaves
        const float o = v.equal ? std::sqrt(t) : t, m = v.equal ? std::sqrt(1 - t) : 1 - t;
        p = p * m + p2 * o; q = q * m + q2 * o;
        --v.cross;
      }
      if (v.gain != v.goal) v.gain = std::fabs(v.goal - v.gain) < .004f ? v.goal : v.gain + (v.goal > v.gain ? .004f : -.004f);  // one sound goes on, struck differently: some ms
      g *= v.gain;
      if (v.in) { g *= 1 - (float)v.in / (float)(v.inLen + 1); --v.in; }
      if (v.outLen) {
        g *= 1 - (float)(v.out + 1) / (float)(v.outLen + 1);
        if (++v.out >= v.outLen) v.on = false;
      }
      l[i] += p * g; r[i] += q * g;
    }
  }
  if (x.now >= 0 && !x.v[(size_t)x.now].on) x.now = -1;
}

void Stage::lane(Lane& x, int stem, float* l, float* r, int n) {
  const double P = fClock.beat() * fSet->fpb;  // song frame at the chunk's first sample; fSpeed song frames a sample
  const int a0 = fSet->first[(size_t)stem], a1 = fSet->first[(size_t)stem + 1], lead = fSet->stems->lead;
  int at = 0;
  for (int guard = 0; guard < 64; ++guard) {
    // what comes first: something from a pad, or the stem's own next slice
    long long soon = n;
    Due* pad = nullptr;
    bool own = false;
    if (x.left) break;
    for (auto& d : x.due) {
      if (!d.on) continue;
      const long long i = std::max<long long>(at, d.frame >= 0 ? d.frame - fFrame : std::llround((d.at - P) / fSpeed));
      if (i < soon) soon = i, pad = &d;
    }
    const Set::Seg& g = fSet->segs[(size_t)x.next];
    const double ref = (double)std::llround((double)x.round * turn() + (double)g.from);
    const long long i = std::max<long long>(at, std::llround((ref - P) / fSpeed) - lead);
    if (i < soon) soon = i, own = true;
    if (fLeaveAt >= 0)
      if (const long long e = std::max<long long>(at, std::llround(((double)fLeaveAt - P) / fSpeed) - lead); e <= soon && e < n) {  // the next part comes in as this goes out: what both have stays as it is
        if ((int)e > at) keepUp(x, stem, P + at * fSpeed, (int)e - at), mix(x, stem, l, r, at, (int)e), at = (int)e;
        for (auto& v : x.v) if (v.on && !v.outLen) v.out = 0, v.outLen = std::max(2, lead > 8 ? lead : (int)(kIn * fSet->stems->rate));
        for (auto& d : x.due) d.on = false;
        x.left = true; x.now = -1;
        break;
      }
    if (soon >= n) break;
    if ((int)soon > at) keepUp(x, stem, P + at * fSpeed, (int)soon - at), mix(x, stem, l, r, at, (int)soon), at = (int)soon;
    if (own) {
      const bool left = g.taken && fRescue && g.pad >= 0 && fClock.beat() - fLast[(size_t)g.pad] > fSet->calm[(size_t)g.pad];
      const bool back = g.taken && ((fHomeAt >= 0 && ref >= fHomeAt - 1) || (g.pad >= 0 && fBack[(size_t)g.pad]));
      const Voice* c = x.now >= 0 ? &x.v[(size_t)x.now] : nullptr;
      const Hold* h = g.pad >= 0 ? &fHit[(size_t)g.pad] : nullptr;
      if (g.taken && !left && !back) {  // nobody hit it when it was learned: it goes on from the hit before, unless a variation sounds
        if (h && g.run > 0 && h->place < ref - 1 && h->place > ref - (double)g.run - 1 && !(c && c->on && c->var && !c->outLen && c->ring < 0)) begin(x, x.next, nullptr, true, ref, P + at * fSpeed, h->gain);
      } else if (fBand) begin(x, x.next, nullptr, true, ref, P + at * fSpeed);
      if (++x.next == a1) x.next = a0, ++x.round;
    } else {
      begin(x, pad->seg, pad->var, false, pad->ref, P + at * fSpeed, pad->gain);
      pad->on = false;
    }
  }
  if (at < n) keepUp(x, stem, P + at * fSpeed, n - at), mix(x, stem, l, r, at, n);
}

void Stage::render(float* l, float* r, int frames, int apart, float* al, float* ar) {
  if (!fSet) return;
  const double rate = fSet->stems->rate;
  for (int f = 0; f < frames;) {
    const int n = std::min(CHUNK, frames - f);
    if (fHomeAt >= 0 && fClock.beat() * fSet->fpb + fSpeed * n > fHomeAt - fSet->stems->lead) {  // from here on every sample is the original's
      fClock.start((fHomeAt - fSet->stems->lead) / fSet->fpb, 60 * rate / fSet->fpb);
      for (auto& x : fLane) for (auto& d : x.due) d.on = false;
      fBack.fill(true);
      fHomeAt = -1;
      ++fHomed;
    }
    float a[CHUNK] = {}, b[CHUNK] = {}, c[CHUNK] = {}, d[CHUNK] = {};
    // the clock's speed over this chunk is known only after it: use the last one, the difference is far below a sample
    fSpeed = std::max(.05, fClock.bpm() / 60 * fSet->fpb / rate);
    if (std::fabs(fSpeed - 1) < 1e-9) fSpeed = 1;
    for (int t = 0; t < (int)fSet->stems->stem.size(); ++t) {
      float p[CHUNK] = {}, q[CHUNK] = {};
      lane(fLane[(size_t)t], t, p, q, n);
      weigh(fLane[(size_t)t], t, p, q, n);
      float *x = t == apart ? c : a, *y = t == apart ? d : b;
      for (int i = 0; i < n; ++i) x[i] += p[i], y[i] += q[i];
    }
    // never over full scale; below it nothing is touched. A plain clip: loud songs have short peaks, and a limiter without delay turned
    // the whole song down after each (measured by the sound part: 0.7 dB more lost, and three times the error in the highs)
    for (int i = 0; i < n; ++i) l[f + i] += std::clamp(a[i], -1.f, 1.f), r[f + i] += std::clamp(b[i], -1.f, 1.f);
    if (apart >= 0) for (int i = 0; i < n; ++i) al[f + i] += c[i], ar[f + i] += d[i];
    fClock.go(n / rate);
    fFrame += n; f += n;
  }
}

}  // namespace fn::perform
