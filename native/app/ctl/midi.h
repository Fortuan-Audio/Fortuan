// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 12): MIDI in and out. One small contract the platform fills (Core MIDI on Mac, Windows
// MIDI Services or WinMM on Windows) and a virtual one for the headless tests. The backend hands every incoming message to the app
// on the UI thread (it posts from its own MIDI thread), so the controller code never takes a lock and reacts the moment
// a message arrives, without waiting for a display frame. Ports come and go (hot-plug): changed() is called, the hub
// rescans. Nothing polls.
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "song/live_event.h"

namespace fn::ctl {

// When the message being handled came in (steady clock, ns), 0 = now. The backends set it around onMessage / onSync, so a
// note is recorded where it was played even when the UI thread was busy for a moment.
inline int64_t& midiEventNs() { static int64_t t = 0; return t; }
inline int64_t midiNowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline double midiEventAge() { return midiEventNs() ? std::clamp((double)(midiNowNs() - midiEventNs()) * 1e-9, 0.0, 1.0) : 0; }  // seconds
struct MidiEventTime {  // for one message
  explicit MidiEventTime(int64_t ns) { midiEventNs() = ns; }
  ~MidiEventTime() { midiEventNs() = 0; }
};

// MIDI 2.0 (ctl/ump.h): the fine value of the message being handled, when it came with one: velocity, pressure or controller 0..1,
// the bend -1..1. The bytes beside it are always a whole MIDI 1.0 message.
struct MidiFine {
  bool on = false;
  double v = 0;
};
inline MidiFine& midiFine() { static MidiFine f; return f; }
struct MidiFineValue {  // for one message
  explicit MidiFineValue(MidiFine f) { midiFine() = f; }
  ~MidiFineValue() { midiFine() = {}; }
};
// What only MIDI 2.0 can say: one note moves by itself. Bend -1..1 (of the channel's range for notes), Pitch in semitones from the
// note, Slide 0..1, Reset: as a new note
struct MidiNoteMove {
  enum Kind { None, Bend, Pitch, Slide, Reset } kind = None;
  int ch = 0, note = 0;
  double v = 0;
};

// What the MIDI system's own thread already sounded of a message (ctl/direct.h): the app's thread records it and shows it, and does
// not sound it a second time.
struct MidiSounded : std::vector<std::pair<std::string, song::LiveEvent>> {
  bool padLit = false;  // the app's next paint must account for the direct hit light
  const song::LiveEvent* sounded(const std::string& track, const song::LiveEvent& e) const {
    for (auto& [t, x] : *this)
      if (x.kind == e.kind && x.a == e.a && x.ch == e.ch && t == track) return &x;
    return nullptr;
  }
  bool has(const std::string& track, const song::LiveEvent& e) const { return sounded(track, e) != nullptr; }
};
inline const MidiSounded*& midiSounded() { static const MidiSounded* s = nullptr; return s; }  // app's thread
struct MidiSoundedBy {  // for one message
  explicit MidiSoundedBy(const MidiSounded* s) { midiSounded() = s; }
  ~MidiSoundedBy() { midiSounded() = nullptr; }
};

class DirectNotes;  // ctl/direct.h

struct MidiPort {
  std::string id;        // stable while plugged in ("in:<uid>" / "out:<uid>")
  std::string name;      // "Ableton Push Live Port"
  std::string maker;     // "Ableton" (empty when the system does not say)
  bool input = true;
  bool isVirtual = false;  // IAC, Network Session, loopMIDI, another app's port: never turned on by itself
};

class MidiSystem {
 public:
  MidiSystem();
  explicit MidiSystem(std::shared_ptr<DirectNotes> d) : direct(std::move(d)) {}  // for one that holds another: they play through one
  virtual ~MidiSystem() = default;
  const std::shared_ptr<DirectNotes> direct;  // shared: a MIDI thread may outlive this
  void deliver(const std::string& inId, const struct MidiIn& m, int64_t at);  // for the backends, UI thread: to the callback it belongs to (ctl/ump.h)
  virtual std::string name() const = 0;  // "Core MIDI", "Windows MIDI", "virtual"
  virtual std::string error() const { return {}; }  // why MIDI could not start ("" = running)
  virtual std::vector<MidiPort> ports() = 0;
  virtual bool open(const std::string& portId) = 0;  // input: messages start arriving; output: send() works
  virtual void close(const std::string& portId) = 0;
  virtual bool send(const std::string& outId, const uint8_t* bytes, size_t n) = 0;  // one complete message (or SysEx)
  // From a MIDI input callback. Backends that need to decouple output from input hand this to a sender.
  virtual void sendPadLight(const std::string& outId, const uint8_t* bytes, size_t n) { send(outId, bytes, n); }
  virtual void flushPadLights() {}  // before the app overwrites a hit light with the surface's current state
  // The same, leaving at that moment (steady clock, ns) by the system's own clock: hand it over a little before. False: this output
  // cannot, so wait and send() it
  virtual bool sendAt(const std::string& outId, const uint8_t* bytes, size_t n, int64_t atNs) { (void)outId; (void)bytes; (void)n; (void)atNs; return false; }
  // UI thread: one complete message from an open input (SysEx whole, running status already expanded)
  std::function<void(const std::string& inId, const uint8_t* bytes, size_t n)> onMessage;
  std::function<void(const std::string& inId, const MidiNoteMove& m)> onNoteMove;  // UI thread, MIDI 2.0 only
  std::function<void()> onPortsChanged;  // UI thread: a device was plugged in or out
  // UI thread (task NGP8): MIDI clock and time code from an open input, kept away from onMessage (controllers and MIDI
  // learn never see them): F8 clock, FA start, FB continue, FC stop (one byte each), F2 song position (3), F1 time code
  // quarter frame (2) and the time code full frame SysEx (F0 7F xx 01 01 hh mm ss ff F7).
  std::function<void(const std::string& inId, const uint8_t* bytes, size_t n)> onSync;
  // UI thread: MIDI Machine Control's transport (isMmcTransport). True = taken as sync; false = it goes to onMessage, where a
  // controller's transport buttons live.
  std::function<bool(const std::string& inId, const uint8_t* bytes, size_t n)> onMmc;
};

// Machine Control Stop, Play, Deferred Play, Pause or Locate.
inline bool isMmcTransport(const uint8_t* b, size_t n) {
  if (n < 6 || b[0] != 0xF0 || b[1] != 0x7F || b[3] != 0x06) return false;
  return b[4] == 0x01 || b[4] == 0x02 || b[4] == 0x03 || b[4] == 0x09 || b[4] == 0x44;
}

// The messages that go to onSync instead of onMessage.
inline bool isSyncMessage(const uint8_t* b, size_t n) {
  if (!n) return false;
  if (b[0] == 0xF8 || b[0] == 0xFA || b[0] == 0xFB || b[0] == 0xFC || b[0] == 0xF1 || b[0] == 0xF2) return true;
  return n == 10 && b[0] == 0xF0 && b[1] == 0x7F && b[3] == 0x01 && b[4] == 0x01;
}
// send() and sendAt() may be called from another thread than the UI thread (the clock sender): the platform backends lock their
// port tables for that.

// Core MIDI / WinMM when the program was built for that platform; nullptr elsewhere (Linux: no MIDI yet).
std::unique_ptr<MidiSystem> makePlatformMidi();

// For tests (and the browser build): ports made up by the test; sent messages are kept, incoming ones injected.
class VirtualMidi : public MidiSystem {
 public:
  std::string name() const override { return "virtual"; }
  std::vector<MidiPort> ports() override { return fPorts; }
  bool open(const std::string& id) override;
  void close(const std::string& id) override;
  bool send(const std::string& outId, const uint8_t* b, size_t n) override;

  void plug(MidiPort in, MidiPort out);   // a device with one input and one output (out.id may be empty)
  void setPorts(std::vector<MidiPort> p) { fPorts = std::move(p); if (onPortsChanged) onPortsChanged(); }  // the whole list
  void unplug(const std::string& name);
  void inject(const std::string& inId, std::vector<uint8_t> msg);  // as if it came from the device (sync goes to onSync)
  void injectUmp(const std::string& inId, const std::vector<uint32_t>& words);  // the same from a MIDI 2.0 device
  bool isOpen(const std::string& id) const;
  struct Sent { std::string port; std::vector<uint8_t> b; int64_t at = 0; };  // at = when it was sent (midiNowNs)
  std::vector<Sent> sent;  // everything sent, in order (tests clear it)

 private:
  std::vector<MidiPort> fPorts;
  std::vector<std::string> fOpen;
};

}  // namespace fn::ctl
