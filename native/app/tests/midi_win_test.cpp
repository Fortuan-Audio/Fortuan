// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: MIDI on Windows (platform/win/midi_win.cpp, midi_services.h) against a pretend PC: WinMM and Windows MIDI Services are
// played by this file, so it runs on any Windows and under Wine, with no MIDI device. What it cannot show: that Microsoft's own
// service answers in the same way (the ids and the order of its methods come from its metadata, see midi_services.h).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbt.h>
#include <mmsystem.h>
#include <roapi.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

// ---- WinMM's side of the PC
namespace pretend {
struct Dev { std::wstring name; bool synth = false; };
std::vector<Dev> ins, outs;
std::vector<std::string> said;  // what WinMM was asked: "open in 0", "close out 1", "short 1 7f3c90"
std::mutex m;
void say(const std::string& s) { std::lock_guard<std::mutex> g(m); said.push_back(s); }
bool did(const std::string& s) { std::lock_guard<std::mutex> g(m); for (auto& x : said) if (x == s) return true; return false; }
DWORD build = 26200;
LONG WINAPI version(RTL_OSVERSIONINFOW* v) { v->dwBuildNumber = build; return 0; }
FARPROC proc(HMODULE, const char*) { return (FARPROC)(void*)&version; }

UINT inNum() { return (UINT)ins.size(); }
UINT outNum() { return (UINT)outs.size(); }
MMRESULT inCaps(UINT_PTR i, MIDIINCAPSW* c, UINT) { wcscpy(c->szPname, ins[i].name.c_str()); return MMSYSERR_NOERROR; }
MMRESULT outCaps(UINT_PTR i, MIDIOUTCAPSW* c, UINT) { wcscpy(c->szPname, outs[i].name.c_str()); c->wTechnology = outs[i].synth ? MOD_SWSYNTH : MOD_MIDIPORT; return MMSYSERR_NOERROR; }
MMRESULT inOpen(HMIDIIN* h, UINT i, DWORD_PTR, DWORD_PTR, DWORD) { *h = (HMIDIIN)(UINT_PTR)(i + 1); say("open in " + std::to_string(i)); return MMSYSERR_NOERROR; }
MMRESULT inDo(HMIDIIN) { return MMSYSERR_NOERROR; }
MMRESULT inHdr(HMIDIIN, MIDIHDR*, UINT) { return MMSYSERR_NOERROR; }
MMRESULT inClose(HMIDIIN h) { say("close in " + std::to_string((UINT_PTR)h - 1)); return MMSYSERR_NOERROR; }
MMRESULT outOpen(HMIDIOUT* h, UINT i, DWORD_PTR, DWORD_PTR, DWORD) { *h = (HMIDIOUT)(UINT_PTR)(i + 1); say("open out " + std::to_string(i)); return MMSYSERR_NOERROR; }
MMRESULT outClose(HMIDIOUT h) { say("close out " + std::to_string((UINT_PTR)h - 1)); return MMSYSERR_NOERROR; }
MMRESULT outShort(HMIDIOUT h, DWORD d) { char b[40]; snprintf(b, sizeof b, "short %u %06lx", (unsigned)(UINT_PTR)h - 1, (unsigned long)d); say(b); return MMSYSERR_NOERROR; }
std::vector<MIDIHDR*> pendingOut;
MMRESULT outPrepare(HMIDIOUT, MIDIHDR*, UINT) { return MMSYSERR_NOERROR; }
MMRESULT outLong(HMIDIOUT, MIDIHDR* hdr, UINT) {
  pendingOut.push_back(hdr);
  return MMSYSERR_NOERROR;
}
MMRESULT outUnprepare(HMIDIOUT, MIDIHDR* hdr, UINT) {
  for (const auto* pending : pendingOut) if (pending == hdr) return MIDIERR_STILLPLAYING;
  return MMSYSERR_NOERROR;
}
MMRESULT outReset(HMIDIOUT) {
  pendingOut.clear();
  return MMSYSERR_NOERROR;
}
HRESULT factory(HSTRING name, REFIID id, void** r);
}  // namespace pretend
#define GetProcAddress pretend::proc
#define midiInGetNumDevs pretend::inNum
#define midiOutGetNumDevs pretend::outNum
#undef midiInGetDevCapsW
#define midiInGetDevCapsW pretend::inCaps
#define midiOutGetDevCapsW pretend::outCaps
#define midiInOpen pretend::inOpen
#define midiInStart pretend::inDo
#define midiInStop pretend::inDo
#define midiInReset pretend::inDo
#define midiInClose pretend::inClose
#define midiInPrepareHeader pretend::inHdr
#define midiInUnprepareHeader pretend::inHdr
#define midiInAddBuffer pretend::inHdr
#define midiOutOpen pretend::outOpen
#define midiOutClose pretend::outClose
#define midiOutShortMsg pretend::outShort
#define midiOutPrepareHeader pretend::outPrepare
#define midiOutLongMsg pretend::outLong
#define midiOutUnprepareHeader pretend::outUnprepare
#define midiOutReset pretend::outReset
#define RoGetActivationFactory pretend::factory
#include "platform/win/midi_win.cpp"
#undef GetProcAddress

// ---- the service's side
namespace pretend {
using namespace fn::ctl::wms;
struct Sent { UINT64 at; std::vector<UINT32> w; };
struct Known { std::wstring name, endpoint; UINT number; BYTE group; INT32 flow; };
std::vector<Known> known;
std::vector<Sent> sent;
std::atomic<IReceived*> listener{nullptr};
std::atomic<bool> hold{false};  // the service is not up yet
std::atomic<int> made{0}, dropped{0}, slowMs{0}, lives{0};
INT32 mode = 0;
bool present = true, opens = true;

template <class I>
struct Obj : I {  // counted, so that the test sees what is not given back
  ULONG n = 1;
  Obj() { ++lives; }
  virtual ~Obj() { --lives; }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** r) override { *r = nullptr; return E_NOINTERFACE; }
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&n); }
  ULONG STDMETHODCALLTYPE Release() override { const ULONG k = InterlockedDecrement(&n); if (!k) delete this; return k; }
};
template <class I>
struct Insp : Obj<I> {
  HRESULT STDMETHODCALLTYPE GetIids(ULONG*, IID**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetTrustLevel(TrustLevel*) override { return E_NOTIMPL; }
};
#define NO(n) HRESULT STDMETHODCALLTYPE unused##n() override { say("a method that is not used was called"); return E_NOTIMPL; }
HSTRING str(const std::wstring& s) { HSTRING h = nullptr; WindowsCreateString(s.c_str(), (UINT32)s.size(), &h); return h; }
struct Group : Insp<IGroup> {
  BYTE g;
  explicit Group(BYTE x) : g(x) {}
  HRESULT STDMETHODCALLTYPE get_Index(BYTE* r) override { *r = g; return S_OK; }
};
struct Port : Insp<IPort> {
  Known k;
  explicit Port(Known x) : k(std::move(x)) {}
  NO(6) NO(7) NO(9) NO(11) NO(12) NO(13) NO(15)
  HRESULT STDMETHODCALLTYPE get_Name(HSTRING* r) override { *r = str(k.name); return S_OK; }
  HRESULT STDMETHODCALLTYPE get_AssociatedEndpointDeviceId(HSTRING* r) override { *r = str(k.endpoint); return S_OK; }
  HRESULT STDMETHODCALLTYPE get_Group(IGroup** r) override { *r = new Group(k.group); return S_OK; }
  HRESULT STDMETHODCALLTYPE get_Number(UINT32* r) override { *r = k.number; return S_OK; }
};
struct List : Insp<IPorts> {
  std::vector<Known> v;
  HRESULT STDMETHODCALLTYPE GetAt(UINT32 i, IPort** r) override { *r = new Port(v[i]); return S_OK; }
  HRESULT STDMETHODCALLTYPE get_Size(UINT32* r) override { *r = (UINT32)v.size(); return S_OK; }
};
struct Finder : Insp<IPortStatics> {
  NO(6) NO(7)
  HRESULT STDMETHODCALLTYPE FindAll(INT32 flow, IPorts** r) override {
    if (slowMs) Sleep((DWORD)slowMs);
    auto* l = new List;
    for (auto& k : known) if (k.flow == flow) l->v.push_back(k);
    *r = l;
    return S_OK;
  }
};
struct Source : Insp<IConnectionSource> {
  NO(6) NO(7) NO(8) NO(9) NO(10) NO(11)
  HRESULT STDMETHODCALLTYPE get_ConnectionId(GUID* r) override { *r = GUID{7, 0, 0, {}}; return S_OK; }
};
struct Raw : Obj<IRaw> {
  UINT32 STDMETHODCALLTYPE GetSupportedMaxMidiWordsPerTransmission() override { return 8; }
  BOOL STDMETHODCALLTYPE ValidateBufferHasOnlyCompleteUmps(UINT32, const UINT32*) override { return TRUE; }
  HRESULT STDMETHODCALLTYPE SendMidiMessagesRaw(UINT64 at, UINT32 n, const UINT32* w) override { std::lock_guard<std::mutex> g(m); sent.push_back({at, {w, w + n}}); return S_OK; }
  HRESULT STDMETHODCALLTYPE SetMessagesReceivedCallback(IReceived* r) override { listener = r; return S_OK; }
  HRESULT STDMETHODCALLTYPE RemoveMessagesReceivedCallback() override { listener = nullptr; return S_OK; }
};
struct Conn : Insp<IConnection> {
  NO(6) NO(7)
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** r) override {
    *r = id == kConnectionSource ? (void*)static_cast<IConnectionSource*>(new Source) : id == kRaw ? (void*)static_cast<IRaw*>(new Raw) : nullptr;
    return *r ? S_OK : E_NOINTERFACE;
  }
  HRESULT STDMETHODCALLTYPE Open(boolean* r) override { *r = opens; return S_OK; }
};
struct Session : Insp<ISession> {
  NO(6) NO(7) NO(8) NO(9) NO(11)
  HRESULT STDMETHODCALLTYPE CreateEndpointConnection(HSTRING, IConnection** r) override { ++made; *r = new Conn; return S_OK; }
  HRESULT STDMETHODCALLTYPE DisconnectEndpointConnection(GUID id) override { if (id.Data1 == 7) ++dropped; return S_OK; }
};
struct Maker : Insp<ISessionStatics> {
  HRESULT STDMETHODCALLTYPE Create(HSTRING, ISession** r) override { *r = new Session; return S_OK; }
};
struct Api : Insp<IApi> {
  HRESULT STDMETHODCALLTYPE EnsureServiceAvailable(boolean* r) override { while (hold) Sleep(1); *r = 1; return S_OK; }
  HRESULT STDMETHODCALLTYPE GetCurrentlySelectedApiMode(INT32* r) override { *r = mode; return S_OK; }
};
HRESULT factory(HSTRING, REFIID id, void** r) {
  if (!present) return REGDB_E_CLASSNOTREG;
  *r = id == kApi ? (void*)static_cast<IApi*>(new Api) : id == kPortStatics ? (void*)static_cast<IPortStatics*>(new Finder)
     : id == kSessionStatics ? (void*)static_cast<ISessionStatics*>(new Maker) : nullptr;
  return *r ? S_OK : E_NOINTERFACE;
}
}  // namespace pretend

using namespace fn::ctl;
static int gFails = 0, gChecks = 0;
static void check(bool ok, const std::string& what) { ++gChecks; if (!ok) ++gFails; std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); std::fflush(stdout); }
template <class F>
static bool until(F f, int ms = 2000) {  // the window's messages meanwhile
  for (const DWORD end = GetTickCount() + (DWORD)ms;;) {
    for (MSG q; PeekMessageW(&q, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&q);
    if (f()) return true;
    if ((int)(GetTickCount() - end) > 0) return false;
    Sleep(1);
  }
}
static void hear(std::vector<UINT32> w, UINT64 at) { if (fn::ctl::wms::IReceived* l = pretend::listener) l->MessagesReceived({}, {}, at, (UINT32)w.size(), w.data()); }

int main() {
  namespace P = pretend;
  P::ins = {{L"Keys"}, {L"Old box"}};
  P::outs = {{L"Microsoft GS Wavetable Synth", true}, {L"Keys"}, {L"Old box"}};
  P::known = {{L"Keys", L"ump-keys", 0, 2, 0}, {L"Keys", L"ump-keys", 1, 2, 1}, {L"Another name", L"ump-x", 2, 0, 1}};
  {  // Windows without the service
    P::present = false;
    auto M = makePlatformMidi();
    check(M->ports().size() == 4, "four ports, the software synth is not one");
    check(M->open("out:Keys") && P::did("open out 1") && !P::did("open out 0"), "an output opens its own device, not the software synth before it");
    const uint8_t on[3] = {0x90, 60, 100};
    check(M->send("out:Keys", on, 3) && P::did("short 1 643c90"), "without the service WinMM sends");
    check(!M->sendAt("out:Keys", on, 3, midiNowNs()), "and says that it cannot keep a time");
    const uint8_t light[] = {0xF0, 0x7D, 1, 0xF7};
    bool painted = true;
    for (int i = 0; i < 64; ++i) painted &= M->send("out:Keys", light, sizeof light);
    check(painted && P::pendingOut.size() == 64, "WinMM can still own the packets from one full pad paint");
    M->sendPadLight("out:Keys", light, sizeof light);
    M->flushPadLights();
    check(P::pendingOut.size() == 64, "the hit light yields to the outstanding paint");
    check(M->send("out:Keys", light, sizeof light) && P::pendingOut.size() == 65,
          "the next regular light reaches WinMM while it is still accepting packets");
    M->close("out:Keys");
    check(P::pendingOut.empty(), "closing WinMM releases the outstanding packets");
    P::present = true;
  }
  P::said.clear();
  {
    P::hold = true;
    auto M = makePlatformMidi();
    std::vector<std::pair<std::vector<uint8_t>, double>> got;  // and the fine value
    std::vector<std::vector<uint8_t>> clock;
    double age = -1;
    M->onMessage = [&](const std::string& id, const uint8_t* b, size_t n) { if (id == "in:Keys") got.push_back({{b, b + n}, midiFine().on ? midiFine().v : -1}); age = midiEventAge(); };
    M->onSync = [&](const std::string&, const uint8_t* b, size_t n) { clock.push_back({b, b + n}); };
    M->open("in:Keys"); M->open("out:Keys"); M->open("out:Old box");
    P::hold = false;
    check(until([] { return P::did("close in 0") && P::did("close out 1") && P::listener.load(); }), "ports opened before the service ran move over to it");
    check(P::made == 1, "input and output of a device share one connection");
    check(!P::did("close out 2") && !M->sendAt("out:Old box", (const uint8_t*)"\xF8", 1, midiNowNs()), "a port the service calls by another name stays with WinMM");
    const uint8_t on[3] = {0x91, 60, 100}, tick = 0xF8;
    check(M->send("out:Keys", on, 3) && P::sent.size() == 1 && P::sent[0].at == 0 && P::sent[0].w == std::vector<UINT32>{0x22913C64}, "a note goes out at once, on the port's group");
    LARGE_INTEGER now, f;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    check(M->sendAt("out:Keys", &tick, 1, midiNowNs() + 10000000) && P::sent.size() == 2 && P::sent[1].w == std::vector<UINT32>{0x12F80000}, "a clock message is handed over early");
    const double ms = (double)((LONGLONG)P::sent[1].at - now.QuadPart) * 1000 / (double)f.QuadPart;
    check(ms > 9.9 && ms < 12, "with its moment, 10 ms on (" + std::to_string(ms) + ")");
    std::vector<uint8_t> sx{0xF0};
    for (int i = 0; i < 40; ++i) sx.push_back((uint8_t)i);
    sx.push_back(0xF7);
    P::sent.clear();
    check(M->send("out:Keys", sx.data(), sx.size()) && P::sent.size() == 2 && P::sent[0].w.size() == 8, "a long SysEx goes in pieces the service takes");
    QueryPerformanceCounter(&now);
    std::vector<UINT32> all;
    for (auto& s : P::sent) all.insert(all.end(), s.w.begin(), s.w.end());
    hear(all, (UINT64)(now.QuadPart - f.QuadPart / 20));
    check(until([&] { return !got.empty(); }) && got[0].first == sx, "and comes in whole");
    check(age > 0.049 && age < 0.5, "with the moment it arrived, 50 ms ago (" + std::to_string(age) + " s)");
    got.clear();
    hear({0x20903C40, 0x22903C40, 0x42903E00, 0x80010000, 0x12F80000, 0xF0000000, 0, 0, 0}, 0);
    check(until([&] { return got.size() == 2 && clock.size() == 1; }) && got[0].first == std::vector<uint8_t>{0x90, 60, 64}, "messages of another group stay out, the clock goes its own way");
    check(got.size() == 2 && std::abs(got[1].second - 0x8001 / 65535.0) < 1e-9, "a MIDI 2.0 note keeps all of its velocity");
    M->close("in:Keys");
    Sleep(50);
    check(P::dropped == 0 && M->send("out:Keys", on, 3), "the output plays on when the input closes");
    P::ins.erase(P::ins.begin());
    P::outs.erase(P::outs.begin() + 1);
    bool told = false;
    M->onPortsChanged = [&] { told = true; };
    HWND sink = nullptr;  // this program's own: another copy of the test may run
    for (DWORD pid = 0; pid != GetCurrentProcessId() && (sink = FindWindowExW(HWND_MESSAGE, sink, L"FortuanMidiSink", nullptr));) GetWindowThreadProcessId(sink, &pid);
    SendMessageW(sink, WM_DEVICECHANGE, DBT_DEVICEREMOVECOMPLETE, 0);
    check(until([&] { return told && P::dropped == 1; }) && !M->send("out:Keys", on, 3), "a device that is unplugged is let go");
    P::ins = {{L"Keys"}, {L"Old box"}};
    P::outs.insert(P::outs.begin() + 1, P::Dev{L"Keys"});
    check(M->open("out:Keys") && P::made == 2 && M->sendAt("out:Keys", &tick, 1, midiNowNs()), "plugged in again it opens at the service at once");
    M->close("out:Keys");
    until([] { return P::dropped == 2; });
    P::opens = false;
    P::said.clear();
    check(M->open("out:Keys") && P::did("open out 1"), "a port the service cannot open is opened by WinMM");
    P::opens = true;
    M->close("out:Keys");
    P::slowMs = 3300;
    const DWORD t = GetTickCount();
    check(M->open("in:Keys") && P::did("open in 0") && GetTickCount() - t < 3250, "a service that hangs: WinMM, after 3 s");
    P::slowMs = 0;
    Sleep(400);
  }
  check(P::lives == 0 && !P::listener.load(), "everything of the service is given back (" + std::to_string(P::lives) + " left)");
  check(!P::did("a method that is not used was called"), "nothing else of it is called");
  for (int k = 0; k < 2; ++k) {
    P::mode = k ? 0 : 1;
    P::build = k ? 26100 : 26200;
    P::said.clear();
    const int before = P::made;
    auto M = makePlatformMidi();
    M->open("in:Keys");
    until([] { return false; }, 100);
    check(P::made == before && !P::did("close in 0"), k ? "Windows 11 24H2: WinMM only, as Microsoft asks" : "a PC set to the old MIDI: WinMM only");
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
