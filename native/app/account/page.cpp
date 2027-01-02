// Fortuan Native: see page.h.
#include "account/page.h"

#include <cctype>

#include "core/ui/soon.h"
#include "yoga/Yoga.h"

namespace fn::account {
using namespace ui;

Page::Page(std::shared_ptr<Client> c, std::function<void()> community) : fHold(std::move(c)), fCommunity(std::move(community)), fC(*fHold) {
  gap(10).padding(4, 4);
  fId = fC.watchId();
  fC.watch[fId] = [this] { if (window()) wakeAt(window()->now()); };  // never inside a button's own click
  fC.look();
  build();
}

Page::~Page() { fC.watch.erase(fId); }

void Page::wake(double) {
  if (fOpen) {  // Settings stays on top of everything, so it makes way
    fOpen = false;
    ui::Window* w = window();
    auto go = fCommunity;
    View* top = this;
    while (top->parent() && !w->hasLayer(top)) top = top->parent();
    if (w->hasLayer(top)) w->closeLayer(top);  // this page is gone from here on
    if (go) go();
    return;
  }
  build();
  relayout();
}

void Page::build() {
  if (fMail) fTyped = fMail->value();
  if (fName) fNameTyped = fName->value();
  if (fNameShown != fC.artist()) fNameShown = fNameTyped = fC.artist();  // the server's name, once it says one
  const std::string code = fCode ? fCode->value() : std::string();
  const bool hadCode = fCode && window() && window()->focused() == fCode;
  fMail = fCode = fName = nullptr;
  clearChildren();
  auto line = [this](const std::string& t, Label::Role role = Label::Lab, int size = 2, int weight = 400) {
    add<Label>(t, size, role, weight)->lines(3);
  };
  auto row = [this] {
    View* r = add<View>();
    r->row().alignItems(1).gap(8);
    return r;
  };
  const Client::State st = fC.state();
  if (st == Client::In) {
    line("Signed in", Label::Ink, 3, 600);
    if (!fC.email().empty()) line(fC.email());
    line("Artist name", Label::Ink, 2, 600);
    View* r = row();
    fName = r->add<TextField>(fNameTyped, "Name", 260);
    fName->onEnter = [this](const std::string& v) { fC.reserve(v); };
    r->add<Button>(fC.artist().empty() ? "Reserve" : "Change", [this] { fC.reserve(fName->value()); });
    if (!fC.note().empty()) line(fC.note(), Label::Ink);
    else line(fC.artist().empty() ? "Reserved name is yours alone" : "Reserved for you: " + fC.artist(), Label::Mut);
    row()->add<Button>("Sign Out", [this] { fC.signOut(); });
    coming();
    return;
  }
  // no server, nothing to sign in to: the place of what is planned
  if (!fC.available() || fC.server() == Client::Away) {
    add<SoonRow>("Sign in", "Sign-in server not online yet");
    return;
  }
  if (st == Client::Out) {
    line("Sign in", Label::Ink, 3, 600);
    line("You can use Fortuan without making an account. No password if you do.", Label::Mut);
    View* r = row();
    fMail = r->add<TextField>(fTyped, "Email", 260);
    fMail->onEnter = [this](const std::string& v) { fC.send(v); };
    r->add<Button>("Send Mail", [this] { fC.send(fMail->value()); })->setOn(true);
    if (!fC.note().empty()) line(fC.note(), Label::Ink);  // what is wrong stands right under its field
    row()->add<Button>("Other Ways", [this] { fC.otherWays(); });
    coming();
    return;
  }
  if (st == Client::Starting) {
    line("Sending", Label::Ink, 3, 600);
    row()->add<Button>("Cancel", [this] { fC.cancel(); });
    return;
  }
  line(fC.email().empty() ? "Sign in on page in web browser" : "Press Sign in to Fortuan in mail", Label::Ink, 3, 600);
  if (!fC.email().empty()) line("Sent to " + fC.email(), Label::Mut);
  if (!fC.email().empty()) {
    line("Button not working? Type code from mail");
    fCode = add<View>()->add<TextField>(code, "6-digit code", 140);
    fCode->onChange = [this](const std::string& v) {  // six digits send themselves
      std::string d;
      for (char ch : v) if (std::isdigit((unsigned char)ch)) d += ch;
      if (d.size() == 6 && d != fSentCode) { fSentCode = d; fC.code(d); }
    };
    fCode->onEnter = [this](const std::string& v) {  // a short code: say so, do not just sit there
      std::string d;
      for (char ch : v) if (std::isdigit((unsigned char)ch)) d += ch;
      if (d.size() != 6) fC.code(d);
    };
    if (hadCode) window()->focus(fCode);
  }
  View* r = row();
  if (!fC.email().empty()) r->add<Button>("Send Again", [this] { fSentCode.clear(); fC.send(fC.email()); });
  r->add<Button>(fC.email().empty() ? "Open Page" : "Other Ways", [this] { fC.otherWays(); });
  r->add<Button>("Cancel", [this] { fC.cancel(); });
  if (!fC.note().empty()) line(fC.note(), Label::Ink);
}

void Page::coming() {
  View* c = add<View>();
  c->row().alignItems(1).gap(8);
  c->add<Button>("Open Community", [this] {
    fOpen = true;
    if (window()) wakeAt(window()->now());
  });
  c->add<Label>("Forum, shared sounds and presets", 1, Label::Mut)->oneLine().shrink(1);
  add<SoonRow>("Synced setup", "Layouts, shortcuts, controllers");
  add<SoonRow>("Playing style", "Backed up, moves with you");
  add<SoonRow>("Lesson progress", "Tutorials and tasks");
  add<SoonRow>("Phone pairing", "Phone or Fold");
  add<SoonRow>("Work together", "Songs with other people");
  add<SoonRow>("Proof of authorship", "Dated record of your songs");
  add<SoonRow>("Early builds", "Test first and vote");
  add<SoonRow>("Bug news", "Hear when yours is fixed");
  add<SoonRow>("Storage", "Songs kept online");
}

}  // namespace fn::account
