// Fortuan's terminal: the words it knows (see terminal.h).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "frame/frame.h"
#include "mixer/mixer.h"
#include "song/song.h"
#include "terminal/internal.h"

namespace fn::term {

namespace {

std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
std::string trim(std::string s) {
  while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
  size_t i = 0;
  while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
  return s.substr(i);
}
// words; "two words" in quotes are one
std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> out;
  std::string w;
  bool quoted = false, any = false;
  for (char c : s) {
    if (c == '"') { quoted = !quoted; any = true; continue; }
    if (!quoted && std::isspace((unsigned char)c)) {
      if (any) out.push_back(w);
      w.clear();
      any = false;
      continue;
    }
    w += c;
    any = true;
  }
  if (any) out.push_back(w);
  return out;
}
std::string join(const std::vector<std::string>& w, size_t from, size_t to) {
  std::string o;
  for (size_t i = from; i < to && i < w.size(); ++i) o += (o.empty() ? "" : " ") + w[i];
  return o;
}
std::string pad(std::string s, size_t n) {
  size_t cols = 0;
  for (unsigned char c : s) cols += (c & 0xC0) != 0x80;
  if (cols < n) s.append(n - cols, ' ');
  return s;
}

void say(Line l) { state().lines.push_back(std::move(l)); }
void say(const std::string& s, Ink ink = Ink::Text) { say(Line{{s, ink}}); }
void ok(Line rest) { rest.insert(rest.begin(), Span{"✓ ", Ink::Ok}); say(std::move(rest)); }
void fail(const std::string& s) { say(Line{{"✗ ", Ink::Bad}, {s}}); }
Span link(const std::string& shown, const std::string& runs, Ink ink = Ink::Acc) { return {shown, ink, false, runs}; }

frame::AppFrame& frameOf() { return state().app->frame(); }
ui::ArrangeScreen* arrangement() { return state().app->arrangement(); }
song::Song* theSong(bool complain = true) {
  ui::ArrangeScreen* A = arrangement();
  song::Song* s = A ? A->song() : nullptr;
  if (!s && complain) fail("No song is open.");
  return s;
}

// the tracks a name means: "bass", "lead voc" (the start of a name), "drum*", "all"
std::vector<int> find(const song::Song& s, std::string q) {
  std::vector<int> exact, starts;
  q = lower(trim(q));
  if (q.empty()) return exact;
  const bool all = q == "all" || q == "*";
  const bool star = !all && q.back() == '*';
  if (star) q.pop_back();
  for (int i = 0; i < (int)s.tracks.size(); ++i) {
    const std::string n = lower(s.tracks[(size_t)i].name);
    if (all || (!star && n == q)) exact.push_back(i);
    else if (n.rfind(q, 0) == 0) starts.push_back(i);
  }
  if (star) { exact.insert(exact.end(), starts.begin(), starts.end()); return exact; }
  if (!exact.empty()) return exact;
  if (starts.size() > 1) {  // never guess between two
    say(Line{{"? ", Ink::Warn}, {"\"" + q + "\" fits " + std::to_string(starts.size()) + " tracks. Type more, or " + q + "* for all."}});
    return {};
  }
  return starts;
}
std::vector<int> need(const song::Song& s, const std::string& q) {
  const std::string name = q.empty() ? state().at : q;
  const size_t before = state().lines.size();
  std::vector<int> f = find(s, name);
  if (f.empty() && state().lines.size() == before)
    say(Line{{"✗ ", Ink::Bad}, {name.empty() ? "Which track? Type " : "No track \"" + name + "\". Type "}, link("tracks", "tracks"), {" to see them."}});
  return f;
}

std::string dbOf(double vol) {
  const std::string t = ui::dbText(ui::faderGain((float)vol));
  return t + " dB";
}

void trackLine(const song::Track& t) {
  Line l{{"  "}, {pad(t.group ? t.name + "/" : t.name, 20), Ink::Acc, true, "cat \"" + t.name + "\""}};
  const int n = std::clamp((int)std::lround(t.vol * 16), 0, 16);
  std::string on, off;
  for (int i = 0; i < 16; ++i) (i < n ? on : off) += i < n ? "▮" : "·";
  l.push_back({on, Ink::Ok});
  l.push_back({off, Ink::Mut});
  l.push_back({"  " + pad(dbOf(t.vol), 9), Ink::Warn});
  if (t.mute) l.push_back({" muted", Ink::Bad});
  if (t.solo) l.push_back({" solo", Ink::Warn});
  say(std::move(l));
}

void help() {
  auto row = [](const char* group, const char* what) { say(Line{{"  "}, {pad(group, 14), Ink::Warn, true}, {what}}); };
  row("Look", "tracks · cat bass · cd bass · pwd · find voc");
  row("Mix", "vol bass -3 · vol pad =-12 · mute pad · solo vocal");
  row("Change", "tempo 128 · rename pad Strings · undo · redo");
  row("Everything", "commands loop · then type its id: transport.play");
  row("Help others", "doctor · report (copies it, to send)");
  row("Window", "clear · history · exit");
  say("  Mac, Linux and Windows words work too: ls, dir, cls, type, man", Ink::Mut);
  say("  Paste several lines: they wait until you type run", Ink::Mut);
}

std::vector<std::string> doctorLines() {
  const frame::FrameInfo& i = frameOf().info;
  std::vector<std::string> o;
  o.push_back("Fortuan " + std::string(i.version) + " · " + std::string(i.platform));
  o.push_back("Engine  " + std::string(i.engine));
  if (song::Song* s = theSong(false)) {
    char t[96];
    std::snprintf(t, sizeof t, "Song    %d tracks, %.5g bpm", (int)s->tracks.size(), s->bpm);
    o.push_back(t);
    if (!s->damaged.empty()) o.push_back("Damaged " + s->damaged);
  } else o.push_back("Song    none open");
  return o;
}

// computer commands: named, so that a paste made for a real terminal is called out rather than "unknown"
bool computerCommand(const std::string& w) {
  static const char* const K[] = {"sudo", "rm", "curl", "wget", "bash", "sh", "zsh", "powershell", "pwsh", "cmd", "chmod", "chown",
                                  "mkfs", "dd", "format", "del", "reg", "osascript", "ssh", "apt", "brew", "xattr", "irm", "iex",
                                  "python", "python3", "node", "git", "kill", "killall", "launchctl", "mv", "cp"};
  return std::any_of(std::begin(K), std::end(K), [&](const char* k) { return w == k; });
}
// what a PASTED line may run by id: nothing that writes files, sends the song away, quits or restarts
bool pasteMay(const std::string& id) {
  for (const char* p : {"transport.", "view.", "edit.", "track."})
    if (id.rfind(p, 0) == 0) return true;
  return false;
}
const char* const kWords[] = {"help", "tracks", "ls", "dir", "cat", "type", "cd", "pwd", "find", "vol", "mute", "unmute", "solo",
                              "unsolo", "rename", "tempo", "undo", "redo", "commands", "doctor", "report", "clear", "cls",
                              "history", "run", "cancel", "exit", "man", "version"};

size_t distance(const std::string& a, const std::string& b) {
  std::vector<std::vector<size_t>> d(a.size() + 1, std::vector<size_t>(b.size() + 1, 0));
  for (size_t i = 0; i <= a.size(); ++i) d[i][0] = i;
  for (size_t j = 0; j <= b.size(); ++j) d[0][j] = j;
  for (size_t i = 1; i <= a.size(); ++i)
    for (size_t j = 1; j <= b.size(); ++j) {
      d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] != b[j - 1])});
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
    }
  return d[a.size()][b.size()];
}

void runPasted();

// false = the line did not do what it says (a pasted run stops there)
bool exec(const std::string& line, bool pasted) {
  const std::vector<std::string> w = words(line);
  if (w.empty()) return true;
  std::string c = lower(w[0]);
  const std::string rest = join(w, 1, w.size());
  if (computerCommand(c)) {
    say(Line{{"⛔ Blocked. ", Ink::Bad, true}, {"\"" + c + "\" is a computer command, not a Fortuan one."}});
    return false;
  }
  if (c == "ls" || c == "dir") c = "tracks";
  if (c == "type") c = "cat";
  if (c == "cls") c = "clear";
  if (c == "man") c = "help";

  if (c == "help") { help(); return true; }
  if (c == "clear") { state().lines.clear(); return true; }
  if (c == "exit" || c == "quit") { closeWindow(); return true; }
  if (c == "version" || c == "doctor" || c == "report") {
    const auto d = doctorLines();
    for (const auto& s : d) say("  " + s);
    if (c == "report") {
      std::string all;
      for (const auto& s : d) all += s + "\n";
      state().app->host().setClipboardText(all);
      ok({{"Copied. Paste it to whoever helps you.", Ink::Text}});
    }
    return true;
  }
  if (c == "history") {
    const auto& h = state().history;
    for (size_t i = h.size() > 20 ? h.size() - 20 : 0; i < h.size(); ++i) say(Line{{pad(std::to_string(i + 1), 4), Ink::Mut}, {h[i]}});
    return true;
  }
  if (c == "commands") {
    const auto m = frameOf().cmds.search(rest, rest.empty() ? 20 : 40);
    for (const auto& x : m) say(Line{{"  "}, {pad(x.cmd->id, 30), Ink::Path, false, x.cmd->id}, {x.cmd->title, Ink::Mut}});
    if (m.empty()) say("Nothing matches.", Ink::Mut);
    else if (rest.empty()) say("  commands loop  finds more", Ink::Mut);
    return true;
  }
  if (c == "undo" || c == "redo") {
    song::Song* s = theSong();
    if (!s) return false;
    const std::string what = c == "undo" ? s->undoLabel() : s->redoLabel();
    if (!(c == "undo" ? s->canUndo() : s->canRedo())) { say("Nothing to " + c + ".", Ink::Mut); return true; }
    frameOf().cmds.run("edit." + c);
    ok({{(c == "undo" ? "Undone: " : "Redone: ") + what}});
    return true;
  }
  if (c == "pwd") { say("/song" + (state().at.empty() ? "" : "/" + state().at), Ink::Path); return true; }
  if (c == "tracks" || c == "cat" || c == "cd" || c == "find" || c == "vol" || c == "mute" || c == "unmute" || c == "solo" ||
      c == "unsolo" || c == "rename" || c == "tempo") {
    song::Song* s = theSong();
    if (!s) return false;
    ui::ArrangeScreen* A = arrangement();
    if (c == "tracks") {
      for (const auto& t : s->tracks) trackLine(t);
      if (s->tracks.empty()) say("No tracks yet.", Ink::Mut);
      return true;
    }
    if (c == "find") {
      const std::string q = lower(rest);
      int n = 0;
      for (const auto& t : s->tracks)
        if (lower(t.name).find(q) != std::string::npos) { trackLine(t); ++n; }
      if (!n) say("Nothing found.", Ink::Mut);
      return true;
    }
    if (c == "cd") {
      if (rest.empty() || rest == ".." || rest == "/" || rest == "~") { state().at.clear(); return true; }
      const auto f = need(*s, rest);
      if (f.empty()) return false;
      state().at = s->tracks[(size_t)f[0]].name;
      A->selectTrack(f[0]);
      return true;
    }
    if (c == "cat") {
      const auto f = need(*s, rest);
      for (int i : f) {
        const song::Track& t = s->tracks[(size_t)i];
        say(Line{{"  "}, {t.name, Ink::Acc, true}});
        say(Line{{"    volume   "}, {dbOf(t.vol), Ink::Warn}});
        std::string fx;
        for (const auto& x : t.fx) fx += (fx.empty() ? "" : " → ") + x.type + (x.on ? "" : " (off)");
        say(Line{{"    effects  "}, {fx.empty() ? "none" : fx, Ink::Path}});
        say(Line{{"    clips    "}, {std::to_string(t.clips.size()), Ink::Path}});
      }
      return !f.empty();
    }
    if (c == "tempo") {
      char now[32];
      std::snprintf(now, sizeof now, "%.5g", s->bpm);
      if (w.size() < 2) { say(Line{{"Tempo "}, {now, Ink::Warn, true}}); return true; }
      char* end = nullptr;
      const double v = std::strtod(w[1].c_str(), &end);
      if (*end || !(v >= 20 && v <= 300)) { fail("Tempo is 20 to 300."); return false; }
      A->setBpm(v);
      ok({{"Tempo "}, {now, Ink::Mut}, {" → "}, {w[1], Ink::Warn, true}});
      return true;
    }
    if (c == "vol") {
      // +3 / -3 move it, =-12 sets it; a bare number is not guessed at
      const std::string a = w.size() > 1 ? w.back() : "";
      const bool set = !a.empty() && a[0] == '=', rel = !a.empty() && (a[0] == '+' || a[0] == '-');
      char* end = nullptr;
      const double v = set || rel ? std::strtod(a.c_str() + (set ? 1 : 0), &end) : 0;
      if (!(set || rel) || !end || *end || !std::isfinite(v)) {
        say(Line{{"Try: ", Ink::Mut}, {"vol bass -3", Ink::Acc}, {" (3 dB down) or ", Ink::Mut}, {"vol bass =-12", Ink::Acc}});
        return false;
      }
      const auto f = need(*s, join(w, 1, w.size() - 1));
      if (f.empty()) return false;
      std::vector<std::pair<int, double>> to;
      for (int i : f) {
        const double g = ui::faderGain((float)s->tracks[(size_t)i].vol);
        const double g2 = set ? std::pow(10, v / 20) : g * std::pow(10, v / 20);
        to.push_back({i, ui::faderPos(std::min(g2, ui::faderGain(1)))});
      }
      std::vector<std::string> was;
      for (auto& [i, x] : to) was.push_back(dbOf(s->tracks[(size_t)i].vol));
      if (s->setTrackValues(to, "vol", {}, false)) A->edited(true);
      for (size_t k = 0; k < to.size(); ++k) {
        const song::Track& t = s->tracks[(size_t)to[k].first];
        ok({{pad(t.name, 20), Ink::Acc}, {was[k], Ink::Mut}, {" → "}, {dbOf(t.vol), Ink::Warn}});
      }
      return true;
    }
    if (c == "rename") {
      if (w.size() < 3) { say(Line{{"Try: ", Ink::Mut}, {"rename pad Strings", Ink::Acc}}); return false; }
      const auto f = need(*s, w[1]);
      if (f.size() != 1) { if (f.size() > 1) fail("One track at a time."); return false; }
      const std::string was = s->tracks[(size_t)f[0]].name, name = join(w, 2, w.size());
      if (s->renameTrack(f[0], name)) A->edited(true);
      if (state().at == was) state().at = name;
      ok({{was, Ink::Mut}, {" → "}, {name, Ink::Acc, true}});
      return true;
    }
    // mute, unmute, solo, unsolo
    const bool on = c[0] != 'u';
    const std::string key = on ? c : c.substr(2);
    const auto f = need(*s, rest);
    if (f.empty()) return false;
    std::vector<std::pair<int, bool>> to;
    for (int i : f) to.push_back({i, on});
    if (s->setTrackFlags(to, key.c_str(), key == "mute" ? "Mute" : "Solo", false)) A->edited(true);
    for (int i : f) ok({{pad(s->tracks[(size_t)i].name, 20), Ink::Acc}, {key + (on ? " on" : " off")}});
    return true;
  }
  if (c == "run") {
    if (state().pending.empty()) { say("Nothing is waiting.", Ink::Mut); return true; }
    runPasted();
    return true;
  }
  if (c == "cancel") {
    state().pending.clear();
    say("Cancelled. Nothing changed.", Ink::Mut);
    return true;
  }
  // a command of the app by its id
  frame::Registry& R = frameOf().cmds;
  if (const frame::CommandDef* d = R.find(w[0])) {
    if (pasted && !pasteMay(d->id)) { fail(d->id + " is not run from a paste. Type it yourself."); return false; }
    const std::string id = d->id, title = d->title;
    if (id == "app.terminal") return true;
    if (!R.run(id)) { fail(title + " cannot run now."); return false; }
    ok({{title}});
    return true;
  }
  std::string best;
  size_t bd = 3;
  for (const char* k : kWords)
    if (const size_t x = distance(c, k); x < bd) { bd = x; best = k; }
  Line l{{"✗ ", Ink::Bad}, {"I do not know \"" + w[0] + "\"."}};
  if (!best.empty()) { l.push_back({" Did you mean ", Ink::Mut}); l.push_back(link(best, trim(best + " " + rest))); }
  else { l.push_back({" Type ", Ink::Mut}); l.push_back(link("help", "help")); }
  say(std::move(l));
  return false;
}

// the waiting lines, one after the other; what they changed in the song is one undo step. It stops at the first that fails.
void runPasted() {
  const std::vector<std::string> todo = std::move(state().pending);
  state().pending.clear();
  song::Song* s = theSong(false);
  const size_t steps = s ? s->history().undoSteps().size() : 0;
  size_t done = 0;
  for (const std::string& l : todo) {
    if (!exec(l, true)) break;
    ++done;
  }
  if (s && theSong(false) == s) {
    if (s->squashSince(steps, "Terminal fix")) arrangement()->edited(true);
  }
  if (done < todo.size())
    say(Line{{"Stopped at line " + std::to_string(done + 1) + ". ", Ink::Bad, true}, link("undo", "undo"), {" takes back what ran."}});
  else
    say(Line{{"Done. ", Ink::Ok, true}, link("undo", "undo"), {" takes it all back."}});
}

}  // namespace

const std::vector<Line>& transcript() { return state().lines; }
const std::vector<std::string>& history() { return state().history; }
bool waiting() { return !state().pending.empty(); }

Line prompt() {
  return {{"song" + (state().at.empty() ? "" : "/" + state().at), Ink::Path}, {" ❯ ", Ink::Ok, true}};
}

void submit(const std::string& line) {
  if (!state().app) return;
  Line echo = prompt();
  echo.push_back({line});
  say(std::move(echo));
  const std::string t = trim(line);
  if (t.empty()) return;
  state().history.push_back(t);
  if (state().history.size() > 200) state().history.erase(state().history.begin());
  exec(t, false);
  trimLines();
}

void paste(const std::string& text) {
  if (!state().app) return;
  std::vector<std::string> lines;
  std::string one;
  for (char c : text + "\n") {
    if (c == '\n' || c == '\r') {
      const std::string t = trim(one);
      if (!t.empty() && t[0] != '#') lines.push_back(t);
      one.clear();
    } else one += c;
  }
  if (lines.empty()) return;
  if (lines.size() > 100) { fail("That is more than 100 lines. Nothing was taken."); return; }
  say(Line{{"Pasted " + std::to_string(lines.size()) + " lines. Nothing has run yet.", Ink::Warn, true}});
  bool bad = false;
  for (const auto& l : lines) {
    const auto w = words(l);
    const bool b = !w.empty() && (computerCommand(lower(w[0])) || lower(w[0]) == "run" || lower(w[0]) == "undo" || lower(w[0]) == "redo");
    bad = bad || b;
    say(Line{{b ? "  ⛔ " : "  • ", b ? Ink::Bad : Ink::Acc}, {l, b ? Ink::Bad : Ink::Text}});
  }
  if (bad) {
    state().pending.clear();
    say(Line{{"Blocked. ", Ink::Bad, true}, {"This is not a Fortuan fix. Do not trust whoever sent it."}});
  } else {
    state().pending = lines;
    say(Line{{"    "}, {"[ Run all ]", Ink::Ok, true, "run"}, {"    "}, {"[ Cancel ]", Ink::Mut, false, "cancel"}});
  }
  trimLines();
}

std::string suggest(const std::string& typed) {
  if (typed.empty()) return {};
  const auto& h = state().history;
  for (size_t i = h.size(); i-- > 0;)
    if (h[i].size() > typed.size() && h[i].rfind(typed, 0) == 0) return h[i].substr(typed.size());
  for (const char* k : kWords)
    if (const std::string s = k; s.size() > typed.size() && s.rfind(typed, 0) == 0) return s.substr(typed.size());
  if (const size_t sp = typed.find(' '); sp != std::string::npos && state().app) {  // a track's name after a word
    const std::string part = lower(typed.substr(typed.rfind(' ') + 1));
    if (song::Song* s = theSong(false); s && !part.empty())
      for (const auto& t : s->tracks)
        if (t.name.size() > part.size() && lower(t.name).rfind(part, 0) == 0) return t.name.substr(part.size());
  } else if (state().app && typed.find('.') != std::string::npos) {
    for (const auto& d : frameOf().cmds.all())
      if (d.id.size() > typed.size() && d.id.rfind(typed, 0) == 0) return d.id.substr(typed.size());
  }
  return {};
}

}  // namespace fn::term
