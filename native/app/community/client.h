// Fortuan Native: Community in the app (Ilja, 2 Jan 2027: "the social network and everything is also going to be on our website
// as well as in our DAW"). The other end is login/src/community.js, reached with the account's key (account/client.h).
// Light on both ends: nothing is asked unless the window is open, what came is kept until it is old, a sound's 15 second
// preview is made on this computer. All calls and all file work are on workers; answers arrive in pump() on the UI thread.
// What others wrote or shared is never trusted: texts are cleaned, ids and file names checked, sizes capped.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ai/net.h"
#include "frame/json.h"

namespace fn::community {

// ---- the parts, for the tests
inline constexpr size_t kFile = 2000000, kPreview = 1000000;  // the server's own limits (community.js)
std::string clean(const std::string& s, bool lines = false);  // no control or direction-changing signs; lines = keep line ends
bool goodId(const std::string& id);                           // [A-Za-z0-9_-], 10 to 60
std::string safeFile(const std::string& name);                // as a file name on every system; "" = a kind that is not shared
bool isAudio(const std::string& name);
std::string safeLink(const std::string& url);                 // an https address without a name in it, else ""
std::string linkHost(const std::string& url);
std::vector<std::pair<float, float>> waveOf(const std::string& peaks);  // pairs of (highest, lowest), -1..1; empty = none

struct Sound { std::vector<float> L, R; double rate = 0; };
bool readPreview(const std::string& wav, Sound& out);         // a 16-bit WAV and nothing else

struct Preview { std::string wav, peaks; };                   // 15 s from the loudest part, one channel, 32 kHz
Preview makePreview(const std::vector<float>& L, const std::vector<float>& R, double rate);  // empty wav = no sound

struct Share {
  std::string title, about, link, path;  // path = "" : a link alone
};
// multipart/form-data as the website's own form sends it
struct Form {
  std::string boundary, body;
  void field(const std::string& name, const std::string& value);
  void file(const std::string& name, const std::string& filename, const std::string& bytes);
  std::string type() const { return "multipart/form-data; boundary=" + boundary; }
  void end();
};

struct Setup {
  std::function<std::unique_ptr<ai::Http>()> http;
  std::function<std::shared_ptr<ai::KeyStore>()> keys;  // the account's
  std::function<void()> wake;       // from any thread: ask for a pump()
  std::function<void()> signedOut;  // the server did not know the key (UI thread)
  std::string server;
};

// why there is nothing to show
enum class Trouble { None, SignedOut, Closed, Away, NotThere };

class Client {
 public:
  explicit Client(Setup s);
  ~Client();
  bool available() const { return fHttp != nullptr; }

  struct Page {
    frame::Json body;
    bool have = false, loading = false;
    Trouble trouble = Trouble::None;
    double at = 0;  // when it came (frame seconds, as given to want)
    int asked = 0;  // which request is the newest
  };
  // `what` as the address after /api/community/ ("posts?room=how"). Asks unless what is kept is younger than `maxAge` s.
  const Page& want(const std::string& what, double now, double maxAge = 60);
  void forget();  // signed out, or something was written: everything is asked anew

  // said = "" when done, else one short line
  using Done = std::function<void(const std::string& said, const frame::Json& body)>;
  void send(const std::string& what, const frame::Json& body, Done done);  // POST post, reply, report, block, remove
  void share(const Share& s, Done done);
  // a sound's preview, kept in memory for this run
  void preview(const std::string& id, std::function<void(std::shared_ptr<const Sound>, const std::string& said)> done);
  // a shared file into `folder` (never over another file); done("", said) = it did not come
  void fetch(const std::string& id, const std::string& name, const std::string& folder,
             std::function<void(const std::string& path, const std::string& said)> done);
  void pump() { fJobs.pump(); }
  bool busy() const { return fJobs.pending(); }

  std::function<void()> changed;  // UI thread: a page arrived or failed

 private:
  // work on a worker; what it returns runs on the UI thread, which is woken for it
  void run(std::function<std::function<void()>(ai::Jobs::Cancel)> work);
  Setup fS;
  std::shared_ptr<ai::Http> fHttp;
  std::shared_ptr<ai::KeyStore> fKeys;
  std::map<std::string, Page> fPages;
  std::map<std::string, std::shared_ptr<const Sound>> fSounds;
  std::map<std::string, std::string> fFiles;  // id -> where it was put
  int fAsked = 0, fGen = 0;                   // fGen: answers from before a forget() are dropped
  ai::Jobs fJobs{2};                          // last: its workers end before what they use goes
};

}  // namespace fn::community
