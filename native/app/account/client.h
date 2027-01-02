// Fortuan Native: signing in by mail (Ilja, 31 Dec 2026). The other end is the server in login/ (login/README.md): the app
// asks it for a sign-in, the server mails one button, and the button comes back to a port of this computer. A six-digit code
// is the backup. The key this computer gets is kept in the system's key store. Fortuan never needs an account to work.
// All calls are made on workers; results arrive in pump() on the UI thread.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "ai/net.h"

namespace fn::account {

// where the sign-in server stands; FORTUAN_LOGIN names another one (tests: a server on this computer)
std::string serverAddress();
std::string computerName();
std::string region();  // the country of the computer's region setting ("BE"), "" = not said
std::string systemName();  // macOS, Windows, Linux or Fortuan OS

struct Setup {
  std::function<std::unique_ptr<ai::Http>()> http;
  std::function<std::unique_ptr<ai::KeyStore>()> keys;
  std::function<bool(const std::string&)> openUrl;
  std::function<void()> wake;  // from any thread: ask for a pump()
  std::function<void()> front;  // somebody just signed in, mostly from a browser: come in front of it
  std::string server, computer;
  std::string version, system, country;  // told to the server at sign-in, then at most once a day
  double every = 2;            // seconds between two questions while waiting
};

class Client {
 public:
  enum State { Out, Starting, Waiting, In };
  enum Server { Unknown, There, Away };

  explicit Client(Setup s);
  ~Client();

  bool available() const { return fHttp != nullptr; }
  State state() const { return fState; }
  Server server() const { return fServer; }
  const std::string& email() const { return fEmail; }  // In: the account's; Starting, Waiting: where the mail goes ("" = browser)
  const std::string& note() const { return fNote; }    // one short line about what went wrong or goes on
  std::shared_ptr<ai::KeyStore> keys() const { return fKeys; }  // what else talks to the server uses the same key
  int port() const { return fPort; }                   // tests: where the mail's button comes back to

  // is the server there, and is the key still good? quiet (at start): nothing is asked without a key
  void look(bool quiet = false);
  void send(const std::string& email);     // a sign-in mail; again while waiting = "Send Again"
  void otherWays();                        // the server's page in the web browser (other services, passkey)
  void code(const std::string& digits);    // the backup: the mail's six digits
  void reserve(const std::string& name);   // signed in: an artist name that is yours alone ("" gives it up)
  const std::string& artist() const { return fArtist; }
  void cancel();
  void signOut();
  void pump() { fJobs.pump(); }

  std::map<int, std::function<void()>> watch;  // told on the UI thread when anything here changed
  int watchId() { return ++fWatchId; }

 private:
  struct Attempt {
    std::atomic<bool> stop{false};
    std::mutex m;
    std::string id, wait;  // under m
  };
  void begin(const std::string& email, bool browser);
  void post(const std::shared_ptr<Attempt>& a, std::function<void()> ui);
  void changed();

  Setup fS;
  std::shared_ptr<ai::Http> fHttp;
  std::shared_ptr<ai::KeyStore> fKeys;
  std::shared_ptr<Attempt> fAttempt;
  State fState = Out;
  Server fServer = Unknown;
  std::string fEmail, fNote, fArtist;
  int fPort = 0, fWatchId = 0;
  ai::Jobs fJobs{3};  // last: its workers end before what they use goes
};

}  // namespace fn::account
