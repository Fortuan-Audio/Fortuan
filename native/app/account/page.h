// Fortuan Native: Settings > Account (Ilja's picks, 31 Dec 2026): sign-in lives on this page, no window of its own. While a
// mail is on its way: what to do, and the field for the code. Planned until its server is online (core/ui/soon.h).
#pragma once
#include "account/client.h"
#include "core/ui/widgets.h"

namespace fn::account {

class Page : public ui::View {
 public:
  // c is shared: the Settings window may outlive the app's own hold. community: opens that window
  Page(std::shared_ptr<Client> c, std::function<void()> community);
  ~Page() override;
  void wake(double now) override;
  std::string describe() const override { return "Account"; }

 private:
  void build();
  void coming();  // what the account will bring (Ilja's picks, 1 Jan 2027)
  std::shared_ptr<Client> fHold;
  std::function<void()> fCommunity;
  bool fOpen = false;  // Community was asked for: Settings goes first, at the next frame
  Client& fC;
  ui::TextField *fMail = nullptr, *fCode = nullptr, *fName = nullptr;
  std::string fTyped, fSentCode, fNameTyped, fNameShown;
  int fId = 0;
};

}  // namespace fn::account
