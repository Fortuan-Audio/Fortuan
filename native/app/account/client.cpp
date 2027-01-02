// Fortuan Native: see client.h.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "account/client.h"

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <thread>

#include "frame/json.h"
#include "splice/loopback.h"

namespace fn::account {
using frame::Json;
namespace {
constexpr const char* kKey = "fortuan.session";
constexpr const char* kMail = "fortuan.email";
constexpr const char* kTold = "fortuan.told";  // the day the server last heard version, system and country

std::string today() { return std::to_string(std::chrono::duration_cast<std::chrono::hours>(std::chrono::system_clock::now().time_since_epoch()).count() / 24); }
constexpr const char* kAway = "Cannot reach sign-in server";

// the server's answer: status 0 = none. A key only ever goes to https, or to a server on this computer (tests)
struct Answer {
  int status = 0;
  Json body;
  std::string error() const { const std::string e = body.get("error"); return !e.empty() ? e : kAway; }
  bool ok() const { return status / 100 == 2; }
};
Answer ask(ai::Http& http, const std::string& server, const std::string& method, const std::string& path, const Json* body = nullptr, const std::string& key = "") {
  Answer a;
  if (server.rfind("https://", 0) != 0 && server.rfind("http://127.0.0.1", 0) != 0) return a;
  ai::HttpRequest r;
  r.method = method;
  r.url = server + path;
  r.timeoutS = 20;
  if (body) { r.body = body->dump(); r.headers.push_back({"Content-Type", "application/json"}); }
  if (!key.empty()) r.headers.push_back({"Authorization", "Bearer " + key});
  const ai::HttpResponse res = http.send(r);
  bool ok = false;
  a.body = Json::parse(res.body, &ok);
  a.status = ok ? res.status : 0;  // a page that is no answer of ours (a hotel's Wi-Fi) is no answer
  return a;
}
Json one(const char* k, const std::string& v) {
  Json j = Json::object();
  j.set(k, Json(v));
  return j;
}

Json about(const std::string& version, const std::string& system, const std::string& country) {
  Json b = one("version", version);
  b.set("system", Json(system));
  b.set("country", Json(country));
  return b;
}
bool token(const std::string& t) {
  if (t.size() != 43) return false;
  for (unsigned char c : t)
    if (!std::isalnum(c) && c != '-' && c != '_') return false;
  return true;
}
}  // namespace

std::string serverAddress() {
  if (const char* e = std::getenv("FORTUAN_LOGIN"); e && *e) return e;
  return "https://login.fortuan421.com";
}

std::string computerName() {
  char b[256] = {0};
#ifdef _WIN32
  DWORD n = sizeof b - 1;
  if (!GetComputerNameA(b, &n)) b[0] = 0;
#elif !defined(__EMSCRIPTEN__)
  if (gethostname(b, sizeof b - 1) != 0) b[0] = 0;
#endif
  std::string s = b;
  if (const size_t dot = s.find('.'); dot != std::string::npos) s.resize(dot);
  for (char& c : s) if (c == '-') c = ' ';
  return s.empty() ? "Computer" : s.substr(0, 40);
}

Client::Client(Setup s) : fS(std::move(s)) {
  if (fS.http) fHttp = fS.http();
  if (fS.keys) fKeys = fS.keys();
}

Client::~Client() {
  watch.clear();  // nobody is told while everything goes
  cancel();
  if (fHttp) fHttp->stop = true;
}

void Client::changed() {
  for (auto& w : watch) w.second();
}

void Client::post(const std::shared_ptr<Attempt>& a, std::function<void()> ui) {
  fJobs.post([a, ui = std::move(ui)] { if (!a->stop) ui(); });
  if (fS.wake) fS.wake();
}

void Client::look(bool quiet) {
  if (!available()) return;
  fJobs.run([this, http = fHttp, keys = fKeys, server = fS.server, version = fS.version, system = fS.system, country = fS.country, quiet](ai::Jobs::Cancel) -> std::function<void()> {
    const std::string key = keys ? keys->get(kKey) : "", mail = key.empty() ? "" : keys->get(kMail);
    if (quiet && key.empty()) return {};
    const Answer a = key.empty() ? ask(*http, server, "GET", "/api/health") : ask(*http, server, "GET", "/api/me", nullptr, key);
    // signed in: which Fortuan runs where, at most once a day (PRIVACY.md)
    if (a.ok() && !key.empty() && keys->get(kTold) != today()) {
      Json b = about(version, system, country);
      if (ask(*http, server, "POST", "/api/presence", &b, key).ok()) keys->set(kTold, today());
    }
    return [this, a, key, mail] {
      fServer = a.status != 0 && a.status < 500 ? There : Away;
      if (fState == In || (fState == Out && !key.empty())) {
        if (a.status == 401) {  // signed out elsewhere: only then is the key dropped
          if (fKeys) { fKeys->remove(kKey); fKeys->remove(kMail); fKeys->remove(kTold); }
          fState = Out;
          fEmail.clear();
          fArtist.clear();
          fNote = "Signed out from another computer";
        } else {
          fState = In;
          const std::string said = a.body.get("email");
          if (a.ok()) fArtist = a.body.get("artist");
          fEmail = !said.empty() ? said : mail;
        }
      }
      changed();
      if (fS.wake) fS.wake();
    };
  });
}

void Client::send(const std::string& email) {
  std::string to;
  for (char c : email) if (!std::isspace((unsigned char)c)) to += c;
  if (to.find('@') == std::string::npos || to.find('@') == 0 || to.find('@') + 1 == to.size()) {
    fNote = to.empty() ? "Type email address" : "Address needs @, like name@example.com";
    changed();
    return;
  }
  // "Send Again": the same sign-in, so a button from the first mail still works
  if (fState == Waiting && to == fEmail && fAttempt) {
    std::string id;
    { std::lock_guard<std::mutex> l(fAttempt->m); id = fAttempt->id; }
    fNote = "Sending";
    changed();
    fJobs.run([this, a = fAttempt, http = fHttp, server = fS.server, id, to](ai::Jobs::Cancel) -> std::function<void()> {
      Json b = one("id", id);
      b.set("email", Json(to));
      const Answer r = ask(*http, server, "POST", "/api/mail", &b);
      post(a, [this, r] { fNote = r.ok() ? "Sent again" : r.error(); changed(); });
      return {};
    });
    return;
  }
  begin(to, false);
}

void Client::otherWays() {
  if (fState == Waiting && fAttempt) {
    std::string id;
    { std::lock_guard<std::mutex> l(fAttempt->m); id = fAttempt->id; }
    if (fS.openUrl && !id.empty()) fS.openUrl(fS.server + "/in?r=" + id);
    return;
  }
  begin("", true);
}

void Client::begin(const std::string& email, bool browser) {
  if (!available() || fState == In) return;
  cancel();
  auto a = fAttempt = std::make_shared<Attempt>();
  fState = Starting;
  fEmail = email;
  fNote.clear();
  changed();
  fJobs.run([this, a, http = fHttp, server = fS.server, computer = fS.computer, every = fS.every, version = fS.version, system = fS.system, country = fS.country, email, browser](ai::Jobs::Cancel quit) -> std::function<void()> {
    auto stop = [&] { return a->stop || quit || http->stop; };
    auto fail = [&](std::string why) { post(a, [this, why] { fState = Out; fNote = why; changed(); }); };
    splice::Loopback back;
    Json b = about(version, system, country);
    b.set("computer", Json(computer));
    if (back.port()) b.set("port", Json((double)back.port()));
    const Answer s = ask(*http, server, "POST", "/api/start", &b);
    const std::string id = s.body.get("id"), wait = s.body.get("wait");
    if (!s.ok() || id.empty() || wait.empty()) { fail(s.error()); return {}; }
    if (stop()) return {};
    { std::lock_guard<std::mutex> l(a->m); a->id = id; a->wait = wait; }
    bool busy = false;
    if (!browser) {
      Json m = one("id", id);
      m.set("email", Json(email));
      const Answer r = ask(*http, server, "POST", "/api/mail", &m);
      if (!r.ok()) { fail(r.error()); return {}; }
      const Json* bz = r.body.find("busy");
      busy = bz && bz->boolean();
    }
    post(a, [this, port = back.port(), busy, browser, url = server + "/in?r=" + id] {
      fPort = port;
      fServer = There;
      fState = Waiting;
      fNote = busy ? "Mail is busy. Slow? Use other ways" : "";
      if (browser && fS.openUrl) fS.openUrl(url);
      changed();
    });
    // the mail's button arrives on this computer's port; both keys together open the way
    auto pressed = [&](const std::string& query) -> std::string {
      const std::string t = splice::queryValue(query, "t");
      if (!token(t)) return "Nothing here.";
      const Json p = one("t", t);
      const Answer r = ask(*http, server, "POST", "/api/open", &p, wait);
      // The app comes forward by itself (front). Where the computer did not let it, this page still has the focus
      // and offers the button; a browser that allows it closes the tab.
      return r.ok() ? "Signed in. Back to Fortuan.<br>You can close this tab.<br><br>"
                      "<a id=o hidden href=\"fortuan://go/front\" style=\"color:#fff;background:#2f6fe6;padding:10px 22px;border-radius:6px;text-decoration:none\">Open Fortuan</a>"
                      "<script>setTimeout(()=>{if(document.hasFocus())o.hidden=false;else close()},1500)</script>"
                      : r.status ? "That button is for another sign-in. Type code instead." : "No connection. Press button again.";
    };
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(15);
    while (!stop() && std::chrono::steady_clock::now() < end) {
      if (back.port()) back.wait(every, stop, "/signin", pressed);  // returns early after a press
      else
        for (double t = 0; t < every && !stop(); t += 0.1) std::this_thread::sleep_for(std::chrono::milliseconds(100));
      if (stop()) return {};
      const Answer w = ask(*http, server, "GET", "/api/wait", nullptr, wait);
      const std::string state = w.body.get("state");
      if (w.status == 410) { fail("Sign-in expired"); return {}; }
      if (state == "in") {
        const std::string key = w.body.get("key"), mail = w.body.get("email");
        if (key.empty()) continue;
        post(a, [this, key, mail] {
          if (fKeys && !(fKeys->set(kKey, key) && fKeys->set(kMail, mail))) fNote = "Not kept: sign in again after restart";
          if (fKeys) fKeys->set(kTold, today());  // /api/start already carried them
          else fNote.clear();
          fState = In;
          fEmail = mail;
          changed();
          if (fS.front) fS.front();
          look(true);  // what else the account has (its artist name)
        });
        return {};
      }
      if (w.body.get("mail") == "bounced")
        post(a, [this] { if (fNote != "Address refused mail") { fNote = "Address refused mail"; changed(); } });
    }
    if (!stop()) fail("Sign-in expired");
    return {};
  });
}

void Client::code(const std::string& digits) {
  if (fState != Waiting || !fAttempt) return;
  std::string id;
  { std::lock_guard<std::mutex> l(fAttempt->m); id = fAttempt->id; }
  if (digits.size() != 6) {
    fNote = "Code has 6 digits";
    changed();
    return;
  }
  fNote = "Checking";
  changed();
  fJobs.run([this, a = fAttempt, http = fHttp, server = fS.server, id, digits](ai::Jobs::Cancel) -> std::function<void()> {
    Json b = one("id", id);
    b.set("code", Json(digits));
    const Answer r = ask(*http, server, "POST", "/api/code", &b);
    // right: the waiting worker collects the key at its next question
    post(a, [this, r] { if (fState == Waiting) { fNote = r.ok() ? "" : r.error(); changed(); } });
    return {};
  });
}

void Client::reserve(const std::string& name) {
  if (fState != In) return;
  fNote = "Saving";
  changed();
  fJobs.run([this, http = fHttp, keys = fKeys, server = fS.server, name](ai::Jobs::Cancel) -> std::function<void()> {
    const std::string key = keys ? keys->get(kKey) : "";
    const Json b = one("name", name);
    const Answer r = ask(*http, server, "POST", "/api/artist", &b, key);
    return [this, r] {
      if (fState != In) return;
      if (r.ok()) fArtist = r.body.get("artist");
      fNote = r.ok() ? "" : r.error();
      changed();
      if (fS.wake) fS.wake();
    };
  });
}

void Client::cancel() {
  if (fAttempt) fAttempt->stop = true;
  fAttempt.reset();
  if (fState == Starting || fState == Waiting) {
    fState = Out;
    fNote.clear();
    changed();
  }
}

void Client::signOut() {
  if (fState != In) return;
  fState = Out;
  fEmail.clear();
  fArtist.clear();
  fNote.clear();
  changed();
  fJobs.run([this, http = fHttp, keys = fKeys, server = fS.server](ai::Jobs::Cancel) -> std::function<void()> {
    if (!keys) return {};
    const std::string key = keys->get(kKey);
    keys->remove(kKey);  // this computer forgets it, whatever the server says
    keys->remove(kMail);
    if (!key.empty()) ask(*http, server, "POST", "/api/signout", nullptr, key);
    return {};
  });
}

}  // namespace fn::account
