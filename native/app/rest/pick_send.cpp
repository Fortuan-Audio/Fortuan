// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: picks sent by themselves. See pick_send.h.
#include "rest/pick_send.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/app_core.h"
#include "core/ui/view.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "labs/lab_folder.h"
#include "rest/picks_page.h"

namespace fn::rest {
using frame::Json;
namespace {

// The settings whose change is a pick made in Fortuan. Text ones send the parts that are new.
constexpr const char* kWatched[] = {"picker.marks", "picker.duels", "scalelab.done", "scalelab.notes", "scalelab.from",
                                    "names.mine", "names.marks", "names.songMarks"};

std::filesystem::path at(const std::string& p) { return std::filesystem::path(std::u8string(p.begin(), p.end())); }

std::set<std::string> pieces(const std::string& s) {
  std::set<std::string> r;
  std::string one;
  for (char c : s + "\n") {
    if (c == '\n' || c == ',' || c == ';') { if (!one.empty()) r.insert(one); one.clear(); }
    else one += c;
  }
  return r;
}

}  // namespace

PickSend::PickSend(std::string dir, frame::Prefs& prefs, std::unique_ptr<ai::Http> http, std::unique_ptr<ai::KeyStore> keys)
    : fDir(std::move(dir)), fPrefs(prefs), fHttp(std::move(http)), fKeys(std::move(keys)) {
  load();
}

PickSend::~PickSend() {
  if (fHttp) fHttp->stop = true;
  fJobs.reset();
}

void PickSend::load() {
  std::ifstream f(at(fDir + "/pick-send.json"), std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  const Json j = Json::parse(s.str());
  fRoutine = j.get("routine");
  fSent = j.getNum("sent");
  if (const Json* l = j.find("waiting"))
    for (const Json& one : l->a) fLines.push_back(one.str());
  if (const Json* seen = j.find("seen"))
    for (const auto& kv : seen->o) fSeen.emplace_back(kv.first, kv.second.str());
}

void PickSend::keep() const {
  Json j = Json::object(), l = Json::array(), seen = Json::object();
  for (const std::string& s : fLines) l.push(Json(s));
  for (const auto& kv : fSeen) seen.set(kv.first, Json(kv.second));
  j.set("routine", Json(fRoutine)).set("sent", Json(fSent)).set("waiting", std::move(l)).set("seen", std::move(seen));
  std::error_code e;
  {
    std::ofstream f(at(fDir + "/pick-send.json.part"), std::ios::binary);
    f << j.dump();
    if (!f.flush()) return;
  }
  std::filesystem::rename(at(fDir + "/pick-send.json.part"), at(fDir + "/pick-send.json"), e);
}

bool PickSend::hasKey() const { return fKeys && !fRoutine.empty() && !fKeys->get(kKeyAccount).empty(); }

bool PickSend::on() const { return fHttp && (!fRoutine.empty() || labs::LabFolder(fDir, "sound").linkAge() >= 0); }

bool PickSend::setKey(const std::string& pasted) {
  std::string routine, key, word;
  std::istringstream in(pasted);
  while (in >> word) {
    if (word.rfind("sk-ant-", 0) == 0) key = word;
    const size_t t = word.find("trig_");
    if (t != std::string::npos) {
      routine = "trig_";
      for (size_t i = t + 5; i < word.size() && std::isalnum((unsigned char)word[i]); ++i) routine += word[i];
    }
  }
  if (key.empty() || (routine.empty() && fRoutine.empty()) || !fKeys || !fKeys->set(kKeyAccount, key)) return false;
  if (!routine.empty()) fRoutine = routine;
  fSendError.clear();
  fRetry = 0;
  add("Fortuan can send picks now");
  return true;
}

void PickSend::add(const std::string& line) {
  if (!on()) return;
  if (fLines.empty()) fFirst = fNow;
  fLast = fNow;
  fLines.push_back(line.substr(0, 4000));
  if (fLines.size() > 400) fLines.erase(fLines.begin());
  keep();
}

void PickSend::putByLab(const std::string& text) {
  const Json o = Json::parse(text);
  if (o.find("tell")) return add("lab told: " + o.get("tell"));
  const std::string path = o.get("path"), c = path.substr(0, path.find('/'));
  if (c != "ratings" && c != "duels" && c != "rechecks" && c != "answers" && c != "words") return;
  const Json* d = o.find("data");
  add("lab " + path + " " + (d ? d->dump() : std::string("removed")));
}

void PickSend::look() {
  bool changed = false;
  for (const char* id : kWatched) {
    const Json v = fPrefs.get(id);
    const std::string now = v.type == Json::Str ? v.s : v.isNull() ? "" : v.dump();
    auto it = std::find_if(fSeen.begin(), fSeen.end(), [&](const auto& kv) { return kv.first == id; });
    if (it == fSeen.end()) { fSeen.emplace_back(id, now); changed = true; continue; }  // the first look only notes it
    if (it->second == now) continue;
    const std::set<std::string> before = pieces(it->second);
    std::string fresh;
    for (const std::string& p : pieces(now))
      if (!before.count(p)) fresh += (fresh.empty() ? "" : " ") + p;
    it->second = now;
    changed = true;
    if (!fresh.empty()) add(std::string(id) + " " + fresh);
  }
  if (changed) keep();
}

void PickSend::send(double now) {
  if (fBusy || fLines.empty() || now < fRetry || !hasKey()) return;
  if (now - fLast < kQuiet && now - fFirst < kLongest) return;
  size_t n = 0, size = 0;
  std::string text = "Picks from Fortuan, one a line.";
  while (n < fLines.size() && size + fLines[n].size() < 30000) { size += fLines[n].size() + 1; text += "\n" + fLines[n++]; }
  ai::HttpRequest r;
  r.method = "POST";
  r.url = "https://api.anthropic.com/v1/claude_code/routines/" + fRoutine + "/fire";
  r.headers = {{"Authorization", "Bearer " + fKeys->get(kKeyAccount)}, {"anthropic-version", "2023-06-01"}, {"Content-Type", "application/json"}};
  r.body = Json::object().set("text", Json(text)).dump();
  r.timeoutS = 30;
  fBusy = true;
  if (!fJobs) fJobs = std::make_unique<ai::Jobs>(1);
  ai::Http* http = fHttp.get();
  fJobs->run([this, http, r, n](ai::Jobs::Cancel) -> std::function<void()> {
    const ai::HttpResponse a = http->send(r);
    return [this, n, status = a.status] {
      fBusy = false;
      if (status >= 200 && status < 300) {
        fLines.erase(fLines.begin(), fLines.begin() + std::min(n, fLines.size()));
        fFirst = fLast = fNow - kQuiet;  // what came in meanwhile goes next
        fSent = fNow;
        fSendError.clear();
        fNoAnswer = 0;
      } else if (status == 0) {
        fRetry = fNow + 60;
        if (++fNoAnswer >= 2) fSendError = "No connection to Claude";
      } else {
        fRetry = fNow + (status == 429 ? 900 : 600);
        fSendError = status == 401 || status == 403 ? "Claude key stopped working"
                     : status == 404                ? "Claude address for picks is gone"
                     : status == 429                ? "Claude limit reached"
                                                    : "Claude answered with error " + std::to_string(status);
      }
      keep();
    };
  });
}

void PickSend::judge(double now) {
  const double link = labs::LabFolder(fDir, "sound").linkAge();
  std::string p;
  if (!fRoutine.empty() || !fLines.empty()) {
    if (!hasKey()) p = "Picks are not sent: no Claude key";
    else if (!fSendError.empty()) p = "Picks are not sent: " + fSendError;
  }
  if (p.empty() && link > kLinkOff) p = "Fortuan Link is off: phone picks are not in Fortuan";
  (void)now;
  if (p == fProblem) return;
  fProblem = p;
  if (onProblem) onProblem(p);
}

void PickSend::tick(double now) {
  fNow = now;
  if (fJobs) fJobs->pump();
  if (!on()) return;
  look();
  send(now);
  judge(now);
}

void PickSend::wait() {
  if (fJobs) fJobs->wait();
  judge(fNow);
}

std::string PickSend::state() const {
  if (!fProblem.empty()) return fProblem;
  if (!fLines.empty()) return std::to_string(fLines.size()) + (fLines.size() == 1 ? " pick waiting" : " picks waiting");
  return hasKey() ? "Picks send themselves" : "Paste key once";
}

namespace {

double wallS() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

double steady() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

class Beat;
std::map<const AppCore*, Beat*> gBeats;  // one per app (built without RTTI: the view is not looked up in the tree)

// Unseen view that keeps the sender. Its waits come from Host::callLater, so they draw no frame: a pending wakeAt() keeps the
// whole frame clock running.
class Beat : public ui::View {
 public:
  Beat(AppCore* app, std::unique_ptr<PickSend> s) : send(std::move(s)), fApp(app) {
    width(0).height(0);
    gBeats[fApp] = this;
  }
  ~Beat() override {
    labs::LabFolder::onPut = nullptr;
    gBeats.erase(fApp);
  }
  void waitFor(double s) {
    fDue = steady() + s;
    fApp->host().callLater(s);
  }
  void timeUp() {
    if (fDue < 0 || steady() < fDue - 0.02) return;  // called for somebody else's wait
    fDue = -1;
    send->tick(wallS());
    waitFor(send->on() ? 5 : 60);
  }
  bool hitSelf(SkPoint) const override { return false; }
  std::unique_ptr<PickSend> send;

 private:
  AppCore* fApp;
  double fDue = -1;
};

}  // namespace

PickSend* pickSend(AppCore& app) {
  auto it = gBeats.find(&app);
  return it == gBeats.end() ? nullptr : it->second->send.get();
}

void installPickSend(AppCore& app) {
  if (!app.ui().root() || gBeats.count(&app)) return;
  auto http = ai::makePlatformHttp();
  if (!http) return;
  auto send = std::make_unique<PickSend>(app.host().settingsDir(), app.frame().prefs, std::move(http), ai::makePlatformKeyStore());
  PickSend* s = send.get();
  AppCore* ap = &app;
  s->onProblem = [ap](const std::string& p) {
    if (p.empty()) return ap->ui().dropNote("picks.problem");
    ap->ui().notify("picks.problem", p, 2, {{"Open Picks", [ap] { openPicks(*ap); }}});
  };
  labs::LabFolder::onPut = [s](const std::string& text) { s->putByLab(text); };
  Beat* b = app.ui().root()->add<Beat>(&app, std::move(send));
  b->waitFor(5);
}

void picksTimeUp(AppCore& app) {
  if (auto it = gBeats.find(&app); it != gBeats.end()) it->second->timeUp();
}

}  // namespace fn::rest
