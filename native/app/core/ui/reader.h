// Fortuan Native: the tree a screen reader walks (docs/native-ui/screen-reader.md). One for both systems: VoiceOver
// (platform/mac/reader_mac.mm) and Narrator or NVDA through UI Automation (platform/win/reader_win.cpp) ask here.
// Built from the view tree when it is asked for, at most ten times a second, and thrown away by the next frame that changes
// something. Without a screen reader nothing of it runs: no timer, no thread, no walk.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/ui/view.h"

namespace fn::ui {

struct ReaderNode {
  int id = 0;              // stays the same as long as the control is there
  int parent = 0;          // 0 = the window itself
  std::vector<int> kids;
  Role role = Role::Text;
  std::string name, value, help;
  int on = -1;
  bool chosen = false, enabled = true, focusable = false, presses = false, steps = false;
  SkRect rect = SkRect::MakeEmpty();  // platform points, from the window's top left
  View* view = nullptr;    // only for Reader
  std::string part;        // "" = the view itself, "p:" / "a:" / "k:" + the id of something it paints
};

class Reader {
 public:
  explicit Reader(Window& w);
  Reader(const Reader&) = delete;
  ~Reader() { fW.onNotice = nullptr; }

  // ---- what a platform asks
  const std::vector<int>& top();           // the outermost ones, what is in front first
  const ReaderNode* node(int id);          // null = gone
  const std::vector<ReaderNode>& all();    // in reading order
  int focus();                             // what the keys work on, 0 = nothing
  int at(SkPoint platformPoint);           // 0 = nothing there
  // ---- what it asks for
  bool press(int id);
  bool step(int id, int dir);              // +1 more, -1 less
  bool menu(int id);                       // its right-click menu
  bool focusOn(int id);
  // what a view paints itself (a track's volume, a clip) cannot have the window's focus: the reader's own hand is on it, and
  // the arrow keys, Enter and Space work on it until the focus goes elsewhere or Escape lets go
  bool key(const KeyEvent& e);
  // ---- what the reader is told while `listening`
  enum class Told { Focus, Value, Layout, Say };
  bool listening = false;                  // the platform: a screen reader runs
  std::function<void(Told what, int id, const std::string& text)> tell;
  void frame(double now);                  // a frame was made: did the focus, its value or a window change?
  void say(const std::string& text) { if (listening && tell) tell(Told::Say, 0, text); }

  // ---- what the app knows and the views do not (core/app_reader.cpp)
  std::function<std::string(const View*)> groupOf;                    // the name of a part of the window ("Mixer"), "" = none
  std::function<std::string(const std::string& cmd)> commandName;
  std::function<bool(const std::string& pid, Spoken& s)> knob;        // a song knob's name and value; false = not there
  std::function<bool(const std::string& pid, int dir)> stepKnob;
  std::function<int(const std::string& action)> actionOn;             // "track:mute:@<id>": 1, 0, or -1 not known
  std::function<View*()> usual;                                       // what the keys work on when nothing has the focus
  int builds = 0;                                                     // tests: how often the tree was made

 private:
  using Spot = std::pair<const View*, std::string>;
  void build();
  void fresh();   // built since the last frame that changed something
  int add(ReaderNode n, int parent);
  void walk(View* v, int parent, bool inControl, SkRect clip);
  bool click(View* v, SkRect win, int button);
  static double clock();
  ReaderNode* find(int id);

  Window& fW;
  std::vector<ReaderNode> fAll;
  std::vector<int> fTop;
  std::map<int, size_t> fIndex;
  std::map<Spot, int> fIds, fWas;
  int fNext = 1, fFocus = 0;
  int fHand = 0;               // the part it is on, 0 = none
  View* fHandOver = nullptr;   // what had the window's focus then
  bool fStale = true;
  double fBuilt = -1;
  // what was told last
  int fToldFocus = -1;
  size_t fToldShape = 0;
  std::string fToldValue, fToldNow;
  View* fToldNowOf = nullptr;
  std::string stateOf(const ReaderNode& n) const { return n.value + (n.on < 0 ? "" : n.on ? "|1" : "|0"); }
};

// the words of a control: "Play / stop" out of "Play / stop: from the playhead"
std::string spokenWords(const std::string& tip);

}  // namespace fn::ui
