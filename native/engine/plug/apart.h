// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Plug-ins beside the app (docs/native-ui/plugins.md, "Kept apart"): the plug-ins run in processes of their
// own, "rooms", this same program started with "--al-plug-host". One that crashes or hangs takes only its room with it. Who shares
// one (Ilja's pick, "Smart mix"): the proven, light ones all together, which costs least; a new, a heavy and a once crashed one each
// has its own, and where there are many new ones the rest go by maker.
//  - The app holds a stand-in, an ordinary PluginInstance: calls go over a socket, the sound through shared memory, one round trip
//    a block. On Linux the window is drawn into the app's (an X11 window works across processes). On the Mac and Windows it is a
//    panel of the process's own, laid over the app's window at the same place as before: win...() below.
//  - A process that ended: the stand-ins are dead() and silent, and say so ({"ev":"plug","k":"crash"}). vst3Revive() loads them
//    again in place, with the settings they were last read with, while the song plays. One that ends again soon waits for a hand.
//  - ARA plug-ins (Melodyne) too: all of one kind in one room, since they share a document (ara_link.h, apart_ara.inc).
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "plug_frame.h"

namespace al {
class PluginInstance;
struct PluginInfo;

bool apartOn();              // AL_PLUG_APART=1, or apartSet(true)
void apartSet(bool on);      // for plug-ins loaded from now on
// "path|uid" of the ones that crashed or are heavy: each has a room of its own; proven: they share one. From the first call on the
// rooms are mixed as said above, before it they go by maker. Only for plug-ins loaded from now on: nothing moves while it plays
void apartRooms(std::set<std::string> alone, std::set<std::string> proven);
void apartByMaker();         // as before any call (tests)
// ---- the helper computer (docs/native-ui/helper.md). Main computer: which plug-ins (path|uid) run there, for those loaded from now on
// again: another number = those that came back here because the helper was gone are asked to go there once more
struct HelperUse { std::string host, key; int port = 4213; std::set<std::string> files; int again = 0; };
void helperUse(const HelperUse& u);
bool apartHelped(const PluginInfo& info);
int apartAgain();
// what the helper says about itself (its helperServe's `about`), for whoever knows the code. same: both can work together (the same
// Fortuan). Waits up to a few seconds: for a worker thread. "" = err says why
std::string helperAbout(const std::string& host, const std::string& key, int port, bool& same, std::string& err);
std::vector<std::string> helperFind(int port);   // "name\taddress" of every computer that helps now (waits 0.4 s)
std::string helperNewKey();
// The helper: lets a computer that knows the code run plug-ins here. here: uid\npath -> path of this computer's own plug-ins,
// the only ones that are ever loaded
bool helperServe(int port, const std::string& key, std::map<std::string, std::string> here, std::string& err, std::string about = "");
void helperHold(bool on);    // tests: nothing leaves the helper any more, as with a pulled cable
void helperStop();
// The Mac: the sound card's workgroup goes to the processes, so that their sound threads are planned together with it. Often, off the
// audio thread: only looks while nothing changed. Returns how many threads are in it (0 elsewhere)
int apartGroup(uint32_t device);
// How long the block being made may wait for a plug-in (steady clock, ns; 0 = nobody says, up to 25 ms). A plug-in that needs longer is
// left out of that block, and its answer is dropped. Here: this thread's own block, the one the sound card waits for ...
int64_t& apartDue();
// ... and the tracks that are rendered ahead, on whichever threads
void apartDueAhead(int64_t ns);
// What has run since the last call, [{"file":"path|uid","s":seconds,"load":share of a block's time}], "" = nothing
std::string apartRan();
// maker: whoever has the same one shares a process where the rooms go by maker; "" = the file's own
// where: 1 on the helper computer, 0 here, -1 as helperUse's files say. ara: it will be bound to the song's ARA document
std::unique_ptr<PluginInstance> apartCreate(const PluginInfo& info, const std::string& maker, std::string& err, bool ara = false, int where = -1);
bool apartChild(int argc, char** argv, int& code);   // first thing in main()
std::string apartJson();     // [{"maker":..,"pid":..,"plugins":..}]: the processes that run now
std::vector<unsigned long> apartPids();   // of those processes: the app counts as in front while one of them is

// The plug-ins' windows, wherever they are: plug_ui.h's calls of the same name, for a plug-in in the app and for one apart
bool winOpen(const std::string& key, const std::string& title, std::shared_ptr<PluginInstance> p, std::function<void()> onClosed,
             int& width, int& height, std::string& err, bool inApp);
bool winClose(const std::string& key);
void winCloseAll();
std::vector<std::string> winOpenKeys();
int winBehind(bool behind);
int winApp(bool shown);
bool winFrame(const std::string& key, const PlugFrame& f, int& width, int& height, std::string& err);
bool winResize(const std::string& key, int& width, int& height, std::string& err);
bool winCanResize(const std::string& key);
bool winHasRoom(const std::string& key);
bool winZoom(const std::string& key, double zoom, int& width, int& height, std::string& err);
double winZoomOf(const std::string& key);
bool winSnap(const std::string& key, const std::string& file, std::string& err, const std::function<void(const std::function<void()>&)>& onMain);
void winSizeSink(std::function<void(const std::string& key, int width, int height)> sink);
void winSheet(bool up);      // the Mac: a dialog hangs on the app's window; windows of other processes would lie over it
// in such a process: what plug_ui.h's plugUiHand and plugUiDrag would say goes to the app. False in the app
bool apartSaysHand(const std::string& key);
bool apartSaysDrag(const std::string& key, double dx, double dy, bool end);
}  // namespace al
