// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what the rows of Settings > Audio do beside the listening stage: the lists of outputs and inputs, the pair
// of outputs, the read-outs under "Running now", the test tone, the measured recording delay, "Stop all sound" and
// "Restart the audio engine". It also follows the computer when its default output changes. No own timer: the read-outs
// are asked for while the page is open, everything else when a row changes or the engine says something.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/device_profiles.h"
#include "core/sound_rank.h"
#include "core/ui/widgets.h"

namespace fn {
namespace ui { class ArrangeScreen; class Window; }
namespace frame { class AppFrame; class Prefs; struct Json; }

void addOwnSetups(ui::View* page, class SoundPage& sound);
void addUseBox(ui::View* page, class SoundPage& sound);  // core/sound_use.cpp

class SoundPage {
 public:
  SoundPage(ui::ArrangeScreen& a, frame::AppFrame& f, ui::Window& w, std::function<void(bool say)> openOutput);
  ~SoundPage();
  void changed(const std::string& id);  // a row has a new value
  void findDevices(bool say, std::function<void()> then = {});
  void panic();
  void stopHowl(const std::string& reason);
  void howlRecording(bool recording);
  void restart();
  void toneOn(bool on);
  void measure();
  void keyDelay();             // from a key to the ear, with a microphone: starts it, or stops it while it waits for keys
  void opening();              // the output is about to open: a device the sound was not on before comes in softly
  void setup(const std::string& mode, bool byArming = false, bool say = true);  // "listen" or "rec": its output and input
  // your own setups (core/sound_own.cpp): "listen", "rec" or "own:<name>"
  void useSetup(const std::string& mode) { setup(mode); }
  const std::string& setupInUse() const { return fSetup; }
  std::vector<std::string> ownSetups() const;
  void saveOwn(const std::string& name);
  void removeOwn(const std::string& name);
  void renameOwn(const std::string& from, const std::string& to);
  void normalLevel();
  void armed(bool any);        // a track that asks for the Recording setup is armed, or none is any more
  void testInput(bool on);
  // while the test tone plays: how loud it leaves and how loud the input is (1 = 0 dB). pollTest() asks the engine
  // again; testHears() is false while the input test is off (it did not open)
  void pollTest();
  double testOut() const { return fToneNow; }
  double testIn() const { return fTestNow; }
  bool testHears() const { return fTesting; }
  // the main device by rank (core/sound_rank.h)
  struct RankRow { std::string uid, name; bool on = true, here = false, now = false; };
  bool byRank() const;
  void setByRank(bool on);
  std::vector<RankRow> ranks(bool out) const;
  void rankMove(bool out, const std::string& uid, int by);
  void rankOn(bool out, const std::string& uid, bool on);
  // a new app: ranks what is here by how likely it is meant (deviceScore), switches ranking on and takes number 1. Once,
  // and only while nothing was chosen; again: also over what there is (the setup's "Default")
  void autoPick(bool again = false);
  struct Heard { std::string name, why; bool fine = true; };
  Heard heard(bool out) const;       // what plays or records now, and in a few words why it is fine or not
  // ASIO (Windows): what its box in Settings > Audio says and does
  struct Asio { bool any = false; std::string text, button; };
  Asio asio() const;
  void asioGo();                     // the driver's own window, or change to the ASIO driver of the card in use
  void watchRanks(std::function<bool()> f) { fRankWatch.push_back(std::move(f)); }  // the lists or what is connected changed; false = stop asking
  bool outputHere() const;           // the chosen output is connected
  std::function<bool()> taking;      // while it says true, a device that is still there is not swapped
  std::function<bool()> inputInUse;  // a track plays or records the input: the test leaves it open
  // the volume a player's own knob would have: the device's, or Fortuan's own level before it for a device with a fixed level
  // and for a Bluetooth one (each volume command makes such a speaker lose about 50 ms of sound, so none is sent)
  struct Volume { std::string name; double v = 1; bool own = false, bluetooth = false; };
  Volume volume() const;
  void setVolume(double v);          // 0..1
  std::function<void(const frame::Json&)> onCards;  // {"ev":"cardline"}: several sound cards (core/sound_cards.h); {"ev":"speakerline"}: your speakers (core/speaker_set.h)
  std::string outputUid() const { return outputNow(); }  // the output in use
  int outsOf(const std::string& uid) const { const Device* d = device(uid, true); return d ? d->outs : 2; }  // how many outputs a card has
  std::function<void(const frame::Json&)> onRoom;  // {"ev":"roomsweep"}, {"ev":"roomlive"}: room correction's (core/room_fix.h)
  // the listening level: one for each output, marked on the volume slider
  double listenLevel() const;        // 0..1, -1 = none saved
  void keepListenLevel(bool on);     // the volume as it is now, or none any more
  void toListenLevel();              // softly where it is Fortuan's own level
  // one choice for all of it (core/sound_use.cpp): "best", "live" or "own"; the rows it sets, set by hand, make it "own" again
  std::string useLine() const;       // what it did, in one line
  frame::Prefs& prefs() const;
  bool applying() const { return fApplying; }  // several rows change: the output opens once, after the last
  void hush(bool on);                // nothing is heard, whatever plays and whoever sets a level; then its level comes back softly
  std::function<void()> onVolume;    // it changed, here or on the device, or the output did
  // The computer's volume keys, while Fortuan is in front and plays through a Bluetooth output: they move Fortuan's own level.
  bool keysWanted() const;           // the platform should hand them over now (Host::volumeKeys)
  bool volumeKey(int dir, bool fine = false);  // +1 or -1; false = not used, the computer should have the key
  std::function<void()> onKeys;      // keysWanted() may have changed
  std::function<bool()> keysAllowed; // the computer lets Fortuan take them
  std::function<void()> askKeys;     // its own question for that permission
  bool switching() const { return fBusy; }
  double engineRate() const { return fRateSoon > 0 ? fRateSoon : fNow.open ? fNow.rate : 0; }  // what the song is made at now; 0 = not known yet
  bool quietStart() const { return fLow; }
  bool tone() const { return fTone; }
  double wantedRate() const;   // to open the output with; 0 = the rate the sound card has
  int wantedUpsample() const;  // and how many times that the card runs at: 0 = as the engine, -1 = the highest it takes
  void sayUpsampling();        // what came of it, once the output is open
  // straight to the DAC: the output for Fortuan alone, with nothing of the system's own mixer (engine/thalamus/parts/direct.inc)
  void lend(bool on);                // the card is shared for a while, whatever is chosen: a rehearsal plays on it too (core/rehearsal.h)
  int wantedDirect() const;    // 0 shared, 1 in the DAC's own whole numbers, 2 the system makes them
  void opened();               // the output has just opened: what came of it
  struct Direct { int state = 0; std::string line, why; };  // 0 nothing plays, 1 shared, 2 alone but the system converts, 3 straight
  Direct direct() const;       // read back from the device, never from what was asked for
  std::string directLine() const { return direct().line; }
  std::vector<ui::MenuItem> outputMenu();  // the outputs to choose from, and the switch
  void look() { askNow(); }    // reads it again; watchers hear when it changed
  void watch(const void* who, std::function<void()> changed);  // empty = no more
  // A source of the app's own in place of the song, for listening tests: at `rate` where the device has it. The song has to stand.
  // done: the rate it really runs at and direct(); 0 = no output. The source gets that rate's frames, not converted; only Fortuan's own level
  // is after it. source runs on the sound card's thread (never wait or allocate in it) and may be asked before done is called.
  // Call it again while holding to change the rate or the source, no giveOutput() between; only the newest call's done comes.
  // ended: the hold is over without giveOutput(): the song starts, or the device was unplugged. The output is given back already.
  void takeOutput(double rate, std::function<void(float* left, float* right, int frames)> source, std::function<void(double rate, const Direct& d)> done,
                  std::function<void()> ended = nullptr);
  double highestRate() const;  // the highest multiple, up to 8, of 44.1 or 48 kHz that the output takes; the engine's rate when there is none
  void giveOutput();           // back to the song and its rate
  // You only listen: the DAC takes the rate of the record (Roast Room, 2 Jan 2027). Call it just before the record is played; what
  // is played from then on waits until the output has opened. true: the output runs, or will run, at that rate. false: it stays as
  // it is (the song plays, a recording, Live, a rate of your own, no DAC to itself, a rate it does not have).
  // sounds: whether the record is still heard. Some seconds after its end, or when the song starts, the song's rate is back.
  bool recordRate(double rate, std::function<bool()> sounds);
  void recordOver();
  bool fLent = false;
  void movedDirect();  // settings of an earlier version, once at the start
  double atRecord() const { return fRecord; }  // the record's rate that holds the output now, 0 = none
  bool measuring() const { return fMeasuring || fKeying; }

 private:
  void startHowl();
  void howlAction(const std::string& action);
  void howlEvent(const frame::Json& event);
  void howlLog(size_t offset = 0);
  void logHowl(const std::string& line);
  std::string howlState() const;
  std::string howlCounts() const;
  double howlCount(const char* what) const;
  void howlAdd(const char* what, double by);
  void howlMark(bool missed);
  std::string fHowlPlace, fHowlKey, fHowlLast;
  std::vector<std::string> fHowlLog;
  unsigned fHowlSession = 0;
  bool fHowlOn = false, fHowlFrozen = false, fHowlStarting = false, fHowlRecording = false;
  bool fHowlUnmarked = false;  // the last warning can still be marked wrong

  struct Now { bool known = false, open = false; std::string device, wire, sent; bool standin = false; double rate = 0, songRate = 0, latency = 0; bool low = false; int buffer = 0, outs = 2, first = 1; long long drops = 0, skips = 0;
               int ups = 1; double cardRate = 0, upsMs = 0; long long over = 0; bool outside = false; std::string upsNote;
               bool alone = false, unmixed = false, flows = false; int asked = 0; std::string why, uid; };  // rate, buffer and latency are the engine's; cardRate is what the card runs at
  struct Device { std::string uid, name, transport; int outs = 0, ins = 0; bool defOut = false, defIn = false, pretend = false; double rate = 0, delayMs = 0; int bufMin = 0, bufMax = 0;
                  std::vector<double> rates; bool rateSettable = false, volumeSettable = false; double volume = -1; int owner = -1; std::string wire, playsOn; };
  struct Pair { std::string out, in; };             // of a setup: "" = the system default
  const Device* device(const std::string& uid, bool out) const;  // "" = the default one
  std::string nameOf(const std::string& uid, bool out) const;
  Pair recording() const;                           // what the Recording setup uses now, the parts nobody chose filled in
  Pair stored(const char* which) const;
  void store(const char* which, const Pair& p);
  void keepChoice();                                // the output and input chosen by hand belong to the setup in use
  std::string sameCard(const std::string& input) const;  // the output of the card an input belongs to
  void lost();
  void holdForShow();  // Live: the card in use is gone, and the sound does not move by itself
  void freed();        // the hold ends: an output was chosen, or the card is back
  void checkDirect();
  std::vector<PresentDevice> present(bool out) const;
  void mergeLists();                                // what is connected goes into the two ranked lists
  void learnPick(bool out);                         // picked by hand twice over a higher one: it moves up
  void ranksChanged();
  std::vector<std::function<bool()>> fRankWatch;
  bool fPicking = false;                            // autoPick: the card says what is used, no note for it
  void applyRanks(bool forceOut, bool forceIn);     // to the best of each list, when the best one changed
  std::string fBestOut, fBestIn;
  const Device* asioFor() const;                    // the ASIO driver of the card that plays through Windows now
  void oneAsio(bool outLeads);                      // one ASIO card at a time: the other side comes along
  std::string inputHint();     // of the input test; asks for the next level while it runs
  void cameBack();
  std::string pathText() const;  // the way of the sound in one line: rate, format, exclusive or shared, converted or not, delay
  double fTrip = 0;              // the measured way out and back in, ms
  void checkOutput();
  static std::string trouble(const Device& d, bool brief);  // why an output is not ideal for listening, "" = it is fine
  // the group "Interface and DAC": about the output in use
  const DeviceProfile* known() const;               // its profile, or null for a model that is not in the list
  bool interfaceMode() const;
  std::string whatItIs() const, tipsText() const, modeText() const, recommendedText() const, rateText() const, volumeText() const, bufferText() const, upsampleText() const;
  std::string bitCheck(std::string* why) const;     // the verdict, and what it is made of
  void recommended();
  void setDeviceVolume(double percent);
  void showVolume(double v);                        // 0..1, or -1 = fixed: the slider shows it
  void ownLevel(double v, double sec);              // Fortuan's own level; a Bluetooth output's is kept for the next time
  void useChanged(const std::string& id);
  bool fApplying = false;
  std::string fUsed = "own";        // audio.use as it is now
  double keptLevel(const std::string& uid) const;   // 1 = none kept
  void keepLevel(const std::string& uid, double v);
  void offerKeys();                                 // the keys moved the speaker, because the permission is missing
  void rateChanged();
  void dropped(const frame::Json& j);               // the engine was late: which track cost the most
  bool heardBefore(const std::string& uid);         // and from now on it is known
  std::string outputNow() const;
  void keepFormat(const std::string& which);  // sample rate and buffer, with a setup
  void useFormat(const std::string& which);
  void event(const std::string& line);
  void askNow(std::function<void()> then = {});
  void sendTone();
  void setLive();
  void command(const char* id, const char* title, const char* keywords, std::function<void()> run);
  std::string measureHint() const;
  ui::ArrangeScreen& fArr;
  frame::AppFrame& fFrame;
  ui::Window& fUi;
  std::function<void(bool)> fOpen;
  std::vector<std::string> fLive;  // the ids of settingLive() that point here
  bool fArmed = false, fTesting = false;
  double fTestT = 0, fTestPeak = 0, fTestNow = 0, fToneNow = 0;
  std::string fTested;             // what the input test found
  Now fNow;
  bool fTone = false, fMeasuring = false, fAsking = false, fHeard = false;
  struct LastLook;
  LastLook* fLook = nullptr;  // a hidden view of the window's root
  double fExtra = 0, fAskT = -1, fFollowT = -10;
  std::string fMeasured, fTrouble;
  bool fKeying = false;            // it waits for keys
  int fKeys = 0;                   // how many it heard
  std::string fKeySaid;            // what came of it
  std::vector<Device> fDevices;
  mutable std::string fKnownFor = "?";
  mutable DeviceProfile fKnown;
  mutable bool fIsKnown = false;
  double fRecord = 0, fRecordQuiet = 0, fRateSoon = 0, fRecordFrom = 0;  // recordRate(): since when it is silent; when what waits may begin; the song's rate until the output says it
  std::function<bool()> fRecordSounds;
  struct RecordWatch;
  RecordWatch* fRecordWatch = nullptr;  // a hidden view of the window's root
  void rateBack();
  double fPullRate = 0;    // takeOutput(): the rate asked for, > 0 while it lasts and the device has it
  double wantedRateOwn() const;  // without takeOutput()
  double fPullBack = 0;    // what the engine ran at before the first one, and on which output
  std::string fPullUid;
  int fPull = 0;           // the newest takeOutput() call, counted
  bool fHeld = false;
  std::function<void()> fPullEnded;
  void endPull();
  std::string fDirectSaid, fDirectNote;
  std::vector<std::pair<const void*, std::function<void()>>> fWatch;
  bool fUpPaused = false;  // another program changed the card's rate: no upsampling until the user chooses again
  bool fShowing = false, fLoose = false;  // the slider is being set from the device; the chosen rate is not asked for (keepRate off)
  double fLookT = 0, fKeepT = -100;
  std::string fDropWho;              // the heaviest track at the last dropout, and its share
  double fDropT = -100, fDropNoteT = -100;
  int fDrops = 0;
  bool fBusy = false, fLow = false;  // a setup is being switched to; Fortuan's own level is below normal
  bool fQuiet = false;               // because the device is new here
  bool fKeysOffered = false;         // the note about the volume keys came since the start
  double fHandT = -100;              // the device's own volume was moved in Settings
  bool fHush = false;
  double fLevel = 1;                 // that level
  std::string fOn, fGone, fGoneName, fSetup = "listen";  // the uid the sound is on; the one that was unplugged
  std::string fVanished, fStaged;  // the card in use that the last look did not find; the one the sound waits for in Live
};

}  // namespace fn
