// Fortuan Native: signing in, in the app (account/): Settings > Account, and the sign in the top bar that says who is in
// (Ilja's picks, 31 Dec 2026). Nothing in Fortuan needs it.
#include "account/client.h"
#include "account/page.h"
#include "arrange/arrange.h"
#include "community/window.h"
#include "core/app_core.h"
#include "fn_version.h"
#include "frame/frame.h"
#include "frame/settings.h"

namespace fn {

void AppCore::wireAccount() {
  account::Setup s;
  s.http = [] { return ai::makePlatformHttp(); };
  s.keys = [] { return ai::testHttp ? std::make_unique<ai::MemoryKeyStore>() : ai::makePlatformKeyStore(); };
  s.openUrl = [this](const std::string& url) { return url.rfind(account::serverAddress(), 0) == 0 && fHost.openUrl(url); };
  s.wake = [this] { fHost.wakeFromThread(); };
  s.front = [this] { fHost.toFront(); };
  s.server = account::serverAddress();
  s.computer = account::computerName();
  s.version = FN_DAW_VERSION;
  s.system = account::systemName();
  s.country = account::region();
  fAccount = std::make_shared<account::Client>(std::move(s));
  frame::settingsExtra()["account"] = [c = fAccount, this](ui::View* page) {
    page->add<account::Page>(c, [this] { fFrame->cmds.run("community.open"); });
  };
  fArr->onAccount = [this] { fFrame->cmds.run("settings.account"); };
  // the sign in the top bar: there while somebody is signed in, or a sign-in is on its way
  fAccount->watch[fAccount->watchId()] = [this] {
    using account::Client;
    const Client::State st = fAccount->state();
    std::string initial = st == Client::In ? fAccount->email().substr(0, 1) : std::string();
    if (!initial.empty() && initial[0] >= 'a' && initial[0] <= 'z') initial[0] -= 'a' - 'A';
    fArr->accountShows(st != Client::Out, st == Client::In ? "Signed in: " + fAccount->email() : "Signing in: open Account", initial);
  };
  frame::CommandDef d;
  d.id = "settings.account";
  d.title = "Account…";
  d.group = "File";
  d.keywords = "sign in out login mail email";
  d.run = [this] { frame::openSettings(fUi, fFrame->prefs, [this](const std::string& id) { fFrame->cmds.run(id); }, "account"); };
  fFrame->cmds.add(std::move(d));
  fCommunityPump = community::install(*this, fAccount);
  fAccount->look(true);
}

void AppCore::dropAccount() {
  fCommunityPump = nullptr;
  frame::settingsExtra().erase("account");
  if (fArr) fArr->onAccount = nullptr;
  if (fAccount) fAccount->watch.clear();
  fAccount.reset();
}

void AppCore::accountPump() {
  if (fAccount) fAccount->pump();
  if (fCommunityPump) fCommunityPump();
}

}  // namespace fn
