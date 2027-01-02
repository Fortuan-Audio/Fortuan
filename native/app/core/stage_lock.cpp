// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The stage lock in the whole app (song/stage_lock.h; docs/native-ui/stage-safety.md). Most presses meet it where the sound would
// stop: ArrangeScreen::togglePlay and stopPress, AppCore's tabs and mayQuit, FileServices' exports, SoundPage. Here: when it is on,
// the commands that reach no such place, and the settings that open the sound card anew.
#include <set>

#include "core/app_core.h"
#include "frame/frame.h"

namespace fn {

void AppCore::wireStageLock() {
  frame::Prefs& p = fFrame->prefs;
  fArr->lock = &fLock;
  fLock.on = [this, &p] { return p.flag("live.lock") && !fNoSong && fArr->livePlay().on() && fArr->playing(); };
  fLock.say = [this](const std::string& text) { fUi.notify(text, 2); };
  fFrame->cmds.held = [this](const std::string& id) {
    if (!fLock.active()) return false;
    if (id == "live.on") return !fLock.again("leave Live");
    static const std::set<std::string> stop = {"transport.continue", "transport.pause", "transport.playPause", "transport.stopHome"};
    if (stop.count(id)) return !fLock.again("stop");
    // these write something to a file first, and the engine has one song at a time for that
    static const std::set<std::string> ends = {"rec.discard", "edit.bounce", "ref.loopLoud"};
    const bool render = id.rfind("inst.", 0) == 0 && id.size() > 7 && id.compare(id.size() - 7, 7, ".render") == 0;
    return (render || ends.count(id)) && fLock.holds();
  };
  // only what a press or a command asks for: an unplugged card, the ranks and a driver that came back work as ever
  p.holds = [this](const std::string& id) {
    static const std::set<std::string> opens = {
        "audio.output", "audio.outPair", "audio.input", "audio.sampleRate", "audio.buffer", "audio.direct", "audio.directHow", "audio.use", "audio.upsample",
        "audio.upsampleFilter", "audio.setup", "audio.profile", "audio.deviceMode", "audio.keepRate", "audio.threads", "plugins.apart"};
    return (fHand || fFrame->cmds.running > 0) && opens.count(id) && fLock.holds();
  };
}

}  // namespace fn
