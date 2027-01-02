// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Vocal window (window.h). It reads the clip in view into a Model, gives it to the parts and writes what
// the hand did through song/vocals.h: every change is one undo step, a drag one in the end.
#include "vocal/window.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "arrange/arrange.h"
#include "cmds/more_commands.h"
#include "core/app_core.h"
#include "core/ui/text_area.h"
#include "core/ui/glass_windows.h"
#include "core/ui/theme.h"
#include "core/ui/win_tab.h"
#include "devices/catalog.h"
#include "devices/dock.h"
#include "devices/song_link.h"
#include "edits.h"
#include "frame/frame.h"
#include "ai/ai.h"
#include "mixer/mixer.h"
#include "mixer/stage.h"
#include "rest/clip_menu.h"
#include "singer/keeper.h"
#include "singer/singer_files.h"
#include "include/core/SkRRect.h"
#include "song/song.h"
#include "vocal/parts.h"
#include "yoga/Yoga.h"

namespace fn::vocal {

namespace sv = song::vocals;
using fm::Value;
using ui::Button;
using ui::Label;
using ui::View;

namespace {

constexpr float kW = 1300, kPad = 8, kGap = 8, kRow1 = 172, kRow2 = 262, kRow3 = 158, kVoiceW = 548, kIdeasW = 188;
constexpr const char* kWinId = "Vocal";
const char* const kDialTip[7] = {"Small unevenness of a real singer", "How hard voice presses", "Air beside tone", "Pull onto exact note", "Air at top", "Room around voice", "Echo after the voice, an effect on the track"};

bool isVocal(const song::Song& s, int track) {
  return track >= 0 && track < (int)s.tracks.size() && s.value().get("tracks").at((size_t)track).get("inst").get("preset").str() == "thrt";
}
// the notes as a short text: the window knows by it whether a melody is still the one it wrote
std::string signature(const Value& clip) {
  std::string o;
  const Value N = clip.get("notes");
  for (size_t i = 0; i < N.size(); ++i) {
    const Value n = N.at(i);
    o += std::to_string(std::lround(n.get("s").num() * 1000)) + "," + std::to_string(std::lround(n.get("l").num() * 1000)) + "," + std::to_string(std::lround(n.get("p").num())) + (sv::changed(clip, (int)i) ? "~;" : ";");
  }
  return o;
}

// one of the four steps: a panel with its number and name; `head` takes what stands beside the name
class Step : public View {
 public:
  Step(int number, const std::string& name) : fNo(number), fName(name) {
    padding(7, 10).gap(6);
    head = add<View>();
    head->row().alignItems(1).gap(6).height(22);
    room = head->add<View>();
    room->width(36 + 46).height(1);
  }
  void setName(const std::string& n, float wide) {
    if (n == fName) return;
    fName = n;
    room->width(wide);
    relayout();
    invalidate();
  }
  View* head;
  View* room;
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const SkRRect r = SkRRect::MakeRectXY(bounds(), x.th.radiusL, x.th.radiusL);
    if (!ui::glassBody) c->drawRRect(r, fill(x.th.panel));  // a card above the window's darker ground
    c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(.5f, .5f), x.th.radiusL, x.th.radiusL), stroke(x.th.line, 1));
    c->drawCircle(21, 18, 11, fill(x.th.accent));
    say(c, x, std::to_string(fNo), 21, 22.5f, x.th.fs2, x.th.onAccent, 700, 1);
    say(c, x, fName, 40, 23, x.th.fs3 + 1, x.th.ink, 600);
  }

 private:
  int fNo;
  std::string fName;
};

class WordsBox : public ui::TextArea {
 public:
  using TextArea::TextArea;
  std::function<void()> onBlur;
  void focusChanged() override {
    TextArea::focusChanged();
    if (focused()) had = true;
    else if (had && onBlur) had = false, onBlur();
  }
  bool had = false;
};

// the download's offer under the singers. point(): Play was pressed and no singer is there yet, so a ring beats twice round the button
class Offer : public View {
 public:
  Button* get = nullptr;
  void point() {
    fFrom = -1, fOn = true;
    animate();
    invalidate();
  }
  std::string describe() const override { return fOn ? "Offer, pointed at" : "Offer"; }
  bool tick(double now) override {
    if (!fOn) return false;
    if (fFrom < 0) fFrom = now;
    fAt = now - fFrom;
    fOn = fAt < 1.2;
    invalidate();
    return fOn;
  }
  void stilled() override { fOn = false; }
  void paintOver(SkCanvas* c, const ui::Ctx& x) override {
    if (!fOn || !get) return;
    const float beat = (float)std::fabs(std::sin(fAt / .6 * 3.14159265));
    const SkRect r = get->frame().makeOutset(2, 2);
    c->drawRRect(SkRRect::MakeRectXY(r, x.th.radius + 2, x.th.radius + 2), stroke(ui::withAlpha(x.th.ink, .35f + .65f * beat), 2));
  }

 private:
  double fFrom = -1, fAt = 0;
  bool fOn = false;
};

class VocalWindow : public ui::Box {
 public:
  explicit VocalWindow(AppCore& app);
  ~VocalWindow() override {
    if (fWatched && fWatched == fApp.arrangement()) {
      putBack();  // closed with a singer in the hand
      fWatched->liveWatch.erase(this);
      fWatched->beatWatch.erase(this);
    }
  }
  void show(int track);  // opened on this track (from the Mixer)
  void singerAt(int id, double x, double y);  // one of the crew stands here now, in the hand
  int track() const { return fTrack; }
  void follow();  // the clip in view, after a change of the song or of what is picked
  std::string describe() const override { return "Vocal window"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override;
  void wake(double now) override;
  void paintOver(SkCanvas* c, const ui::Ctx& x) override;
  bool key(const KeyEvent& e) override;
  void voiceShows();  // which voice sings, and how far the real one is

 private:
  void voiceMenu();
  void getVoice();
  ui::ArrangeScreen* arr() { return fApp.arrangement(); }
  song::Song* S() { return arr() ? arr()->song() : nullptr; }
  void changed();              // after an edit of ours: the app and the engine read the song again
  void watch();
  bool ensureClip();           // the track and the clip the words go into, made where missing
  void typed(const std::string& t);
  void commit();               // the typed words go into the song
  void write(int idea);        // a melody or a flow of this kind over the words
  void setRap(bool on);
  void setLike(const std::string& like);
  void play();
  void pick(const std::string& person);
  void pickRobot();
  void putBack();              // a singer was dragged and nothing was written: engine and pictures go back to the song's place
  void addSinger(const std::string& kind);
  void crewTo(const std::vector<Singer>& to, const char* label, bool live = false);
  void dial(int which, double v);
  void dialHold(int which, bool on);
  double dialNow(int which);
  int echoSlot(int track);
  void rows();                 // the Fits choices and the sound presets and buttons
  void refresh();              // every part takes the model anew
  void ideas();
  void beatAt(double beat, bool playing);
  std::string fitText(bool& bad);
  std::string countText() const;
  bool untouched();            // the melody is still the one written for the words

  AppCore& fApp;
  Model M;
  int fTrack = -1;
  std::string fLike, fAuto, fPending, fOnly;  // fOnly: a track without a clip that the window was opened on
  bool fMoved = false;           // a singer was dragged, the song does not know yet
  std::string fMovedOn;          // on this track
  int fMovedId = -1;             // this one
  bool fSpreads = false;         // Width or Distance has a lane or a modulator
  bool fDirty = false, fWithSong = true, fOpen = false, fBusy = false;
  int fIdea = 0, fSeed = 0;
  double fCommitAt = 0;
  uint64_t fVersion = ~0ull;
  std::string fSeen, fRows;
  ui::ArrangeScreen* fWatched = nullptr;

  Button *fDraw, *fFree;       // the pitch by hand; the changes of the pitch taken away
  Button *fSing, *fRapB, *fPlay, *fMode, *fIdeaB, *fSplit, *fDelete, *fClear;
  View *fFitsRow, *fPresetRow, *fAddRow;
  Step *fVoiceStep, *fWordsStep, *fMelodyStep, *fSoundStep;
  Label *fCount, *fFit;
  Faces* fFaces;
  WordsBox* fBox;
  Chips* fChips;
  Button *fAlg = nullptr, *fGet = nullptr;  // the real voice's drop-down; its download
  View* fOffer = nullptr;                    // the download's offer, under the singers
  Label* fReal = nullptr;                   // where the real voice is
  Roll* fRoll;
  FlowGrid* fFlow;
  DrumKey* fDrumKey;
  size_t fAccentSteps = 0;  // the undo steps right after a click switched an accent
  Ideas* fIdeasView;
  Stage* fStage;
  static constexpr int kDials = 7;
  ui::Dial* fDial[kDials] = {};
};

VocalWindow::VocalWindow(AppCore& app) : Box(Box::Panel2, 8, true), fApp(app) {
  width(kW).padding(kPad).gap(kGap);
  outset = 14;
  winId = kWinId;
  noNotes = true;

  // ---- the top row: sing or rap, what the melody fits, play
  View* head = add<View>();
  head->row().alignItems(1).gap(10).height(30);
  View* mode = head->add<View>();
  mode->row().gap(1);
  fSing = mode->add<Button>("Sing", [this] { setRap(false); });
  fRapB = mode->add<Button>("Rap", [this] { setRap(true); });
  fSing->tip = "Words are sung";
  fRapB->tip = "Words are rapped";
  View* fits = head->add<View>();
  fits->row().gap(6).alignItems(1);
  fits->add<Label>("Fits", 2, Label::Mut);
  fFitsRow = fits->add<View>();
  fFitsRow->row().gap(1);
  fPlay = head->add<Button>("Play", [this] { play(); });
  fPlay->width(64);
  fMode = head->add<Button>("With song", [this] {
    fWithSong = !fWithSong;
    fMode->setText(fWithSong ? "With song" : "Voice only");
  });
  fMode->tip = "Play with the rest of the song, or the voice alone";
  head->add<View>()->grow();
  fReal = head->add<Label>("", 2, Label::Mut);
  fReal->oneLine();
  ui::addWinTab(this, head, "Vocal", [this] {
    commit();
    if (window()) window()->closeLayer(this);
  });

  // ---- 1 voice, 2 words
  View* top = add<View>();
  top->row().gap(kGap).height(kRow1);
  fVoiceStep = top->add<Step>(1, "Voice");
  fVoiceStep->width(kVoiceW);
  fVoiceStep->head->add<View>()->grow();
  fAlg = fVoiceStep->head->add<Button>(sv::algorithms()[0].name, [this] { voiceMenu(); });
  fAlg->drop();
  fAlg->tip = "Network that sings singers";
  fFaces = fVoiceStep->add<Faces>(M);
  fFaces->grow();
  fFaces->onPick = [this](const std::string& id) { pick(id); };
  fFaces->onRobot = [this] { pickRobot(); };
  Offer* offer = fVoiceStep->add<Offer>();
  fOffer = offer;
  offer->row().gap(8).height(28);
  {
    const singer::NetFile* n = singer::netFile("soulx");
    fOffer->add<Label>("Real singers: " + std::to_string(n ? std::lround(n->file.mb) : 0) + " MB download", 2, Label::Mut)->oneLine();
  }
  fOffer->add<View>()->grow();
  fGet = fOffer->add<Button>("Get real voice", [this] { getVoice(); });
  fGet->setOn(true);
  offer->get = fGet;
  fGet->tip = "Download a network that sings like a person. Once";
  fWordsStep = top->add<Step>(2, "Words");
  fWordsStep->grow();
  fCount = fWordsStep->head->add<Label>("", 2, Label::Mut);
  fCount->oneLine();
  View* words = fWordsStep->add<View>();
  words->row().gap(10).grow();
  fBox = words->add<WordsBox>("", "Type words, one line each phrase", 290.f, 124.f, (size_t)1200);
  fBox->fontSize = 15;
  fBox->tip = "Each line is a phrase. Cmd or Ctrl and Enter plays";
  fBox->onChange = [this](const std::string& t) { typed(t); };
  fBox->onSend = [this] {
    commit();
    if (!arr()->playing()) play();
  };
  fBox->onBlur = [this] { commit(); };
  fChips = words->add<Chips>(M);
  fChips->grow();
  fChips->height(124);
  fChips->onTake = [this](int line) {
    commit();
    if (M.clip.empty()) return;
    const int was = line < (int)M.takes.size() ? M.takes[(size_t)line] : 0;
    if (sv::setTake(*S(), M.clip, line, (was + 1) % 8)) changed();
  };
  fChips->onSwap = [this](int line, int word, const std::string& to) {
    commit();
    if (M.clip.empty()) return;
    // the word of this line in the text is another: the box and the notes follow
    for (const vox::Sung& n : M.notes)
      if (n.line == line && n.wi == word && n.sung) {
        if (sv::setWord(*S(), M.clip, n.from, to)) changed();
        return;
      }
  };

  // ---- 3 melody
  fMelodyStep = add<Step>(3, "Melody");
  fMelodyStep->height(kRow2);
  fFit = fMelodyStep->head->add<Label>("", 2, Label::Mut);
  fFit->oneLine();
  fDrumKey = fMelodyStep->head->add<DrumKey>(M);
  fDrumKey->width(112).height(22);
  fDrumKey->setHidden(true);
  fMelodyStep->head->add<View>()->grow();
  fIdeaB = fMelodyStep->head->add<Button>("Need an idea?", [this] {
    commit();
    fOpen = !fOpen;
    M.ghost.clear();
    refresh();
  });
  fDraw = fMelodyStep->head->add<Button>("Draw pitch", [this] {
    commit();
    fRoll->draws = !fRoll->draws;
    refresh();
  });
  fFree = fMelodyStep->head->add<Button>("As sung", [this] {
    if (sv::asSung(*S(), M.clip, M.sel < 0 ? -1 : M.notes[(size_t)M.sel].from)) changed();
  });
  fSplit = fMelodyStep->head->add<Button>("Split", [this] {
    if (M.sel >= 0 && sv::splitNote(*S(), M.clip, M.notes[(size_t)M.sel].from)) changed();
  });
  fSplit->tip = "Cut picked note in two";
  fDelete = fMelodyStep->head->add<Button>("Delete", [this] {
    if (M.sel < 0 || !sv::removeNote(*S(), M.clip, M.notes[(size_t)M.sel].from)) return;
    M.sel = -1;
    changed();
  });
  fClear = fMelodyStep->head->add<Button>("Clear", [this] {
    M.sel = -1;
    if (sv::clearNotes(*S(), M.clip)) changed();
  });
  fClear->tip = "Take every note away. Words stay";
  View* melody = fMelodyStep->add<View>();
  melody->row().gap(8).grow();
  fIdeasView = melody->add<Ideas>();
  fIdeasView->width(kIdeasW);
  fIdeasView->setHidden(true);
  fRoll = melody->add<Roll>(M);
  fRoll->grow();
  fRoll->tip = "Double-click: a new note, or a note's word. Drag a note to move it, its end to stretch it";
  fRoll->onSelect = [this](int i) {
    if (M.sel == i) return;
    M.sel = i;
    refresh();
  };
  fRoll->onAdd = [this](double at, double len, int pitch) {
    commit();
    if (!ensureClip()) return;
    if (sv::addNote(*S(), M.clip, at, len, pitch)) changed();
  };
  fRoll->onMove = [this](int i, double at, double len, int pitch) {
    if (i < (int)M.notes.size() && sv::moveNote(*S(), M.clip, M.notes[(size_t)i].from, at, len, pitch, true)) changed();
  };
  fRoll->onShape = [this](int i, bool vibrato, double v) {
    if (i >= (int)M.notes.size()) return;
    const int note = M.notes[(size_t)i].from;
    sv::NoteWord w = sv::wordAt(S()->clipValue(M.clip), note);
    (vibrato ? w.vibrato : w.slide) = v;
    (vibrato ? w.vibratoSet : w.slideSet) = true;
    if (sv::shapeNote(*S(), M.clip, note, w, true)) changed();
  };
  fRoll->onDraw = [this](int i, const sv::Path& sung, const sv::Path& stroke) {
    if (i < (int)M.notes.size() && sv::drawPitch(*S(), M.clip, M.notes[(size_t)i].from, sung, stroke, true)) changed();
  };
  fRoll->onDone = [this] {
    S()->endGesture();
    changed();
  };
  fRoll->onDelete = [this] {
    if (fDelete->onClick) fDelete->onClick();
  };
  fRoll->onWord = [this](int i, const std::string& word) {
    if (i < (int)M.notes.size() && sv::setWord(*S(), M.clip, M.notes[(size_t)i].from, word)) changed();
  };
  fFlow = melody->add<FlowGrid>(M);
  fFlow->grow();
  fFlow->setHidden(true);
  fFlow->tip = "Drag a syllable to move it. Click: accent on or off. Double-click: its word";
  fFlow->onSelect = fRoll->onSelect;
  fFlow->onMove = fRoll->onMove;
  fFlow->onDone = fRoll->onDone;
  fFlow->onDelete = fRoll->onDelete;
  fFlow->onWord = fRoll->onWord;
  fFlow->onAccent = [this](int i) {
    if (i >= (int)M.notes.size() || !sv::setAccent(*S(), M.clip, M.notes[(size_t)i].from, !M.notes[(size_t)i].acc)) return;
    fAccentSteps = S()->history().undoSteps().size();
    changed();
  };
  fFlow->onAccentBack = [this] {
    if (std::exchange(fAccentSteps, 0) != S()->history().undoSteps().size()) return;
    S()->undo();
    changed();
  };
  fIdeasView->onPick = [this](int i) { write(i); };
  fIdeasView->onAgain = [this] {
    ++fSeed;
    write(fIdea);
  };
  fIdeasView->onHover = [this](int i) {
    M.ghost = i < 0 || M.clip.empty() ? std::vector<vox::Sung>{} : sv::draft(*S(), M.clip, M.rap, i, fSeed, fLike);
    fRoll->invalidate();
    fFlow->invalidate();
  };

  // ---- 4 sound
  fSoundStep = add<Step>(4, "Sound");
  fSoundStep->height(kRow3);
  fPresetRow = fSoundStep->head->add<View>();
  fPresetRow->row().gap(1);
  fSoundStep->head->add<View>()->grow();
  fAddRow = fSoundStep->head->add<View>();
  fAddRow->row().gap(6);
  View* sound = fSoundStep->add<View>();
  sound->row().gap(12).grow().alignItems(1);
  fStage = sound->add<Stage>(M);
  fStage->width(798).height(110);
  fChips->tip = "Click an orange word for rhymes. Take: sing this line a new way";
  fStage->tip = "Drag a singer to place it: left, right, near, far. Double-click takes it away";
  fStage->onMove = [this](int id, double x, double y) {
    singerAt(id, x, y);
    if (fTrack < 0) return;
    // only the engine and the pictures hear of it on the way: the song would send the whole score at every step
    const std::string tr = S()->tracks[(size_t)fTrack].id;
    arr()->engine().params(sv::liveSinger(tr, id, x, y));
    if (ui::MixerPanel* P = arr()->mixer()) P->stagePane()->singerMoved(fTrack, id, x, y);
    fMoved = true;
    fMovedOn = tr;
    fMovedId = id;
  };
  fStage->onDone = [this] {
    if (!fMoved) return;
    // another track may have come into view meanwhile: its singers are not these
    if (fTrack >= 0 && S()->trackIndex(fMovedOn) == fTrack && sv::setCrew(*S(), fTrack, std::vector<Singer>(M.crew), "Move singer")) {
      fMoved = false;
      changed();
      return;
    }
    putBack();
    follow();
  };
  fStage->onRemove = [this](int id) {
    std::vector<Singer> to;
    for (const Singer& s : M.crew)
      if (s.id != id) to.push_back(s);
    crewTo(to, "Remove singer");
  };
  View* dials = sound->add<View>();
  dials->row().grow().justify(3).alignItems(1);
  static const char* const kName[kDials] = {"Human", "Power", "Breath", "Tune", "Shine", "Room", "Echo"};
  for (int i = 0; i < kDials; ++i) {
    ui::Dial* d = dials->add<ui::Dial>(kName[i], ui::Dial::kLead);
    d->setStyle(ui::Dial::Cap);
    d->tip = kDialTip[i];
    d->format = [](float v) { return std::to_string((int)std::lround(v * 100)) + " %"; };
    d->onPress = [this, i] { dialHold(i, true); };
    d->onRelease = [this, i] { dialHold(i, false); };
    d->onChange = [this, i](float v) { dial(i, v); };
    fDial[i] = d;
  }
  watch();
  follow();
}

void VocalWindow::watch() {
  ui::ArrangeScreen* A = arr();
  if (!A || A == fWatched) return;
  fWatched = A;
  A->liveWatch[this] = [this] { follow(); };
  A->beatWatch[this] = [this](double beat, bool playing) { beatAt(beat, playing); };
}

void VocalWindow::changed() {
  if (arr()) arr()->edited(true);
  follow();
}

void VocalWindow::follow() {
  if (fBusy || !S()) return;
  fBusy = true;
  watch();
  song::Song& s = *S();
  auto midiClip = [&](int t, bool withWords) -> std::string {
    for (const song::Clip& c : s.tracks[(size_t)t].clips)
      if (c.midi && (!withWords || !sv::wordsOf(s.clipValue(c.id)).text.empty())) return c.id;
    return {};
  };
  std::string clip;
  int track = -1, t = 0, i = 0;
  for (const std::string& id : arr()->selected())
    if (clip.empty() && s.findClip(id, t, i) && isVocal(s, t) && s.tracks[(size_t)t].clips[(size_t)i].midi) clip = id, track = t;
  if (clip.empty() && !M.clip.empty() && s.findClip(M.clip, t, i) && isVocal(s, t)) clip = M.clip, track = t;
  if (clip.empty()) {
    std::vector<int> order;
    if (isVocal(s, arr()->selTrack)) order.push_back(arr()->selTrack);
    for (int k = 0; k < (int)s.tracks.size(); ++k)
      if (isVocal(s, k)) order.push_back(k);
    if (const int k = fOnly.empty() ? -1 : s.trackIndex(fOnly); isVocal(s, k)) order = {k};
    for (int withWords = 1; withWords >= 0 && clip.empty(); --withWords)
      for (int k : order)
        if (clip.empty() && !(clip = midiClip(k, withWords)).empty()) track = k;
    if (track < 0 && !order.empty()) track = order[0];
  }
  if (!clip.empty()) fOnly.clear();
  if (clip != M.clip) M.sel = -1, fAuto.clear(), fDirty = false, M.ghost.clear();
  M.clip = clip;
  fTrack = track;
  refresh();
  fBusy = false;
}

void VocalWindow::singerAt(int id, double x, double y) {
  for (Singer& s : M.crew)
    if (s.id == id) {
      fStage->redraw(s);
      s.x = x, s.y = y;
      fStage->redraw(s);
    }
}

void VocalWindow::show(int track) {
  if (!S() || !isVocal(*S(), track)) return;
  std::string id;
  for (int words = 1; words >= 0 && id.empty(); --words)
    for (const song::Clip& c : S()->tracks[(size_t)track].clips)
      if (id.empty() && c.midi && (!words || !sv::wordsOf(S()->clipValue(c.id)).text.empty())) id = c.id;
  const std::string tr = S()->tracks[(size_t)track].id;
  commit();
  if (id.empty()) M.clip.clear(), fOnly = tr;  // no clip yet: the first words make one there
  arr()->select(id.empty() ? std::vector<std::string>{} : std::vector<std::string>{id}, false);
  arr()->selectTrack(track);
  follow();
}

// every part takes the model anew from the song
void VocalWindow::refresh() {
  if (!S()) return;
  song::Song& s = *S();
  sv::useWordList();
  const Value c = M.clip.empty() ? Value() : s.clipValue(M.clip);
  const sv::Words w = sv::wordsOf(c);
  const Value T = fTrack < 0 ? Value() : s.value().get("tracks").at((size_t)fTrack);
  M.said = sv::saidIn(s.value());
  M.rap = M.clip.empty() ? M.rap : w.rap;
  M.takes = w.takes;
  M.notes = c.isObj() ? sv::sungNotes(c) : std::vector<vox::Sung>{};
  M.len = c.isObj() ? std::max(1.0, c.get("len").num()) : 16;
  M.bar = std::max(1.0, s.barBeats(0));
  M.fits = M.clip.empty() ? vox::Fits() : sv::fitsAt(s, M.clip, fLike);
  M.person = fTrack < 0 ? std::string() : sv::person(T);
  M.robot = fTrack >= 0 && sv::robot(T);
  M.who = &sv::singerOf(T);
  if (!fStage->holding()) M.crew = sv::crew(T);
  M.width = 70, M.back = 0;
  fSpreads = fTrack >= 0 && ui::VocalQuick::spread(arr(), s, fTrack, M.width, M.back);
  if (M.sel >= (int)M.notes.size()) M.sel = -1;
  if (!fDirty) {
    M.text = w.text;
    if (fBox->value() != w.text) fBox->setValue(w.text);
  }
  fSing->setOn(!M.rap);
  fRapB->setOn(M.rap);
  fPlay->setText(arr()->playing() ? "Stop" : "Play");
  fPlay->setOn(!M.notes.empty() || arr()->playing());
  fPlay->setEnabled(!M.notes.empty() || fDirty || arr()->playing());
  fPlay->tip = !M.notes.empty() || fDirty || arr()->playing() ? "" : "Type words first";
  fMelodyStep->setName(M.rap ? "Flow" : "Melody", M.rap ? 70 : 82);
  M.drums = M.rap && !M.clip.empty() ? sv::drumMarks(s, M.clip) : sv::Drums{};
  // a rap has its own grid: no pitches to move, no notes to cut in two
  if (M.rap) fRoll->endWord(true);
  else fFlow->endWord(true);
  fRoll->setHidden(M.rap);
  fFlow->setHidden(!M.rap);
  fSplit->setHidden(M.rap);
  fDrumKey->setHidden(!M.rap);
  fDrumKey->invalidate();
  fIdeaB->setText(fOpen ? "Hide ideas" : "Need an idea?");
  fIdeaB->setOn(fOpen);
  fIdeaB->setEnabled(!M.text.empty());
  M.byHand.assign(M.notes.size(), 0);
  for (size_t i = 0; i < M.notes.size(); ++i) M.byHand[i] = sv::changed(c, M.notes[i].from);
  const bool any = M.sel < 0 ? sv::changed(c, -1) : sv::changed(c, M.notes[(size_t)M.sel].from);
  fFree->setEnabled(any);
  fFree->tip = M.sel < 0 ? "Undo every pitch change. Singer decides again" : "Undo pitch changes of picked note. Singer decides again";
  fSplit->setEnabled(M.sel >= 0);
  fDelete->setEnabled(M.sel >= 0);
  fClear->setEnabled(!M.notes.empty());
  fCount->setText(countText());
  bool bad = false;
  fFit->setText(fitText(bad));
  fFit->setRole(bad ? Label::Custom : Label::Mut);
  if (bad) fFit->setColor(ui::pageTheme().rec);
  rows();
  ideas();
  const bool plain = !sv::robot(T);  // the first four shape the instrument's own voice, never a finished line
  for (int i = 0; i < kDials; ++i) {
    if (!fDial[i]->held()) fDial[i]->setValue((float)dialNow(i));
    fDial[i]->setEnabled(!(plain && i < 4));
    fDial[i]->tip = plain && i < 4 ? "Robot effect only" : kDialTip[i];
  }
  voiceShows();
  fFaces->invalidate();
  fChips->changed();
  fRoll->changed();
  fFlow->changed();
  fStage->invalidate();
  invalidate();
}

// The Fits choices (the song, and each other track with notes) and step 4's buttons: built again when they are others
void VocalWindow::rows() {
  song::Song& s = *S();
  std::vector<std::pair<std::string, std::string>> fits{{"", "Song"}};
  for (int i = 0; i < (int)s.tracks.size(); ++i) {
    if (i == fTrack || isVocal(s, i)) continue;
    const bool notes = std::any_of(s.tracks[(size_t)i].clips.begin(), s.tracks[(size_t)i].clips.end(), [](const song::Clip& c) { return c.midi && !c.notes.empty(); });
    if (notes) fits.push_back({s.tracks[(size_t)i].id, s.tracks[(size_t)i].name});
  }
  if (std::none_of(fits.begin(), fits.end(), [&](const auto& f) { return f.first == fLike; })) fLike.clear();
  const std::vector<std::string> names = sv::crewNames(M.rap);
  std::string now = fLike + (M.rap ? "|rap" : "|sing");
  for (const auto& f : fits) now += "|" + f.first + f.second;
  // which preset the crew is
  std::string preset;
  for (const std::string& n : names) {
    const std::vector<Singer> q = sv::crewNamed(M.rap, n);
    bool same = q.size() == M.crew.size();
    for (size_t i = 0; same && i < q.size(); ++i)
      same = q[i].kind == M.crew[i].kind && std::fabs(q[i].x - M.crew[i].x) < .01 && std::fabs(q[i].y - M.crew[i].y) < .01;
    if (same) preset = n;
  }
  now += "|" + preset + (fTrack < 0 ? "|none" : "|") + std::to_string(M.crew.size());
  if (now == fRows) return;
  fRows = now;
  fFitsRow->clearChildren();
  const size_t shown = fits.size() > 4 ? 3 : fits.size();
  for (size_t i = 0; i < shown; ++i) {
    const std::string id = fits[i].first;
    Button* b = fFitsRow->add<Button>(fits[i].second, [this, id] { setLike(id); });
    b->setOn(fLike == id);
    b->label()->oneLine();
    b->shrink(1);
    b->tip = id.empty() ? "Follow song's chords" : "Follow what this track plays";
  }
  if (shown < fits.size()) {
    std::string label = "More";
    for (size_t i = shown; i < fits.size(); ++i)
      if (fits[i].first == fLike) label = fits[i].second;
    Button* b = fFitsRow->add<Button>(label, std::function<void()>{});
    b->drop();
    b->setOn(label != "More");
    b->onClick = [this, b, fits, shown] {
      std::vector<ui::MenuItem> m;
      for (size_t i = shown; i < fits.size(); ++i) {
        ui::MenuItem it;
        it.label = fits[i].second;
        it.check = true;
        it.checked = fits[i].first == fLike;
        it.run = [this, id = fits[i].first] { setLike(id); };
        m.push_back(it);
      }
      ui::openMenu(*window(), m, {b->winRect().left(), b->winRect().bottom() + 2});
    };
  }
  fPresetRow->clearChildren();
  for (const std::string& n : names) {
    Button* b = fPresetRow->add<Button>(n, [this, n] { crewTo(sv::crewNamed(M.rap, n), "Singers"); });
    b->setOn(n == preset);
  }
  fAddRow->clearChildren();
  const std::vector<std::pair<std::string, std::string>> add = M.rap ? std::vector<std::pair<std::string, std::string>>{{"+ Double", "dbl"}, {"+ Rhymes", "spot"}, {"+ Ad-lib", "adl"}, {"+ Octave", "oct"}}
                                                                    : std::vector<std::pair<std::string, std::string>>{{"+ Double", "dbl"}, {"+ Higher", "up"}, {"+ Lower", "dn"}, {"+ Octave", "oct"}};
  for (const auto& [label, kind] : add) {
    Button* b = fAddRow->add<Button>(label, [this, k = kind] { addSinger(k); });
    b->setEnabled(M.crew.size() < 10);
  }
}

void VocalWindow::ideas() {
  fIdeasView->setHidden(!fOpen || M.text.empty());
  if (!fOpen || M.clip.empty() || M.text.empty()) return;
  struct Kind { const char *name, *about; };
  static const Kind kSung[3] = {{"Catchy", "Small steps"}, {"Soaring", "Opens up high"}, {"Close", "Low and calm"}},
                    kRapped[3] = {{"On beat", "Accents on drums"}, {"Off beat", "Accents between"}, {"Triplets", "Three to a beat"}};
  std::vector<Ideas::Idea> v;
  for (int i = 0; i < 3; ++i) {
    const Kind& k = M.rap ? kRapped[i] : kSung[i];
    Ideas::Idea d{k.name, k.about, sv::draft(*S(), M.clip, M.rap, i, fSeed, fLike)};
    const auto f = vox::fitOf(d.notes, M.fits);
    if (!M.rap) d.on = f.first, d.of = f.second;
    d.used = d.notes.size() == M.notes.size() && std::equal(d.notes.begin(), d.notes.end(), M.notes.begin(), [](const vox::Sung& a, const vox::Sung& b) {
      return std::fabs(a.b - b.b) < .002 && std::fabs(a.l - b.l) < .002 && std::fabs(a.m - b.m) < .5;
    });
    v.push_back(std::move(d));
  }
  const bool chords = std::any_of(M.fits.at.begin(), M.fits.at.end(), [](const vox::Fits::At& a) { return a.chord != 0; });
  fIdeasView->set(std::move(v), chords);
}

std::string VocalWindow::countText() const {
  const std::vector<vox::Line> lines = vox::linesOf(M.text, &M.said);
  size_t n = 0;
  for (const vox::Line& l : lines) n += l.size();
  if (!n) return {};
  const std::string syll = std::to_string(n) + (n == 1 ? " syllable" : " syllables");
  if (!M.rap) return syll;
  return std::to_string(lines.size()) + " of " + std::to_string((int)std::lround(M.len / M.bar)) + " bars, " + syll;
}

std::string VocalWindow::fitText(bool& bad) {
  bad = false;
  if (M.notes.empty() && M.rap) return M.text.empty() ? "Type words" : "Press Need an idea?";
  if (M.notes.empty()) return M.text.empty() ? "Type words, or double-click grid to add a note" : "Press Need an idea?, or double-click grid";
  const int wait = M.clip.empty() ? 0 : sv::waiting(S()->clipValue(M.clip), M.said);
  if (wait) return std::to_string(wait) + (wait == 1 ? " syllable waits for a note" : " syllables wait for a note");
  if (M.rap) return std::to_string((int)std::lround(S()->bpm)) + " BPM";
  const std::string name = M.who->name;
  int out = 0;
  for (const vox::Sung& n : M.notes) {
    out += n.m < M.who->lo || n.m > M.who->hi;
  }
  if (out) {
    bad = true;
    return std::to_string(out) + (out == 1 ? " note outside " : " notes outside ") + name + "'s range";
  }
  static const char* const kNote[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
  std::string t;
  if (M.fits.root >= 0) t = std::string(kNote[M.fits.root % 12]) + (vox::Fits::in(M.fits.scale, M.fits.root + 3) ? " minor, " : " major, ");
  const auto f = vox::fitOf(M.notes, M.fits);
  const bool chords = std::any_of(M.fits.at.begin(), M.fits.at.end(), [](const vox::Fits::At& a) { return a.chord != 0; });
  t += std::to_string(f.first) + " of " + std::to_string(f.second) + (chords ? " main notes on chord" : " main notes in key");
  return t;
}

// ---------------------------------------------------------------------------------------------------- the words
bool VocalWindow::ensureClip() {
  if (!S()) return false;
  if (!M.clip.empty()) return true;
  bool made = false;
  if (fTrack < 0) {
    const int t = cmds::addInstrumentTrack(fApp, "thrt", "Add a Vocal track");
    if (t < 0) return false;
    fTrack = t;
    made = true;
    S()->amendNext();
    sv::setPerson(*S(), fTrack, "mira");
  }
  const double bar = std::max(1.0, S()->barBeats(0));
  const double at = std::floor(std::max(0.0, arr()->cursor()) / bar) * bar;
  if (made) S()->amendNext();
  const std::string id = S()->addMidiClip(fTrack, at, bar * 4, "Add Vocal clip");
  if (id.empty()) return false;
  M.clip = id;
  fAuto = signature(S()->clipValue(id));
  arr()->select({id}, false);
  return true;
}

void VocalWindow::typed(const std::string& t) {
  M.text = t;
  fDirty = true;
  fCount->setText(countText());
  fPlay->setEnabled(!t.empty() || !M.notes.empty());
  fChips->changed();
  fCommitAt = now() + .45;  // a short rest of the hand, not every letter
  wakeAt(fCommitAt);
}
void VocalWindow::wake(double t) {

  if (!fDirty) return;
  if (t + 1e-3 >= fCommitAt) commit();
  else wakeAt(fCommitAt);  // more was typed since the wake was asked for
}

bool VocalWindow::untouched() {
  if (M.clip.empty()) return true;
  const Value c = S()->clipValue(M.clip);
  return !c.get("notes").size() || signature(c) == fAuto;
}

void VocalWindow::commit() {
  if (!fDirty || !S()) return;
  fDirty = false;
  const std::string text = M.text;
  if (text.empty() && M.clip.empty()) return;
  const bool fresh = M.clip.empty();
  if (!ensureClip()) return;
  song::Song& s = *S();
  const Value was = s.clipValue(M.clip);
  if (sv::wordsOf(was).text == text) return changed();
  const bool mine = untouched();
  const bool made = fresh || (!fAuto.empty() && signature(was) == fAuto);
  bool step = fresh;  // what follows belongs to the step that made the clip
  // a clip of the window's own grows with its words: two bars a sung line, one a rapped one
  if (made) {
    const vox::Said own = sv::saidIn(s.value());
    const double bar = std::max(1.0, s.barBeats(0));
    const int lines = (int)vox::linesOf(text, &own).size();
    const double len = bar * std::clamp(lines * (M.rap ? 1 : 2), 4, 32);
    if (len != was.get("len").num()) {
      if (step) s.amendNext();
      s.editClip(M.clip, "Words", [&](Value& c) {
        c = fm::objWith(c, fm::key("len"), Value::num(len));
        return true;
      });
      step = true;
    }
  }
  if (step) s.amendNext();
  if (!sv::setText(s, M.clip, text)) return changed();
  if (M.rap && !sv::wordsOf(s.clipValue(M.clip)).rap && !text.empty()) {
    s.amendNext();
    sv::setRap(s, M.clip, true);
  }
  if (mine && !text.empty()) {  // the melody follows the words while nobody has touched it
    s.amendNext();
    if (M.rap) sv::writeFlow(s, M.clip, (vox::FlowIdea)fIdea, fSeed);
    else sv::writeMelody(s, M.clip, (vox::Idea)fIdea, fSeed, fLike);
    fAuto = signature(s.clipValue(M.clip));
  }
  changed();
}

void VocalWindow::write(int idea) {
  commit();
  if (M.clip.empty()) return;
  fIdea = idea;
  M.ghost.clear();
  M.sel = -1;
  const bool ok = M.rap ? sv::writeFlow(*S(), M.clip, (vox::FlowIdea)idea, fSeed) : sv::writeMelody(*S(), M.clip, (vox::Idea)idea, fSeed, fLike);
  if (!ok) return;
  fAuto = signature(S()->clipValue(M.clip));
  changed();
}

void VocalWindow::setRap(bool on) {
  commit();
  if (M.clip.empty() || !S()) {
    M.rap = on;
    refresh();
    return;
  }
  const bool mine = untouched() && !M.text.empty();
  M.sel = -1;
  if (!sv::setRap(*S(), M.clip, on)) return;
  if (mine) {
    S()->amendNext();
    if (on) sv::writeFlow(*S(), M.clip, (vox::FlowIdea)fIdea, fSeed);
    else sv::writeMelody(*S(), M.clip, (vox::Idea)fIdea, fSeed, fLike);
    fAuto = signature(S()->clipValue(M.clip));
  }
  changed();
}

void VocalWindow::setLike(const std::string& like) {
  commit();
  const bool mine = !M.clip.empty() && !M.text.empty() && !M.rap && untouched();
  fLike = like;
  if (mine) return write(fIdea);
  refresh();
}

void VocalWindow::play() {
  if (fOffer && !fOffer->hidden() && arr() && !arr()->playing()) static_cast<Offer*>(fOffer)->point();  // no voice yet: the silence has a reason
  if (!arr() || !S()) return;
  if (arr()->playing()) {
    if (arr()->lock && !arr()->lock->again("stop")) return;
    arr()->stop();
    beatAt(0, false);
    return;
  }
  commit();
  int t = 0, i = 0;
  if (M.clip.empty() || M.notes.empty() || !S()->findClip(M.clip, t, i)) return;
  const song::Clip& c = S()->tracks[(size_t)t].clips[(size_t)i];
  if (fWithSong) arr()->playSpan(c.start, c.start + c.len);
  else arr()->hearClip(M.clip, c.start);
  fPlay->setText("Stop");
}

void VocalWindow::beatAt(double beat, bool playing) {
  if (fSpreads && S() && fTrack >= 0 && fTrack < (int)S()->tracks.size()) {  // a lane moves all of them
    const double w = M.width, d = M.back;
    ui::VocalQuick::spread(arr(), *S(), fTrack, M.width, M.back);
    if (std::fabs(w - M.width) > .25 || std::fabs(d - M.back) > .0025) fStage->invalidate();
    else M.width = w, M.back = d;
  }
  int t = 0, i = 0;
  double b = -1;
  if (playing && !M.clip.empty() && S() && S()->findClip(M.clip, t, i)) {
    const song::Clip& c = S()->tracks[(size_t)t].clips[(size_t)i];
    if (beat >= c.start && beat < c.start + c.len) b = beat - c.start;
  }
  const std::string label = playing ? "Stop" : "Play";
  if (fPlay->describe() != label) fPlay->setText(label);
  const double was = M.beat;
  if (b == was) return;
  M.beat = b;
  if (noteAt(M, was) != noteAt(M, b)) fChips->invalidate(), fFaces->invalidate();
  if (M.rap) fFlow->beatMoved(was);
  else fRoll->beatMoved(was);
}

// ---------------------------------------------------------------------------------------------------- the sound
void VocalWindow::pick(const std::string& person) {
  commit();
  if (!ensureClip() || fTrack < 0) return;
  const bool mine = untouched() && !M.text.empty() && !M.rap;
  const Value T = S()->value().get("tracks").at((size_t)fTrack);
  bool did = sv::robot(T) && sv::setAlgorithm(*S(), fTrack, sv::algorithms()[0].id);  // a singer is picked: the Robot effect is off, in the same undo step
  if (sv::person(T) != person) {
    if (did) S()->amendNext();
    if (sv::setPerson(*S(), fTrack, person)) {
      did = true;
      if (mine) {  // the melody is written anew for this voice's range
        S()->amendNext();
        sv::writeMelody(*S(), M.clip, (vox::Idea)fIdea, fSeed, fLike);
        fAuto = signature(S()->clipValue(M.clip));
      }
    }
  }
  if (did) changed();
}

void VocalWindow::crewTo(const std::vector<Singer>& to, const char* label, bool live) {
  if (fTrack < 0 && (!ensureClip() || fTrack < 0)) return;
  if (sv::setCrew(*S(), fTrack, to, label, live)) changed();
}

void VocalWindow::putBack() {
  double x = 0, y = 0;
  if (!std::exchange(fMoved, false) || !S() || !sv::storedSinger(*S(), fMovedOn, fMovedId, x, y)) return;
  arr()->engine().params(sv::liveSinger(fMovedOn, fMovedId, x, y));
  if (ui::MixerPanel* P = arr()->mixer()) P->stagePane()->singerMoved(S()->trackIndex(fMovedOn), fMovedId, x, y);
}

void VocalWindow::addSinger(const std::string& kind) {
  std::vector<Singer> to = M.crew;
  if (to.size() >= 10) return;
  int id = 0, same = 0;
  for (const Singer& s : to) id = std::max(id, s.id), same += s.kind == kind;
  // where the most room is left, left and right in turn, none on top of another
  const bool near_ = kind == "dbl" || kind == "spot";
  double x = 0, y = near_ ? .35 : .55, best = -1;
  for (double py : {near_ ? .35 : .55, near_ ? .15 : .8})
    for (double px : {-.75, .75, -.45, .45, -.95, .95, -.2, .2, -.6, .6, 0.0}) {
      double room = 9;
      for (const Singer& s : to) room = std::min(room, std::hypot((s.x - px) * 1.6, s.y - py));
      if (std::min(room, .35) > best + 1e-9) best = std::min(room, .35), x = px, y = py;
    }
  to.push_back({id + 1, kind, "", x, y});
  crewTo(to, "Add singer");
}

// Human, Power, Breath and Room are knobs of the instrument (their lanes and pads follow); Tune and Shine are kept beside
// them; Echo is the mix of an echo on the track
namespace {
const char* const kKnob[7] = {"human", "press", "breath", "vtune", "vair", "space", ""};
}
int VocalWindow::echoSlot(int track) {
  const Value F = S()->value().get("tracks").at((size_t)track).get("fx");
  for (size_t i = 0; i < F.size(); ++i)
    if (F.at(i).get("type").str() == "delay") return (int)i;
  return -1;
}
double VocalWindow::dialNow(int which) {
  if (fTrack < 0 || !S()) return which == 0 ? .35 : which == 1 ? .55 : which == 2 ? .18 : which == 5 ? .2 : 0;
  const Value T = S()->shown().get("tracks").at((size_t)fTrack);
  if (which == 6) {
    const int i = echoSlot(fTrack);
    if (i < 0) return 0;
    const Value f = T.get("fx").at((size_t)i);
    if (f.get("on").isBool() && !f.get("on").boolean()) return 0;
    const Value m = f.get("p").get("mix");
    return (m.isNum() ? m.num() : 25) / 100;
  }
  static const double kDef[7] = {35, 55, 18, 0, 0, 20, 0};
  const Value v = T.get("inst").get(kKnob[which]);
  return (v.isNum() ? v.num() : kDef[which]) / 100;
}
void VocalWindow::dialHold(int which, bool on) {
  if (on) {
    commit();
    if (fTrack < 0) ensureClip();
  }
  if (fTrack < 0 || !S()) return;
  const std::string pid = "i:" + S()->tracks[(size_t)fTrack].id + ":" + kKnob[which];
  if (which == 6) {
    if (!on) S()->endGesture(), changed();
    return;
  }
  arr()->holdKnob(pid, on);
  if (!on) changed();
}
void VocalWindow::dial(int which, double v) {
  if (fTrack < 0 && (!ensureClip() || fTrack < 0)) return;
  song::Song& s = *S();
  const double pct = std::round(v * 100);
  if (which == 6) {
    const int slot = echoSlot(fTrack);
    const dev::DeviceDef* d = dev::Catalog::get().fx("delay");
    if (!d || (slot < 0 && pct <= 0)) return;
    s.editTrack(fTrack, "Echo", [&](Value& t) {
      std::vector<Value> xs;
      const Value F = t.get("fx");
      for (size_t i = 0; i < F.size(); ++i) xs.push_back(F.at(i));
      if (slot < 0) {  // a new echo, three sixteenths late
        Value f = dev::newFx(*d, "fx" + fm::edits::newId());
        Value p = f.get("p");
        p = fm::objWith(p, fm::key("sync"), Value::str("1/8 dotted"));
        p = fm::objWith(p, fm::key("feedback"), Value::num(35));
        f = fm::objWith(f, fm::key("p"), fm::objWith(p, fm::key("mix"), Value::num(pct)));
        xs.push_back(f);
      } else {
        Value f = xs[(size_t)slot];
        f = fm::objWith(f, fm::key("on"), Value::boolean(true));
        xs[(size_t)slot] = fm::objWith(f, fm::key("p"), fm::objWith(f.get("p"), fm::key("mix"), Value::num(pct)));
      }
      t = fm::objWith(t, fm::key("fx"), fm::makeArr(std::move(xs)));
      return true;
    }, fDial[which]->held());
    if (arr()) arr()->edited(true);
    return;
  }
  arr()->turnKnob("i:" + s.tracks[(size_t)fTrack].id + ":" + kKnob[which], v);
}

// the ground the four cards lie on, a shade under them
void VocalWindow::paint(SkCanvas* c, const ui::Ctx& x) {
  Box::paint(c, x);
  if (ui::glassBody) return;
  const float r = cornerRadius();
  c->drawRRect(SkRRect::MakeRectXY(bounds(), r, r), fill(ui::mix(x.th.display, x.th.panel, .55f)));
  c->drawRRect(SkRRect::MakeRectXY(bounds().makeInset(.5f, .5f), r, r), stroke(x.th.tipEdge, 1));
}

// ---------------------------------------------------------------------------------------------------- the real voice
// Only what can sing now is offered (Scylla's Band is not built). The old voice is an effect, a card of its own after
// the singers, and never stands in for one.
void VocalWindow::voiceShows() {
  if (!S()) return;
  song::Song& s = *S();
  const Value T = fTrack < 0 ? Value() : s.value().get("tracks").at((size_t)fTrack);
  singer::Keeper* K = fApp.singer();
  const bool effect = fTrack >= 0 && sv::robot(T), have = K && K->network().here();
  std::string text, why;
  std::vector<uint8_t> sung(M.notes.size(), kHeard);
  if (!effect && !have && fTrack >= 0) sung.assign(M.notes.size(), kNoVoice);
  if (!effect && have && fTrack >= 0) {
    const std::string id = s.tracks[(size_t)fTrack].id;
    const singer::Keeper::State st = K->state(id);
    const int left = st.lines - st.ready - st.failed;  // takes of all singers not sung as they stand now
    // one number for all of them: how much of it stands as it is now (lines on screen and takes of doubles are not the same)
    const std::string done = " " + std::to_string(st.lines ? std::min(99, (st.ready + st.failed) * 100 / st.lines) : 0) + " %";
    if (!st.broken.empty()) text = "Real voice not working", why = st.broken;
    else if (left > 0 && !st.waits.empty())
      text = st.waits == "power" ? "Real voice waits to save power" : st.waits == "Stop" ? "Real voice sings after Stop" : "Real voice waits for recording";
    else if (left > st.renewing)
      text = "Singing" + done;
    else if (left > 0) text = "Renewing" + done;
    else if (st.failed) text = std::to_string(st.failed) + " not sung";
    const double start = M.clip.empty() ? 0 : s.clipValue(M.clip).get("start").num();
    for (size_t i = 0; i < M.notes.size(); ++i) {
      const double beat = start + M.notes[i].b + M.notes[i].l / 2;
      const singer::Keeper::Is is = K->lineIs(id, beat);
      if (is == singer::Keeper::Is::Failed) sung[i] = kNotSung;
      else if (is == singer::Keeper::Is::Waiting || is == singer::Keeper::Is::Singing) sung[i] = K->renews(id, beat) ? kRenewing : kFirst;
    }
  }
  std::vector<Model::At> pitch;
  if (!effect && K && fTrack >= 0 && !M.clip.empty()) {
    const double start = s.clipValue(M.clip).get("start").num();
    const Value tune = T.get("inst").get("tune");
    const int up = tune.isNum() ? (int)std::lround(tune.num()) * 100 : 0;  // the notes on screen are the written ones
    for (const auto& q : K->pitch(s.tracks[(size_t)fTrack].id, start, start + M.len)) pitch.push_back({q.beat - start, q.cents ? q.cents - up : 0});
  }
  if (M.pitch != pitch) M.pitch = std::move(pitch), fRoll->invalidate();
  if (M.pitch.empty()) fRoll->draws = false;
  fDraw->setEnabled(!M.pitch.empty());
  fDraw->setOn(fRoll->draws);
  fDraw->tip = M.pitch.empty() ? "Real singer has to sing it first" : "Draw over sung line. Only what you draw is sung again";
  bool moved = false;
  if (M.sung != sung) M.sung = std::move(sung), fRoll->invalidate();
  if (fReal->describe() != text) fReal->setText(text), moved = true;
  fReal->tip = why;
  const std::string name = sv::algorithms()[0].name;
  if (fAlg->describe() != name) fAlg->setText(name), moved = true;
  if (fAlg->hidden() != effect) fAlg->setHidden(effect), moved = true;
  if (fOffer->hidden() != (effect || have)) fOffer->setHidden(effect || have), moved = true;
  if (moved) relayout(), invalidate(), fFaces->invalidate();
}

void VocalWindow::voiceMenu() {
  if (!S() || !window()) return;
  ui::MenuItem it;
  it.label = sv::algorithms()[0].name;
  it.check = it.checked = true;
  it.run = [this] {
    if (fApp.singer() && !fApp.singer()->network().here()) getVoice();
  };
  ui::openMenu(*window(), {it}, {fAlg->winRect().left(), fAlg->winRect().bottom() + 2});
}

void VocalWindow::pickRobot() {
  commit();
  if (!ensureClip() || fTrack < 0) return;
  if (sv::setAlgorithm(*S(), fTrack, "sketch")) changed();
}

void VocalWindow::getVoice() {
  if (fApp.ai()) singer::openDownload(*fApp.ai(), "soulx");
}

// the small arrows between the four steps
void VocalWindow::paintOver(SkCanvas* c, const ui::Ctx& x) {
  Box::paintOver(c, x);
  auto arrow = [&](float cx, float cy, bool down) {
    c->drawCircle(cx, cy, 8.5f, fill(x.th.panel2));
    SkPaint p = stroke(x.th.lab, 1.5f);
    p.setStrokeCap(SkPaint::kRound_Cap);
    if (down) c->drawLine(cx - 3, cy - 1.5f, cx, cy + 1.5f, p), c->drawLine(cx, cy + 1.5f, cx + 3, cy - 1.5f, p);
    else c->drawLine(cx - 1.5f, cy - 3, cx + 1.5f, cy, p), c->drawLine(cx + 1.5f, cy, cx - 1.5f, cy + 3, p);
  };
  const SkRect voice = fVoiceStep->frame(), words = fWordsStep->frame(), melody = fMelodyStep->frame(), sound = fSoundStep->frame();
  const float rowTop = fVoiceStep->parent()->frame().top();
  arrow(voice.right() + kGap / 2, rowTop + kRow1 / 2, false);
  arrow(words.left() + words.width() / 2, rowTop + words.bottom() + kGap / 2, true);
  arrow(melody.centerX(), sound.top() - kGap / 2, true);
}

bool VocalWindow::key(const KeyEvent& e) {
  if (e.down && e.key == Key::Space && !e.mods) {
    play();
    return true;
  }
  return false;
}

View* fWindow = nullptr;

}  // namespace

View* open(AppCore& app, int track) {
  ui::Window& win = app.ui();
  ui::ArrangeScreen* A = app.arrangement();
  if (!A || !A->song()) return nullptr;
  if (fWindow && win.hasLayer(fWindow)) {
    win.raise(fWindow);
    if (track >= 0) static_cast<VocalWindow*>(fWindow)->show(track);
    else static_cast<VocalWindow*>(fWindow)->follow();
    return fWindow;
  }
  // another clip is picked: the window goes there (chained once for each arrangement screen)
  static ui::ArrangeScreen* chained = nullptr;
  if (chained != A) {
    chained = A;
    auto before = A->onSelection;
    A->onSelection = [before, &app] {
      if (before) before();
      if (fWindow && app.ui().hasLayer(fWindow)) static_cast<VocalWindow*>(fWindow)->follow();
    };
  }
  const SkSize all = win.size();
  fWindow = win.openLayer(std::make_unique<VocalWindow>(app), {(all.width() - kW) / 2, std::max(40.f, (all.height() - 662) / 2)}, false, false);
  if (fWindow && track >= 0) static_cast<VocalWindow*>(fWindow)->show(track);
  return fWindow;
}

void singerShows(AppCore& app) {
  if (fWindow && app.ui().hasLayer(fWindow)) static_cast<VocalWindow*>(fWindow)->voiceShows();
}

void install(AppCore& app) {
  frame::CommandDef d;
  d.id = "vocal.window";
  d.title = "Vocal window";
  d.group = "View";
  d.keywords = "sing rap lyrics words melody singer voice vocal";
  d.run = [&app] { open(app); };
  app.frame().cmds.add(std::move(d));
  if (dev::DevicesDock* D = app.devicesDock()) {
    D->vocal = [&app] { open(app); };
    D->learnPart = [&app](const std::string& track, const std::string& from) { return rest::learnPart(app, track, from); };
    D->partSources = [&app](const std::string& track) {
      const song::Song* S = app.arrangement() ? app.arrangement()->song() : nullptr;
      return S ? rest::partSources(*S, track) : std::vector<std::pair<std::string, std::string>>();
    };
  }
  ui::ArrangeScreen* A = app.arrangement();
  if (!A) return;
  if (A->mixer()) A->mixer()->singerHeld = [&app](int track, int id, double x, double y) {
    if (fWindow && app.ui().hasLayer(fWindow))
      if (VocalWindow* w = static_cast<VocalWindow*>(fWindow); w->track() == track) w->singerAt(id, x, y);
  };
  if (A->mixer()) A->mixer()->vocal = [&app](int track) { open(app, track); };
  auto before = A->clipMenuExtra;
  A->clipMenuExtra = [before, &app](const std::string& id, std::vector<ui::MenuItem>& items) {
    if (before) before(id, items);
    ui::ArrangeScreen* A = app.arrangement();
    int t = 0, i = 0;
    if (!A || !A->song() || !A->song()->findClip(id, t, i) || !isVocal(*A->song(), t) || !A->song()->tracks[(size_t)t].clips[(size_t)i].midi) return;
    ui::MenuItem m;
    m.label = "Sing words";
    m.run = [&app, id] {
      if (ui::ArrangeScreen* A = app.arrangement()) A->select({id}, false);
      open(app);
    };
    items.push_back(m);
  };
}

}  // namespace fn::vocal
