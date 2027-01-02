// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// "Fortuan Test Trouble", an effect that misbehaves on request (ninja al-bad-test): its parameter Trouble says how. For the checks
// of plug-ins kept apart (testapp/apartcheck, fortuan_native_play_test --plugins-apart). Never shipped.
//   1 crashes in the audio thread   2 hangs there   3 sends numbers that are none   4 sends far too much   5 crashes on the main thread
//   (its parameter Slow: so many ms too long, every 32nd block; Chatter: it calls the app without a break)
//   6 hangs on the main thread   7 ends the whole program   Its settings can be broken too: "crash" as its state crashes it while it loads.
//   Before it plays, FORTUAN_TROUBLE_AT says where and how, for a program started after it is set: scan-crash, scan-hang, scan-no,
//   make-crash, init-crash, init-no, on-crash, on-no (switched on), start-no, block-no (it says a block failed), and "odd": parameters
//   and values that make no sense, more events than anybody asked for, and a delay of hours.
#include "../../third_party/clap/clap/clap.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

#ifdef __APPLE__
void* badView(int w, int h);              // badtest_mac.mm
void badViewIn(void* view, void* parent);
void badViewEnd(void* view);
#endif

namespace {
const char* const kFx[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_STEREO, nullptr};
const clap_plugin_descriptor_t kDesc = {CLAP_VERSION_INIT, "com.fortuan.test.trouble", "Fortuan Test Trouble", "Fortuan Trouble", "", "", "", "1.0", "", kFx};
struct P {
    clap_plugin_t plug{}; const clap_host_t* host = nullptr;
    std::atomic<double> trouble{0}, level{1}, slow{0}, chatter{0}; int nth = 0;
    int w = 320, h = 200;
#ifdef __APPLE__
    void* view = nullptr;
#elif defined(_WIN32)
    HWND win = nullptr;
#endif
};
P* me(const clap_plugin_t* p) { return (P*)p->plugin_data; }
[[maybe_unused]] void crash() { volatile int* none = nullptr; *none = 1; std::abort(); }
[[maybe_unused]] void hang() { for (;;) std::this_thread::sleep_for(std::chrono::seconds(1)); }
bool at(const char* where) { const char* e = std::getenv("FORTUAN_TROUBLE_AT"); return e && !std::strcmp(e, where); }
const clap_plugin_latency_t late = {[](const clap_plugin_t*) -> uint32_t { return 0xfffffff0u; }};
void onMain(int t) { if (t == 5) crash(); if (t == 6) hang(); if (t == 7) std::_Exit(0); }

void event(P* p, const clap_event_header_t* h) {
    if (h->space_id != CLAP_CORE_EVENT_SPACE_ID || h->type != CLAP_EVENT_PARAM_VALUE) return;
    auto* v = (const clap_event_param_value_t*)h; (v->param_id == 1 ? p->trouble : v->param_id == 3 ? p->slow : v->param_id == 4 ? p->chatter : p->level) = v->value;
    if ((v->param_id == 1 && v->value > 4.5) || v->param_id == 4) p->host->request_callback(p->host);
}
const clap_plugin_audio_ports_t ports = {
    [](const clap_plugin_t*, bool) -> uint32_t { return 1; },
    [](const clap_plugin_t*, uint32_t, bool, clap_audio_port_info_t* i) { *i = {}; std::snprintf(i->name, sizeof i->name, "Main"); i->channel_count = 2; i->flags = CLAP_AUDIO_PORT_IS_MAIN; i->port_type = CLAP_PORT_STEREO; i->in_place_pair = CLAP_INVALID_ID; return true; }};
const clap_plugin_params_t params = {
    [](const clap_plugin_t*) -> uint32_t { return at("odd") ? 7 : 4; },
    [](const clap_plugin_t*, uint32_t k, clap_param_info_t* i) {
        *i = {}; i->id = k + 1;
        if (k > 3) {   // no number at all; upside down; without end, and a name without one
            const double none = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
            i->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_MODULATABLE; std::memset(i->name, k == 6 ? 'x' : 0, sizeof i->name);
            i->min_value = k == 4 ? none : k == 5 ? 5 : -inf; i->max_value = k == 4 ? none : k == 5 ? -5 : inf; i->default_value = k == 5 ? 2 : none; return true;
        } i->flags = CLAP_PARAM_IS_AUTOMATABLE | (k ? 0 : CLAP_PARAM_IS_STEPPED);
        std::snprintf(i->name, sizeof i->name, k == 3 ? "Chatter" : k == 2 ? "Slow" : k ? "Level" : "Trouble"); i->min_value = 0; i->max_value = k == 2 ? 100 : k ? 1 : 7; i->default_value = k == 1; return true; },
    [](const clap_plugin_t* p, clap_id id, double* v) { *v = id > 4 ? std::numeric_limits<double>::quiet_NaN() : id == 1 ? me(p)->trouble.load() : id == 3 ? me(p)->slow.load() : id == 4 ? me(p)->chatter.load() : me(p)->level.load(); return true; },
    [](const clap_plugin_t*, clap_id, double v, char* b, uint32_t n) { std::snprintf(b, n, "%.2f", v); return true; },
    [](const clap_plugin_t*, clap_id, const char*, double*) { return false; },
    [](const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t*) { for (uint32_t i = 0; i < in->size(in); i++) event(me(p), in->get(in, i)); }};
const clap_plugin_state_t state = {   // the level alone: one that made trouble comes back well
    [](const clap_plugin_t* p, const clap_ostream_t* s) {
        if (me(p)->trouble == 3) return s->write(s, "nope", 4) == 4;   // saves settings it will refuse to load
        const double v = me(p)->level;
        return s->write(s, &v, sizeof v) == (int64_t)sizeof v;
    },
    [](const clap_plugin_t* p, const clap_istream_t* s) { char b[8] = {}; const int64_t n = s->read(s, b, sizeof b); if (n >= 5 && !std::memcmp(b, "crash", 5)) crash(); if (n != 8) return false; double v; std::memcpy(&v, b, 8); me(p)->level = v; return true; }};
#if defined(__APPLE__) || defined(_WIN32)
const clap_plugin_gui_t gui = {   // a plain window that changes its size when asked
    [](const clap_plugin_t*, const char* api, bool floating) {
#ifdef __APPLE__
        return !floating && !std::strcmp(api, CLAP_WINDOW_API_COCOA);
#else
        return !floating && !std::strcmp(api, CLAP_WINDOW_API_WIN32);
#endif
    },
    [](const clap_plugin_t*, const char**, bool*) { return false; },
    [](const clap_plugin_t* p, const char*, bool) {
#ifdef __APPLE__
        me(p)->view = badView(me(p)->w, me(p)->h);
#endif
        (void)p; return true; },
    [](const clap_plugin_t* p) {
#ifdef __APPLE__
        badViewEnd(me(p)->view); me(p)->view = nullptr;
#else
        if (me(p)->win) DestroyWindow(me(p)->win); me(p)->win = nullptr;
#endif
    },
    [](const clap_plugin_t*, double) { return true; },
    [](const clap_plugin_t* p, uint32_t* w, uint32_t* h) { *w = (uint32_t)me(p)->w; *h = (uint32_t)me(p)->h; return true; },
    [](const clap_plugin_t*) { return true; },
    [](const clap_plugin_t*, clap_gui_resize_hints_t* h) { *h = {true, true, false, 0, 0}; return true; },
    [](const clap_plugin_t*, uint32_t*, uint32_t*) { return true; },
    [](const clap_plugin_t* p, uint32_t w, uint32_t h) {
        me(p)->w = (int)w; me(p)->h = (int)h;
#ifdef _WIN32
        if (me(p)->win) SetWindowPos(me(p)->win, nullptr, 0, 0, (int)w, (int)h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
#endif
        return true; },
    [](const clap_plugin_t* p, const clap_window_t* w) {
#ifdef __APPLE__
        badViewIn(me(p)->view, (void*)w->cocoa);
#else
        me(p)->win = CreateWindowExW(0, L"STATIC", L"Trouble", WS_CHILD | WS_VISIBLE, 0, 0, me(p)->w, me(p)->h, (HWND)w->win32, nullptr, GetModuleHandleW(nullptr), nullptr);
#endif
        return true; },
    [](const clap_plugin_t*, const clap_window_t*) { return false; },
    [](const clap_plugin_t*, const char*) {},
    [](const clap_plugin_t*) { return true; },
    [](const clap_plugin_t*) { return true; }};
#endif

const clap_plugin_t* make(const clap_host_t* host) {
    if (at("make-crash")) crash();
    P* p = new P; p->host = host;
    clap_plugin_t& c = p->plug;
    c.desc = &kDesc; c.plugin_data = p;
    c.init = [](const clap_plugin_t*) { if (at("init-crash")) crash(); return !at("init-no"); };
    c.destroy = [](const clap_plugin_t* p) { delete me(p); };
    c.activate = [](const clap_plugin_t*, double, uint32_t, uint32_t) { if (at("on-crash")) crash(); return !at("on-no"); };
    c.deactivate = [](const clap_plugin_t*) {};
    c.start_processing = [](const clap_plugin_t*) { return !at("start-no"); };
    c.stop_processing = [](const clap_plugin_t*) {};
    c.reset = [](const clap_plugin_t*) {};
    c.process = [](const clap_plugin_t* q, const clap_process_t* x) -> clap_process_status {
        P* p = me(q);
        static const bool no = at("block-no"), odd = at("odd");
        if (no) return CLAP_PROCESS_ERROR;
        if (odd) for (int i = 0; i < 3000; i++) {
            clap_event_param_value_t e{}; e.header = {sizeof e, i % 7 ? 0u : 0xffffffffu, CLAP_CORE_EVENT_SPACE_ID, (uint16_t)(i % 11), 0}; e.param_id = (clap_id)(i * 7919); e.value = std::numeric_limits<double>::quiet_NaN(); e.note_id = i;
            x->out_events->try_push(x->out_events, &e.header);
        }
        for (uint32_t i = 0; i < x->in_events->size(x->in_events); i++) event(p, x->in_events->get(x->in_events, i));
        const int t = (int)std::lround(p->trouble);
        if (t == 1) crash();
        if (t == 2) hang();
        if (const double s = p->slow; s > 0 && ++p->nth % 32 == 0) std::this_thread::sleep_for(std::chrono::microseconds((int64_t)(s * 1000)));
        const float g = (float)p->level.load();
        for (uint32_t i = 0; i < x->frames_count; i++) for (int c = 0; c < 2; c++)
            x->audio_outputs[0].data32[c][i] = t == 3 ? std::numeric_limits<float>::quiet_NaN() : t == 4 ? 1e12f : x->audio_inputs[0].data32[c][i] * g;
        return CLAP_PROCESS_CONTINUE; };
    c.get_extension = [](const clap_plugin_t*, const char* id) -> const void* {
        if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &ports;
        if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &params;
        if (!std::strcmp(id, CLAP_EXT_STATE)) return &state;
        if (at("odd") && !std::strcmp(id, CLAP_EXT_LATENCY)) return &late;
#if defined(__APPLE__) || defined(_WIN32)
        if (!std::strcmp(id, CLAP_EXT_GUI)) return &gui;
#endif
        return nullptr; };
    c.on_main_thread = [](const clap_plugin_t* p) {
        onMain((int)std::lround(me(p)->trouble));
        if (me(p)->chatter > .5) if (const auto* h = (const clap_host_params_t*)me(p)->host->get_extension(me(p)->host, CLAP_EXT_PARAMS)) { h->rescan(me(p)->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_INFO); me(p)->host->request_callback(me(p)->host); }
    };
    return &c;
}
const clap_plugin_factory_t factory = {
    [](const clap_plugin_factory_t*) -> uint32_t { return 1; },
    [](const clap_plugin_factory_t*, uint32_t i) -> const clap_plugin_descriptor_t* { return i ? nullptr : &kDesc; },
    [](const clap_plugin_factory_t*, const clap_host_t* h, const char* id) -> const clap_plugin_t* { return std::strcmp(id, kDesc.id) ? nullptr : make(h); }};
}  // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION_INIT, [](const char*) { if (at("scan-crash")) crash(); if (at("scan-hang")) hang(); return !at("scan-no"); }, [] {},
    [](const char* id) -> const void* { return std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? nullptr : &factory; }};
