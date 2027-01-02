// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 3/4): the platform-independent app. The platform layer feeds it input and asks it to draw
// one frame into the window's single surface when needsFrame() says something changed.
// Stage 4: the content is the retained view tree (core/ui/), here the widget gallery; the contract with the platform stays.
#pragma once
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <ctime>
#include <vector>

#include "ctl/playable.h"
#include "core/ui/hdr.h"
#include "core/comfort.h"
#include "core/energy.h"
#include "core/hud.h"
#include "core/keep_beside.h"
#include "core/magnet_learning.h"
#include "core/text.h"
#include "core/ui/gallery.h"
#include "core/ui/view.h"
#include "arrange/arrange.h"
#include "mixer/cables.h"
#include "keyboard/key_piano.h"
#include "devices/dock.h"
#include "ctl/controllers.h"
#include "ctl/song_model.h"
#include "decks/decks.h"
#include "touchbar/bar.h"
#include "frame/frame.h"
#include "frame/update_install.h"
#include "ai/ai.h"
#include "files/files.h"
#include "platform/platform.h"
#include "plugins/faces.h"
#include "plugins/plugins.h"
#include "plugins/ara_host.h"

namespace fn::sim {
class SimilarFeature;
}
namespace fn::smp {
class SamplesFeature;
}
namespace fn {
namespace tpl { struct NewSong; }
namespace bench { class B1Runner; }
namespace smp { class SamplesFeature; }
namespace rest { class AutoFreeze; class DetailRun; class Standby; class Sealer;
class Foresight; class SoundHistory; }
namespace singer { class Keeper;
class Network; }
namespace video { class Scorer; }
namespace plug { class PicKeeper; class PresetKeeper; }
namespace picker { class System; }
namespace places { struct Drag; class FilesPage; class Scanner; }
namespace splice { class SplicePage; class Client; }
namespace account { class Client; }
namespace cloud { class Cloud; }
namespace together { class Together; }
namespace dev { class DragMark; }
namespace ui { class StashPage; class Reader; }
class SoundPage;
class Desktops;
class DeskSystem;
class RoomFix;
class HeadFix;
class SoundCards;
class SpeakerSet;
class ShowEar;
namespace clipfx { class ClipFx; class ClipDock; }

class SetList;
class ShowPlace;

// what Save a Copy suggests: the song, date and time (local), ".421"
std::string copyFileName(const std::string& song, std::time_t at);

namespace visuals { class Wall; }
class AppCore {
 public:
  // startup = true: the first frame also runs the app frame's start-up (crash offer, session restore, start screen);
  // tests pass false.
  explicit AppCore(Host& host, int shapes = 2000, bool startup = true);
  // the toolkit test screens (widget gallery, shapes test): set only by the test programs (core/ui/test_screens.cpp,
  // CMake fn_testscreens); the app itself is built without them (Ilja 21 Dec 2026)
  static ui::Gallery (*testScreens)(ui::Window& w, int shapes);
  ~AppCore();
  static bool usesProjectKey(const song::Song& s, bool keyEdit = false);

  static const std::vector<std::string>& menuIds();  // registry commands in the menu bar (Command::FirstById + index)
  bool menuEnabled(Command c) const;  // false = grey in the native menu bar: it needs an open song
  bool menuChecked(Command c) const;  // a tick in the native menu bar
  bool keyUsed(Key key, uint32_t mods) const;  // a command has this key somewhere: the Mac's own menu items (Hide) give it up
  std::vector<Menu> menusNow() const;    // menus() with the keys as they are now (own keys)
  static const char* menuCommand(Command c);  // the registry's command behind a menu item (nullptr = none)
  static std::vector<Menu> menus();  // the native menu bar, same on every platform (core/menu_bar.cpp holds the list)
  static std::vector<MenuItem> menuItems(const std::vector<Menu>& m);  // every item that runs something, submenus opened up

  // Frame contract: draw only when needsFrame(now) is true. Everything is in points; scale = pixels per point.
  bool needsFrame(double now) const;
  video::Scorer* video() const { return fVideo.get(); }
  visuals::Wall* visuals() const { return fWall.get(); }
  void engineReady();  // after Host::wakeFromThread(): the engine has answers or events, taken without a frame
  // full = redraw everything (tests compare it with the dirty-area result)
  // task SPB: the first half of a frame, before the platform takes a drawable: animation ticks and layout. false = nothing
  // on the screen changed, so skip the frame (no drawable, no copy, no present).
  bool prepare(int widthPx, int heightPx, float scale, double now);
  void draw(SkCanvas* c, int widthPx, int heightPx, float scale, double now, bool full = false);
  void frameDone(const FrameTiming& t);
  // Settings > Performance > Frame limit: false = this display refresh is skipped (the platform asks after needsFrame)
  // (the Energy saver's fewer frames count only real pictures: while a line moves over them every refresh may come, see prepare())
  bool frameDue(double now) const { return (fFrameLimit <= 0 || now - fDrawnAt >= 1.0 / fFrameLimit - 0.002) && (wholeDue(now) || fUi.linesMove(now)); }
  const FrameStats& stats() const { return fStats; }

  // Input (all in points, UI thread).
  void pointer(const PointerEvent& e);
  void scroll(const ScrollEvent& e);
  void pinch(const PinchEvent& e);
  void key(const KeyEvent& e);
  bool partKey(const KeyEvent& e);  // Live: 1 to 9
  bool fFillKey = false;  // key 0 is down: Live's Fill
  // keys that do something while they are held (ease/holds.cpp): every key, pointer and modifier passes them first
  std::function<bool(const KeyEvent&)> heldKey;
  std::function<void(const PointerEvent&, bool after)> heldPointer;
  // the mouse is on the phone (rest/phone_window.cpp): true = it took this
  std::function<bool(const PointerEvent&)> phonePointer;
  std::function<bool(const ScrollEvent&)> phoneScroll;
  std::function<bool(const KeyEvent&)> phoneKey;
  std::function<void(uint32_t)> heldMods;
  std::function<void()> heldLost;    // the keyboard went to another window or program: their releases will not come
  std::function<bool()> heldText;    // true: the text that comes now is of a key they took
  // The platform tells it when the window loses the keyboard or the app goes to the back (Mac: windowDidResignKey, Windows:
  // WM_KILLFOCUS, web: blur). Everything that lasts as long as a key or a button is held ends here
  void keysLost();
  void sayKeys();  // to the thread that plays the computer's keys (keyboard/quick_keys.h)
  void modifiers(uint32_t mods) { pickerMods(mods); if (heldMods) heldMods(mods); fUi.modifiers(mods); }  // Shift / Cmd / Alt went down or up (the pointer's shape)
  void capsLock(bool lit);  // the platform tells it with every key and when the app comes to the front
  void text(const TextEvent& e);
  void filesDropped(const std::vector<std::string>& paths, float x, float y);
  void command(Command c, bool byKey = false);  // byKey: the Mac's menu bar took its key
  void resized() { fUi.invalidateAll(); }
  // task NUI13: the window moved / the app went to the back: the plug-in panels follow / hide
  void windowMoved();
  // core/window_top.cpp: the window's own buttons in the song tabs' row
  void windowTopChanged();                   // Host::windowTop() says something else (full screen, maximized)
  WindowPart windowPart(float x, float y) const;
  void windowButton(WindowPart hot, bool down);  // the pointer is over / pressing one of the buttons drawn here
  void appShown(bool shown);
  bool pluginProcess(unsigned long pid) const;  // one of the processes the plug-ins run in: while its window is in front, so is the app
  void timeUp();  // Host::callLater
  void nowAndThen();  // the buttons that move by themselves a few times a minute
  void screenMaybeChanged();  // the window came onto another screen, or its resolution changed
  void systemLookChanged();  // the computer went light or dark: the themes with two halves follow

  // the platform's quit button or menu: true = close now (nothing is asked: the song comes back at the next start)
  bool closeAsked(bool system = false) { return mayQuit(system); }  // system: the computer logs off or shuts down, so nothing is asked
  void takesBack(bool start);  // recordings a crash or a power cut left behind go back into their songs
  void noteEditsNow() { noteEdits(); }  // (tests)
  bool reopenLast();  // the song as it was at the last quit, never-saved work included; false = there is none
  // the same in steps, for the splash: the file is read on another thread while the window goes on drawing.
  // 0 = still reading (call again on a later frame), 1 = the song is back, -1 = there is none
  int reopenStep();
  // what the listening stage does: the reference window's mode with the Settings' mono, swap and safety limiter
  void setListenMode(const std::string& mode) { fListenMode = mode; sendListen(); }
  void sendListen();
  rest::AutoFreeze* autoFreeze() { return fFreeze; }
  rest::DetailRun* detailRun() { return fDetail; }
  singer::Keeper* singer() { return fSinger; }  // Vocal's real voice
  void wireSinger();  // core/app_sing.cpp
  void wireSinger(std::unique_ptr<singer::Network> net);  // a test gives its own network
  void dropSinger();
  rest::Standby* standby() { return fStandby; }
  rest::Sealer* sealer() { return fSealer; }
  rest::Foresight* foresight() { return fForesight; }
  rest::SoundHistory* soundHistory() { return fSoundHistory; }
  SoundPage* sound() { return fSound.get(); }  // Settings > Audio
  RoomFix& room() { return *fRoom; }           // room correction
  SoundCards& cards() { return *fCards; }      // several sound cards at once
  SoundCards* cardsIf() { return fCards.get(); }
  SpeakerSet& speakers() { return *fSpeakers; }  // your speakers, where they stand and what each plays
  ShowEar& ear() { return *fEar; }  // a microphone that listens along during a show
  ShowEar* earIf() { return fEar.get(); }
  SpeakerSet* speakersIf() { return fSpeakers.get(); }
  RoomFix* roomIf() { return fRoom.get(); }    // null while the app closes
  HeadFix& head() { return *fHead; }           // headphone correction
  HeadFix* headIf() { return fHead.get(); }

  // Test and HUD state.
  bool animating() const { return fG.shapes && fG.shapes->playing; }
  bool hudVisible() const { return fFrame->prefs.flag("performance.hud"); }
  bool hudSimple() const { return fFrame->prefs.text("performance.hudStyle") == "simple"; }
  SkRect hudBox() const;  // where it is drawn, platform points
  frame::AppFrame& frame() { return *fFrame; }
  void openPlaceLink(std::string_view url);  // on the UI thread, from the system
  const std::string& typed() const { static const std::string none; return fG.name ? fG.name->value() : none; }  // the gallery's Name field
  const std::vector<std::string>& files() const { return fFiles; }
  int shapeCount() const { return fG.shapes ? fG.shapes->scene().count() : 0; }
  ui::Window& ui() { return fUi; }
  ui::Reader& reader() { return *fReader; }  // what a screen reader walks (core/app_reader.cpp)
  ui::Gallery& gallery() { return fG; }
  // stage 6: the arrangement (shown once a song is open, or View > Arrangement)
  ui::ArrangeScreen* arrangement() const { return fArr; }
  ui::KeyPiano* keyPiano() const { return fKeys; }
  // keypad, game controller and trackpad as instruments (ctl/playable.h); the platform says what was pressed
  ctl::Playable& playable();
  void playButton(ctl::PlayFrom from, int code, bool down, float vel = 0.8f);
  void playFinger(int finger, float x, float y, bool down);
  dev::DevicesDock* devicesDock() const { return fDevices; }
  ui::View* bottomBar() const { return fArrBottom; }  // the transport bar and the Map
  bool devicesOn() const { return fDevicesOn; }
  Comfort& comfort() { return *fComfort; }
  Energy& energy() { return fEnergy; }  // is it saving, and what each part does then: ask this, never the battery
  void powerChanged();                   // the platform: battery, plug or the computer's low power mode changed
  void hdrLook();                        // the screen under the window, a setting or the Energy saver changed: is HDR drawn? (hdr_app.cpp)
  void browserRoom();            // what the Browser stands in is there: call it before opening the Browser
  void showBrowserTab(int tab);  // dev::BrowserDrawer::Tab; the shown one again closes it
  void browserSounds();
  // the Browser's Files tab (core/app_places.cpp): the computer's folders, songs that fold open into their tracks
  struct Places;
  std::shared_ptr<Places> fPlaces;
  void browserFiles();
  void dropBrowserFiles();
  void placesPump();
  void placesDrag(const places::Drag& d, int phase, SkPoint win);  // 1 it moves, 2 let go, 3 given up
  void soundDrag(const std::string& path, const std::string& name, int phase, SkPoint win);  // a sample out of the Samples tab or a list
  void heardRecord(double rate, double sec);
  void hearFile(const std::string& path);  // through 421Thalamus's preview voice
  // the Browser's Stash tab (core/app_stash.cpp): clips kept out of the song
  struct StashTab;
  std::shared_ptr<StashTab> fStash;
  // signing in (core/app_account.cpp): Settings > Account and the sign in the top bar
  std::shared_ptr<account::Client> fAccount;
  void wireAccount();
  void dropAccount();
  void accountPump();
  std::function<void()> fCommunityPump;  // community/window.h: what the server answered there
  // the Browser's Splice tab (core/app_splice.cpp)
  struct SpliceTab;
  std::shared_ptr<SpliceTab> fSplice;
  void browserStash();
  void dropBrowserStash();
  ui::StashPage* stashPage() const;
  int stashClips(const std::vector<std::string>& ids, bool copy);  // clips of the song into the Stash (copy: they stay in the song); how many
  bool carryToStash(const std::vector<std::string>& ids, int phase, SkPoint win, bool copy);  // see ArrangeScreen::onCarryOut
  void stashDrag(const std::string& id, int phase, SkPoint win, bool keep);  // 1 it moves, 2 let go, 3 given up
  dev::DragMark* stashMark(bool on);
  void browserSplice();
  void dropBrowserSplice();
  void splicePump();
  splice::SplicePage* splicePage() const;
  splice::Client* spliceClient() const;
  places::FilesPage* filesPage() const;
  places::Scanner* placesScanner() const;
  bool placeSound(const std::string& path, int track, double beat);  // a clip on that track (a group, a return, a frozen track: on a new one under it)
  bool placeTracks(const std::string& song, const std::vector<std::string>& ids, int at);  // tracks of another song in front of track `at` (-1 = under the selected one)
  ui::DeviceLoad loadOf(const std::string& track, const std::string& id) const;  // the CPU of a device (id or "inst")
  ui::LoadBook& loadBook() { return fLoads; }
  void showDevices(bool on);  // the devices dock under the arrangement (Shift+D)
  void showArrangement(bool on);
  cloud::Cloud* cloudIf() { return fCloud.get(); }
  together::Together* togetherIf() { return fTogether.get(); }
  ShowPlace& showPlace() { return *fShow; }
  SetList* setListIf() { return fSet.get(); }  // null while the app closes: windows go after it
  SetList& setList() { return *fSet; }      // songs in a row for a show (core/set_list.h)
  bool openSong(const std::string& path);   // false: not a song, or it could not be read (said in a notification)
  // a new, unsaved song from a start-screen template ("" = the plain one the app opens with); shows the arrangement
  bool newSong(const std::string& templateKey, double bpm = 120);
  // song tabs: the shown one is tab(); closing never loses work
  int tab() const { return fTab; }
  int tabCount() const { return (int)fTabs.size(); }
  std::string tabName(int i) const;
  bool noSong() const { return fNoSong; }  // the last tab was closed: a plain grey window until a song is made or opened
  bool openInNewTab(std::unique_ptr<song::Song> s);
  bool openExample(std::unique_ptr<song::Song> s);  // counts as a new song nobody touched: the next one takes its place (setup/)
  bool switchTab(int i);
  // unsaved work: Ask = the question first (false: nothing is closed yet), Keep = into File > Unsaved songs without one
  enum class Close { Ask, Keep };
  bool closeTab(int i, Close how = Close::Ask);
  bool askToSave = true;  // false: a self-test, nobody is there to answer
  void moveTab(int from, int to);
  bool duplicateTab(int i);
  void openNewSong();   // the New project window (core/song_windows.cpp)
  bool newSongFrom(const tpl::NewSong& n);
  void openSongInfo();
  std::string backupFolder(const std::string& path) const;
  void copyBackup(const std::string& path);  // the saved song into Settings' second backup folder
  std::string takeCover(const std::string& path);  // the id of the picture for info.coverId ("" = said why not)
  struct Missing { std::string buf, clip, file; };  // a sound the song uses and does not have
  std::vector<Missing> missingSounds() const;
  void collectSamples();
  void findMissing();
  void huntMissing(std::vector<std::string> known, std::vector<std::string> roots, double seconds);  // looks, then asks
  void askForMissing();
  void foundSounds(const std::vector<std::string>& paths);
  bool newDefault();  // the template picked for new songs (Start screen, right-click), else the plain one
  plug::PluginHost& plugins() { return *fPlug; }  // stage 13: VST3 plug-ins
  // task ARA: the ARA plug-in (Melodyne...) that plays a track's clips; its name for a clip's track ("" = none); the clip
  // opened in it (with: put this plug-in first on the track when there is none)
  plug::AraHost* ara() { return fAra.get(); }
  bool araOn(int track, std::string* key = nullptr, std::string* name = nullptr) const;
  std::string araOnClip(const std::string& clip) const;
  void araEdit(const std::string& clip, const plug::Found* with = nullptr);
  // task NBM: the one-press benchmark B1 (sizes "light" | "normal" | "heavy" | "all")
  bench::B1Runner& bench() { return *fB1; }
  Host& host() { return fHost; }
  float lastScale() const { return fScale; }
  // stage 15: analysis and AI (assistant, Generate, stems, sample listening, Cortex models, mix checks)
  ai::AiServices* ai() const { return fAi.get(); }
  std::function<void(SkPoint)> watchPress;  // every left or right press, for the tutorial report (lessons/report.h)
  smp::SamplesFeature* samples() const { return fSamples; }
  sim::SimilarFeature* similar() const { return fSimilar; }  // similar sounds (native/app/similar)
  // stage 16: export, Save As, import audio, recording, the hand-over from the Electron app
  files::FileServices& fileServices() { return *fFiles2; }
  ctl::Controllers* controllers() { return fCtl.get(); }
  decks::Decks* decks() { return fDecks.get(); }
  picker::System* picker() { return fPicker.get(); }  // the Tool Picker at the pointer (picker/picker.h); null while the app closes
  void setDecks(std::unique_ptr<decks::DeckSystem> s);  // the macro devices; a pretend system in tests
  tbar::Bar* touchBar() { return fBar.get(); }
  void setTouchBar(std::unique_ptr<tbar::Strip> s);     // nullptr = this computer has none

  Desktops* desktops() const { return fDesktops.get(); }  // Fortuan OS: null elsewhere (core/desktops.h)
  void setDesktops(std::unique_ptr<DeskSystem> s);

  void endNow();                // the system or a script ends the app: unsaved changes into the autosave, then a clean end (no question)
  bool keepSong(song::Song& s);  // an unsaved song goes into the autosave folder; false = it could not be written
  bool keepBeside(song::Song& s);  // keepSong while the song plays: written by a thread of its own (core/keep_beside.h)
  KeepBeside& beside() { return fBeside; }
  void openAudioDevice(bool say, bool again = false);  // the output of Settings > Sound, or the DAW Fortuan sits in

 private:
  decks::Actions::App actionApp();  // what a macro key or a slot of the Tool Picker works on
  void pickerMods(uint32_t mods);
  bool hudPointer(const PointerEvent& e);  // task MWA: drag it, double-click = simple / full, right-click = its menu
  bool fHudDrag = false, fHudPlaced = false;
  bool fVizSet = false;  // the Visualizer writes its own settings
  SkPoint fHudGrab{0, 0}, fHudAt{0, 0};
  float fViewW = 0, fViewH = 0;
  double fHudFps = 0, fHudFpsT = -1;
  ai::SongBridge songBridge();
  // core/app_settings.cpp: the Settings rows reach the parts of the app they are about
  void wireSettings();
  void midiLightsPlace();  // the MIDI In / Out lights stand in the bar while a MIDI device is on
  void trashOlderCopies(const std::vector<frame::AppCopy>& old);  // and says so
  void wireUpdates();  // core/app_update.cpp: updates inside the app
  void applyRates();
  void outputTimeUp();
  double fOutDue = -1;        // when an output that did not open is tried again (steady clock, timeUp), -1 = not
  int fOutTries = 0, fOutTurn = 0;
  bool fOutByHand = false;
  // core/song_keep.cpp: unsaved work is never lost (Ilja, 14 Dec 2026)
  void wireKeep();
  double fKeepDue = -1;       // when the autosave looks again by itself (steady clock, timeUp), -1 = not asked for
  void keepLater(double s);
  void keepTimeUp();
  void noteEdits();
  void editsBack(std::vector<files::EditSafe::Back> songs, bool opens = true);  // opens: the tabs are read after this
  void songTick(bool leaving);  // autosave and the Time Machine's own snapshots; runs on edits and when the app goes back
  int backupSongs(bool& ok);     // a copy of every open song now, where the backups of its saves are; how many
  void besidePump();               // that copy is there
  std::string keptText(const song::Song& s, double asof) const;  // what stands beside such a file
  bool keepAll();               // the shown one and the ones in the other tabs
  static int nextTab() { static int n = 0; return ++n; }
  // core/song_tabs.cpp: several songs open, one tab each
  struct SongTab {
    std::unique_ptr<song::Song> song;  // waiting; empty = the one on screen, or not read from its file yet
    std::string name, path, kept;      // kept: its copy in the autosave folder (unsaved work)
    bool dirty = false, blank = false, look = false;  // blank: a new song nobody touched
    ui::ArrView view;
    ui::TrackCableRail::Bends cableBends;
    double cursor = 0;
    int track = 0;
    int uid = nextTab();               // the same tab wherever it stands (a question about it may wait)
    bool gone = false;                 // the app ends and the user did not want it saved: the next start opens its file, if it has one
    bool bySet = false;                // the set list opened it: its tab goes when the next song has taken over, unless it was changed
  };
  bool apartFromNewer(SongTab& t) const;
  std::vector<SongTab> fTabs;
  int fTab = 0;
  bool fTabBusy = false;
  // core/no_song.cpp. The arrangement keeps a song without tracks meanwhile, so every part of the app still has one
  bool fNoSong = false;
  ui::View* fEmpty = nullptr;
  void wireNoSong();
  bool showNoSong();   // false = it could not (the song stays)
  void leaveNoSong();
  void wireTabs();
  void noteTab();
  void showTabs();
  void parkTab(SongTab& t, std::unique_ptr<song::Song> s);
  void lookBack(SongTab& t, bool place = true);  // place: the playhead too
  int tabWithFile(const std::string& path, int except = -1) const;
  friend class SetList;
  friend class cloud::Cloud;
  std::unique_ptr<cloud::Cloud> fCloud;  // songs in the user's own cloud (cloud/); null in the web build and while the app closes
  void wireCloud();
  void dropCloud();
  void cloudPump();
  void cloudTouched();
  void cloudTimeUp();
  void cloudShown(bool front);
  bool cloudHolds(std::function<void()> then);  // Quit waits for a song that is going out
  // one song, several people, a folder they share (together/); null in the web build and while the app closes
  friend class together::Together;
  std::unique_ptr<together::Together> fTogether;
  void wireTogether();
  void dropTogether();
  void togetherPump();
  void togetherTouched();
  void togetherShown(bool front);
  void togetherSaved(const song::Song& s);
  void togetherSong();                 // another song is on screen
  void togetherSettled();              // Stop, an edit, a value
  void togetherPlugs();                // a scan found other plug-ins
  bool togetherHolds(std::function<void()> then);  // unsent changes: "Send changes first?"
  std::unique_ptr<SetList> fSet;
  std::unique_ptr<ShowPlace> fShow;        // after a crash or a power cut the song goes on where it was (core/show_place.h)
  // a song of the set list, on screen: read already (own), waiting in a tab, or now = the engine plays it
  void showSetSong(std::unique_ptr<song::Song> own, const song::Song* tab, const ui::ArrangeScreen::Adopted* now);
  bool openSetSong(const std::string& path, std::unique_ptr<song::Song> own, std::string& err);
  void leaveSetTab(int i);             // the tab of the song before
  bool inNewTab(const std::function<bool()>& open, bool blank = false, bool reload = false);
  bool loadTab(const SongTab& t, std::string& err);
  std::string tabFile(const SongTab& t, bool& kept) const;       // the file a tab is read from; "" = it is not there any more
  void tabRead(const SongTab& t, bool kept, song::Song& s) const;  // a read song gets the tab's name and file back
  std::vector<SongTab> lastTabs(int& cur);                        // the tabs of the last session that can still be read
  bool lastShown(std::vector<SongTab>& tabs, int cur);            // tabs[cur] is on screen: the rest of the session follows
  struct Reading;                                                  // reopenStep: the file being read on another thread
  std::shared_ptr<Reading> fReading;  // (shared: its type is known in song_keep.cpp only)
  void renameTab(int i);
  // core/live_takes.cpp: songs made of what was played in Live. Each is a tab at once; its file is written when nothing plays
  // (writing a big song takes a moment), at the latest when its tab is opened or the song it came from goes
  struct LiveTake { fm::Value root; std::string name, kept; song::Song* from = nullptr; std::shared_ptr<song::Song> own; };  // own: its song is closed, the take could not be written yet
  void songGone(std::unique_ptr<song::Song> s);  // a song that closes: kept in memory while a take still needs its sound
  std::deque<LiveTake> fLiveTakes;
  bool fWritingLiveTakes = false;
  void takesPump();        // it is there
  void writeTakeBeside();  // while it plays: the next of them goes to the disk on a thread of its own
  std::string addLiveTake(fm::Value root);
  bool writeLiveTakes(const song::Song* from = nullptr);  // null = all; false = one could not be written
  void wireLiveTakes();
  bool openCopy(const std::string& file, const std::string& name);
  void saveACopy();
  void openBackupMenu();
  void checkFile();
  void tabMenu(int i, float x, float y);
  void dropKept(const song::Song& s);           // the song was saved: its kept copy goes
  bool openKept(const std::string& file);       // a kept copy opens as the song it was (name, file, play position)
  void openUnsaved();           // the window with the unsaved songs
  bool mayQuit(bool system = false);  // keeps the song and the view; false = a question is open, or it is not possible yet
  void leave(const std::vector<int>& gone);  // the question was answered: the app ends; gone = tabs that are not saved
  // core/save_ask.cpp: the question before a song closes, and the songs that were not saved
  bool asksToSave() const;
  int tabAt(int uid) const;                  // -1 = closed meanwhile
  std::vector<int> unsavedTabs();            // uids
  void askSave(std::vector<int> uids, std::function<void(bool saved)> then);  // then: saved, or put away; not after Cancel
  void saveTabs(std::vector<int> uids, int back, std::function<void(bool saved)> then);
  void putAway(const std::vector<int>& uids, std::function<void(bool saved)> then);
  void closeOthers(int i);
  ui::View* fSaveAsk = nullptr;
  bool fLetGo = false;                       // no copy could be written, and the user said to close all the same
  struct Unsaved { std::string file, name, path, info, when; double at = 0; int days = 0; };
  std::vector<Unsaved> unsavedSongs();       // newest first, without the ones in a tab
  void stampKept(const std::string& id, bool closed = true);  // when it was closed: its 30 days begin
  void forgetKept(const std::string& file);  // it is in the Trash: the line about it goes too
  void sweepKept();                          // what is older goes to the Trash
  void noteSession();           // the open song, its kept copy and the view, for the next start
  double fFrameLimit = 0, fDrawnAt = -1, fWholeAt = -1;  // fWholeAt: the last frame that could paint, not only move the lines
  bool wholeDue(double now) const { const double f = fEnergy.frames(); return f <= 0 || now < fWholeAt || now - fWholeAt >= 1.0 / f - 0.002; }
  // Energy saver (core/energy_app.cpp)
  Energy fEnergy;
  ui::HdrGuard fHdrGuard;  // HDR goes off if frames get too slow with it
  double fPowerAskAt = -1;   // when the computer is asked again (Host::powerAsked)
  void wireEnergy();
  void energyPrefs();        // its settings, or the way the app starts
  void energyTurned();       // it may save more or less now: rates, look, sign, engine, background jobs
  void energyWarn();         // the battery is nearly empty: say so and copy the open songs
  void energyCopy();         // that copy, as soon as nothing plays
  int fCopyAt = -1;          // the battery's level at that warning while the copy waits for Stop
  ui::View* fScanClock = nullptr;
  bool scanWaits() const;    // the look for new plug-ins after the start waits for power
  void scanResume();
  void energyLater();        // the time asked for with callLater is over
  void energyAsk();          // the next look at the power supply, if one is needed
  void readPower();
  void touched() { fEnergy.touched(); fComfort->input(); cloudTouched(); togetherTouched(); }  // any key, click, move, scroll or controller
  bool fInBack = false, fKeepFailed = false, fQuitWaits = false;
  double fMoveDue = 0;      // when nowAndThen() has something to do; 0 = nothing waits
  bool fSessionLive = false;  // the last session was looked at, or a song was opened: from now on this run writes it
  double fFileSaveT = -1, fAutosaveT = -1, fSnapT = -1;
  KeepBeside fBeside, fTakeBeside;  // (the second: a live take that ended while the song goes on playing)
  // the Time Machine (core/song_versions.cpp): fSnapT = when the changes since the last version began, fSeenT = the last one
  bool keepVersion(const std::string& kind, const std::string& label);
  void versionTick();
  void versionLeave();  // the changes so far, before another song or another app comes to the front
  void songOpened(bool back = false);
  std::string versionsKey(song::Song& s);
  void wireVersions();
  void takeFileVersions(song::Song& s);  // the versions in the song's file join the Time Machine's list (once per file)
  bool versionsForFile(const song::Song& s, bool saving, fm::pf::History& h);
  void versionsOutOfFile();
  bool fTakesDue = false;                 // a song was opened, and there are recordings to bring back
  std::string giveKeepId(song::Song& s);  // its name in the autosave folder
  std::string fSaveNode;  // the version the save under way writes into the file
  double fSaveTime = 0;
  uint64_t fSaveSeq = ~0ull;
  void goBack(const frame::Snapshot& v, const std::string& data);
  void openVersion(const frame::Snapshot& v, const std::string& data);
  double fVersionDue = -1;  // when versionTick wants to look again: at a frame or a mouse move after that, no timer (an idle app draws nothing)
  double fSeenT = 0;
  uint64_t fSeenSeq = ~0ull;
  std::string fVersionsOf;  // the key the open song's last version was kept under
  bool fHadFile = false;    // the song had a file then
  std::string fListenMode = "stereo";
  bool fDim = false;  // the Mixer's Dim: speakers 15 dB down, until the app closes
  std::unique_ptr<Desktops> fDesktops;
  std::unique_ptr<visuals::Wall> fWall;
  Host& fHost;
  TextKit fText;
  ui::Window fUi;
  std::unique_ptr<ui::Reader> fReader;
  void wireReader();
  ui::Gallery fG;
  ui::View* fGalleryRoot = nullptr;
  ui::ArrangeScreen* fArr = nullptr;
  std::unique_ptr<frame::HistoryModel> fHist;  // stage 8: the song's undo history for the history window
  dev::DevicesDock* fDevices = nullptr;
  bool fStripTurns = false;  // the devices' track strip turns an automated volume or pan
  smp::SamplesFeature* fSamples = nullptr;
  sim::SimilarFeature* fSimilar = nullptr;
  ui::KeyPiano* fKeys = nullptr;
  std::string fKeyFollowed;  // the song's key the keyboard piano last took
  bool fDevicesOn = true;
  void placeMap();  // shown or hidden as the user has it, or aside while the browser needs its place
  void mapSideAndOrder(bool sideFirst);
  void applyLayout();  // Settings > Layout: the order of tracks, devices, transport and Map, headers left or right
  std::vector<std::string> fLayout;
  // the selected audio clip's own devices in the dock
  void wireClipDock();
  void themeTrack();
  void syncClipDock();
  std::shared_ptr<clipfx::ClipFx> fClipFx;
  clipfx::ClipDock* fClipDock = nullptr;
  int fClipTrack = -1;
  std::string fClipShown;
  void wireWindowTop(ui::View* root);
  void placeWindowTop();                     // for the interface size of now
  WindowTop fTop;
  float fTopH = 0, fTopZoom = 0;
  ui::View *fTopMenu = nullptr, *fTopButtons = nullptr;
  void placeSide();
  float fSideW = 0, fSideIn = 0;   // the Browser beside the song: its width, and how far the devices stand in for it
  bool fSideRight = false;
  ui::View* fSideOver = nullptr;   // where the Browser stands as glass: over the song
  ui::View* fOver = nullptr;       // the Mixer's place over the whole frame, the window's last view
  ui::View* fArrBottom = nullptr;  // task WLP: the arrangement's transport bar + Map (under the dock)
  int fDevTrack = -1;
  void feedNotes();
  dev::DevicesDock::MagnetLearned magnetLearned(const std::string& track);
  void magnetUndo(const fm::Value& before, const fm::Value& after);
  void keepMagnetLearning(const song::MagnetLearning::Key& key);
  void magnetProject(const song::Song* s, bool saved = false);
  song::MagnetLearning fMagnetLearning;
  std::string fMagnetProject, fMagnetSession;
  std::map<std::string, song::MagnetInput> fMagnetInputs;
  uint16_t fMagnetBypassGesture = 0;
  std::string fNotesOf;     // the track whose notes the engine writes down for its picture
  bool fNotesPlay = false;
  bench::B1Runner* fB1 = nullptr;
  void noteAwake();  // tells the host when playing or recording starts and ends
  bool fAwake = false;
  int fBusySaid = -1;  // 0 no, 1 plays or records, 2 Live is on; -1: the first look says how it is
  float fScale = 1;
  std::unique_ptr<frame::AppFrame> fFrame;  // after fUi: destroyed first
  std::unique_ptr<Comfort> fComfort;
  plug::Faces* fFaces = nullptr;   // the song's plug-ins as the panels show them (a view: it goes with the others)
  void plugBases();  // the plug-ins that modulators move are read, and the song keeps where their knobs stand
  std::set<std::string> fBased;
  long fFacesOf = -1;             // the song they belong to
  std::unique_ptr<plug::PluginHost> fPlug;  // after fArr's engine is made; destroyed before the views
  void plugCovered();
  // a plug-in's window: its device's picture opens and closes it; it opens by itself on its track unless it was closed there
  ui::View* plugWindowOf(const std::string& key) const;
  void openPlugWindow(const dev::DeviceState& s, bool byHand);
  void plugWindowsFollow();
  std::set<std::string> fPlugAsked, fPlugFailed;
  std::string fPlugSeen;
  std::map<std::string, SkPoint> fPlugAt;  // where a window stood when it went: it comes back there
  class ScanClock;
  plug::PicKeeper* fPics = nullptr;  // the plug-ins' pictures; a view of the window
  plug::PresetKeeper* fPresets = nullptr;  // their presets; the same
  bool fToldPlugins = false;
  class PlugClock;  // core/plug_keep.cpp: the settings of the song's plug-ins
  void wirePlugs(bool atStart);
  void tellPlugins(bool asked);  // what a look for plug-ins found; asked = also when it was nothing
  void unwirePlugs();
  void addPlugin(const plug::Found& p);  // the plug-ins window's Add
  void settlePlugs();  // what is set in the plug-ins right now is in the song
  bool fSettling = false;
  // task ARA (core/ara_keep.cpp): ARA plug-ins' edits in the song, the selection in their editors, their transport buttons
  class AraClock;
  struct AraWant { std::string key, clip, name; double until = -1; bool asking = false; };  // a clip waits for its plug-in to load
  std::unique_ptr<plug::AraHost> fAra;
  AraClock* fAraClock = nullptr;
  AraWant fAraWant;
  std::map<std::string, std::string> fAraSel;  // plug-in key -> the selected clips it was told
  bool fAraSettling = false;
  void wireAra();
  void unwireAra();
  void araTick(double now);
  void feedDock();
  void wireStrip();
  bool fNewSend = false;  // the send in the hand was closed before
  bool isMasterAt(int t) const;  // the dock counts the Master as one more track behind the song's
  void feedReports();
  void feedLevels();
  // the CPU of every device (core/load_feed.cpp)
  void wireLoads();
  void wirePlugLoads();
  void feedLoads();
  void openLoadCard(const std::string& track, const std::string& id, SkRect from);
  void switchDevice(const std::string& track, const std::string& id, bool on);
  ui::LoadBook fLoads;
  dev::LoadCard* fLoadCard = nullptr;
  size_t fLoadSight = 0;
  const song::Song* fLoadSong = nullptr;
  std::set<std::string> fPlugDown;  // plug-ins that crashed and are being loaded again
  std::vector<song::Engine::DeviceLevel> fLevels;
  // the channel panel's "=" (Song::even): what a version adds to its track is heard while it plays, in seven seconds
  struct { std::string track; int v = 0; fm::Value fx; double t0 = -1, in = 0, out = 0; int n = 0, told = 0; } fEven;
  std::map<std::string, fm::Value> fEvenDone;  // "<track>a", "<track>b": the devices as they were measured
  void evenStep(const std::string& track, double t);
  double fLevelSlot = -1;
  std::vector<song::Engine::DeviceReport> fReports;
  int fStartSound = 0;  // the start-up sound while it sounds: which preview it is, 0 = none
  void feedEqs();
  void analyserWithEq();
  std::string fEqOpen;             // the Pro EQ the analyser came with
  bool fEqPicked = false;          // it is open because its name is selected
  ui::View* fEqPress = nullptr;    // what the last press went to, looked at once
  void feedMeasures();
  std::vector<song::DeviceMeasure> fMeasures;
  std::vector<song::EqSpectrum> fEqGot;
  double fEqAsked = -1;
  void wireTraining();                      // core/app_train.cpp
  void trainHold();                         // training waits while the song plays, records or someone sings through an instrument
  const song::Song* fTrainSong = nullptr;   // the song the training was started in
  std::unique_ptr<ai::AiServices> fAi;      // after fFrame: destroyed before it
  std::unique_ptr<files::FileServices> fFiles2;  // after fFrame: destroyed before it
  std::unique_ptr<ctl::Playable> fPlayable;
  std::unique_ptr<ctl::SongModel> fCtlModel;  // the controllers' view of the open song
  std::unique_ptr<ctl::Controllers> fCtl;  // after fFrame: destroyed first (goodbye to the Push)
  std::unique_ptr<decks::Decks> fDecks;    // the macro devices; after fCtl, whose followed knobs they turn
  std::unique_ptr<picker::System> fPicker;  // as the macro devices
  std::unique_ptr<tbar::Bar> fBar;         // the touch strip above the keyboard
  bool fStartup = false;
  std::optional<std::string> fPlaceLink;  // the latest destination while the app starts
  void showPlaceLink();
  FrameStats fStats;
  std::vector<std::string> fFiles;
  rest::SoundHistory* fSoundHistory = nullptr;  // Time Machine: where did this sound begin
  rest::Foresight* fForesight = nullptr;  // Settings > Performance: look ahead
  rest::Sealer* fSealer = nullptr;      // Settings > Project: Sound seal
  rest::Standby* fStandby = nullptr;    // Settings > Plug-ins: keep a recording of plug-in tracks
  singer::Keeper* fSinger = nullptr;    // Vocal's real voice, line by line (a view of the window)
  rest::DetailRun* fDetail = nullptr;    // renders the Detail devices of the song
  rest::AutoFreeze* fFreeze = nullptr;  // Settings > Performance: freeze heavy tracks in the background (a view of the window)
  std::unique_ptr<SoundCards> fCards;  // several sound cards (core/sound_cards.cpp)
  std::unique_ptr<ShowEar> fEar;  // core/show_ear.cpp
  std::unique_ptr<SpeakerSet> fSpeakers;  // your speakers (core/speaker_set.cpp)
  std::unique_ptr<RoomFix> fRoom;     // room correction (core/room_fix.cpp)
  std::unique_ptr<HeadFix> fHead;
  std::unique_ptr<SoundPage> fSound;  // Settings > Audio (core/sound_page.cpp); last: destroyed first
  std::unique_ptr<video::Scorer> fVideo;  // music and sound to picture (video/scorer.h)
};

}  // namespace fn
