// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "core/ui/menu_icons.h"

#include "core/ui/relief.h"
#include "core/ui/sharp.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <vector>
#include <unordered_map>

#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathMeasure.h"
#include "include/utils/SkParsePath.h"

namespace fn::ui {
namespace {

struct Pic { const char* name; Family family; const char* d; };

// 16 x 16, round caps, 1.4 wide. "h.01" = a dot.
const Pic kPics[] = {
    {"scissors", Family::Plain, "M2.6 4.3a1.7 1.7 0 1 0 3.4 0a1.7 1.7 0 1 0 -3.4 0M2.6 11.7a1.7 1.7 0 1 0 3.4 0a1.7 1.7 0 1 0 -3.4 0M5.7 5.3L13.5 11.8M5.7 10.7L13.5 4.2"},
    {"copy", Family::Plain, "M5.5 5.5H13V13H5.5ZM3 10.5V3H10.5"},
    {"paste", Family::Add, "M4 3.5H12V13.5H4ZM6.2 3.5V2.3H9.8V3.5M6.2 7.2H9.8M6.2 10H9.8"},
    {"bin", Family::Danger, "M3 4.5H13M6.2 4.5V3H9.8V4.5M4.2 4.5L4.8 13.5H11.2L11.8 4.5M6.8 7V11M9.2 7V11"},
    {"minus", Family::Danger, "M2.5 8a5.5 5.5 0 1 0 11 0a5.5 5.5 0 1 0 -11 0M5.5 8H10.5"},
    {"cross", Family::Danger, "M4.2 4.2L11.8 11.8M11.8 4.2L4.2 11.8"},
    {"plus", Family::Add, "M8 3V13M3 8H13"},
    {"twin", Family::Add, "M5.5 5.5H13V13H5.5ZM3 10.5V3H10.5M9.25 7.5V11M7.5 9.25H11"},
    {"pencil", Family::Plain, "M3 13L3.6 10.4L10.8 3.2L12.8 5.2L5.6 12.4ZM9.6 4.4L11.6 6.4"},
    {"drop", Family::View, "M8 2.5C8 2.5 4 6.8 4 9.6a4 4 0 0 0 8 0C12 6.8 8 2.5 8 2.5Z"},
    {"dry", Family::View, "M8 2.5C8 2.5 4 6.8 4 9.6a4 4 0 0 0 8 0C12 6.8 8 2.5 8 2.5ZM3 3L13 13"},
    {"equals", Family::View, "M3.5 6H12.5M3.5 10H12.5"},
    {"back", Family::Plain, "M2.5 5.5H10a3.5 3.5 0 0 1 0 7H6M5.5 2.5L2.5 5.5L5.5 8.5"},
    {"eye", Family::View, "M1.8 8C3.4 5.2 5.5 4 8 4s4.6 1.2 6.2 4c-1.6 2.8 -3.7 4 -6.2 4s-4.6 -1.2 -6.2 -4ZM6.2 8a1.8 1.8 0 1 0 3.6 0a1.8 1.8 0 1 0 -3.6 0"},
    {"eyeoff", Family::View, "M1.8 8C3.4 5.2 5.5 4 8 4s4.6 1.2 6.2 4c-1.6 2.8 -3.7 4 -6.2 4s-4.6 -1.2 -6.2 -4ZM3.2 13L12.8 3"},
    {"move", Family::Plain, "M8 2.5V13.5M2.5 8H13.5M6.3 4.2L8 2.5L9.7 4.2M6.3 11.8L8 13.5L9.7 11.8M4.2 6.3L2.5 8L4.2 9.7M11.8 6.3L13.5 8L11.8 9.7"},
    {"split", Family::Time, "M2.5 5H13.5V11H2.5ZM8 2.5V13.5"},
    {"folder", Family::File, "M2.5 12.5V4H6.5L8 5.8H13.5V12.5Z"},
    {"save", Family::File, "M8 2.5V9.5M5 6.8L8 9.7L11 6.8M3 9V13.5H13V9"},
    {"export", Family::File, "M8 9.5V2.5M5 5.2L8 2.3L11 5.2M3 9V13.5H13V9"},
    {"note", Family::Sound, "M6 12V4L12.5 2.8V10.8M6 12a1.7 1.4 0 1 1 -3.4 0a1.7 1.4 0 1 1 3.4 0M12.5 10.8a1.7 1.4 0 1 1 -3.4 0a1.7 1.4 0 1 1 3.4 0"},
    {"keys", Family::Sound, "M2.5 3H13.5V13H2.5ZM6.2 3V9M9.8 3V9M5.2 3V8.5H7.2V3M8.8 3V8.5H10.8V3"},
    {"warp", Family::Time, "M2 10.5C4 5 6 5 8 8.5s4 3.5 6 -2M5 2.5V5M11 2.5V5"},
    {"groove", Family::Time, "M2.8 13V3.5M6.8 13V8M9.6 13V5.5M13.4 13V9"},
    {"stop", Family::Sound, "M4.5 4.5H11.5V11.5H4.5Z"},
    {"play", Family::Sound, "M5 3.5L12.5 8L5 12.5Z"},
    {"record", Family::Danger, "M4 8a4 4 0 1 0 8 0a4 4 0 1 0 -8 0M7 8a1 1 0 1 0 2 0a1 1 0 1 0 -2 0"},
    {"swap", Family::Plain, "M3 6H13M5.5 3.5L3 6L5.5 8.5M13 10.5H3M10.5 8L13 10.5L10.5 13"},
    {"grid", Family::Time, "M2.5 2.5H13.5V13.5H2.5ZM2.5 8H13.5M8 2.5V13.5"},
    {"loop", Family::Time, "M3 7V6a2 2 0 0 1 2 -2H12M10 2L12 4L10 6M13 9V10a2 2 0 0 1 -2 2H4M6 14L4 12L6 10"},
    {"curve", Family::Sound, "M2.5 12C6.5 12 6.5 4 13.5 4M2.5 12h.01M13.5 4h.01"},
    {"bars", Family::Sound, "M3.5 13V9M6.5 13V5M9.5 13V7.5M12.5 13V3"},
    {"select", Family::View, "M2.5 5V2.5H5M11 2.5H13.5V5M13.5 11V13.5H11M5 13.5H2.5V11"},
    {"mute", Family::Sound, "M2.5 6V10H5L8.5 13V3L5 6ZM10.8 6.2L14 9.8M14 6.2L10.8 9.8"},
    {"speaker", Family::Sound, "M2.5 6V10H5L8.5 13V3L5 6ZM11 5.8a3 3 0 0 1 0 4.4M12.8 4a5.6 5.6 0 0 1 0 8"},
    {"phones", Family::Sound, "M3 10V8a5 5 0 0 1 10 0V10M3 9.5H5V12.5H3ZM11 9.5H13V12.5H11Z"},
    {"level", Family::Sound, "M2.5 3H13.5M2.5 13H13.5M8 5V11M6 6.8L8 5L10 6.8M6 9.2L8 11L10 9.2"},
    {"crop", Family::Time, "M4.5 2V11.5H14M2 4.5H11.5V14"},
    {"frost", Family::Plain, "M8 2V14M2.8 5L13.2 11M13.2 5L2.8 11"},
    {"box", Family::File, "M2.5 3.5H13.5V6H2.5ZM3.5 6V13H12.5V6M6.5 8.5H9.5"},
    {"clock", Family::Time, "M2.5 8a5.5 5.5 0 1 0 11 0a5.5 5.5 0 1 0 -11 0M8 5V8L10 9.5"},
    {"updown", Family::Sound, "M5 13V3M2.8 5.2L5 3L7.2 5.2M11 3V13M8.8 10.8L11 13L13.2 10.8"},
    {"into", Family::Sound, "M2.5 8H10M7.5 5.5L10 8L7.5 10.5M13 3.5V12.5"},
    {"sliders", Family::Plain, "M2.5 4.5H9M13 4.5H13.5M2.5 11.5H3M7 11.5H13.5M9 4.5a2 2 0 1 0 4 0a2 2 0 1 0 -4 0M3 11.5a2 2 0 1 0 4 0a2 2 0 1 0 -4 0"},
    {"find", Family::View, "M3 7a4 4 0 1 0 8 0a4 4 0 1 0 -8 0M10 10L13.5 13.5"},
    {"difference", Family::Sound, "M8 3L13.5 13H2.5Z"},
    {"power", Family::Plain, "M8 2.5V7.5M4.8 4.6a5 5 0 1 0 6.4 0"},
    {"tracks", Family::Plain, "M2.5 3H8V5.6H2.5ZM6 6.8H13.5V9.4H6ZM3.5 10.6H10V13.2H3.5Z"},
    {"target", Family::Sound, "M2.5 8a5.5 5.5 0 1 0 11 0a5.5 5.5 0 1 0 -11 0M6 8a2 2 0 1 0 4 0a2 2 0 1 0 -4 0"},
    {"lock", Family::Plain, "M4.5 7.5H11.5V13H4.5ZM6 7.5V5.5a2 2 0 0 1 4 0V7.5"},
    {"cross2", Family::Time, "M2.5 12.5C7 12.5 9 3.5 13.5 3.5M2.5 3.5C7 3.5 9 12.5 13.5 12.5"},
    {"rankup", Family::Plain, "M4 10L8 6L12 10"},
    {"rankdown", Family::Plain, "M4 6L8 10L12 6"},
    {"down", Family::Plain, "M8 2.5V10M5.2 7.4L8 10.2L10.8 7.4M3 13H13"},
    {"fit", Family::View, "M2.5 2.5V13.5M13.5 2.5V13.5M5 8H11M6.8 6.2L5 8L6.8 9.8M9.2 6.2L11 8L9.2 9.8"},
    {"fill", Family::Add, "M2.5 4H13.5V12H2.5ZM5 6.5H11M5 9.5H9"},
    {"star", Family::View, "M8 2.5L9.7 6.1L13.6 6.6L10.7 9.3L11.5 13.2L8 11.3L4.5 13.2L5.3 9.3L2.4 6.6L6.3 6.1Z"},
    {"info", Family::Plain, "M2.5 8a5.5 5.5 0 1 0 11 0a5.5 5.5 0 1 0 -11 0M8 7.3V11M8 5h.01"},
    {"window", Family::View, "M2.5 3H13.5V13H2.5ZM2.5 5.8H13.5"},
    {"pin", Family::Plain, "M6 2.5H10L9.4 7L11.5 9.5H4.5L6.6 7ZM8 9.5V13.5"},
    {"wave", Family::Sound, "M2 8H3.5M5 5V11M7 3V13M9 6V10M11 4.5V11.5M12.5 8H14"},
    {"knob", Family::Plain, "M4.2 12.4a5.6 5.6 0 1 1 7.6 0M8 8.2L10.9 5.1"},
    {"presets", Family::Plain, "M5.5 2.5H13V12L9.25 9.4L5.5 12ZM3 4.8V13.8"},
    {"plug", Family::Plain, "M5.8 2.2V5.2M10.2 2.2V5.2M3.8 5.2H12.2V7.6a4.2 4.2 0 0 1 -8.4 0ZM8 11.8V14"},
    {"all", Family::Plain, "M2.8 2.8H6.8V6.8H2.8ZM9.2 2.8H13.2V6.8H9.2ZM2.8 9.2H6.8V13.2H2.8ZM9.2 11.2a2 2 0 1 0 4 0a2 2 0 1 0 -4 0"},
    {"rows", Family::View, "M3 4h.01M5.8 4H13.2M3 8h.01M5.8 8H13.2M3 12h.01M5.8 12H13.2"},
    {"tiles", Family::View, "M2.6 3H5.6V6H2.6ZM6.6 3H9.6V6H6.6ZM10.6 3H13.6V6H10.6ZM2.6 9.5H5.6V12.5H2.6ZM6.6 9.5H9.6V12.5H6.6ZM10.6 9.5H13.6V12.5H10.6Z"},
    {"cards", Family::View, "M2.5 3.5H7.2V12.5H2.5ZM8.8 3.5H13.5V12.5H8.8Z"},
    {"overview", Family::View, "M2.6 3.6H3.8M5.6 3.6H7.4M2.6 8H3.8M5.6 8H7.4M2.6 12.4H3.8M5.6 12.4H7.4M9 3.6H10.2M12 3.6H13.8M9 8H10.2M12 8H13.8M9 12.4H10.2M12 12.4H13.8"},
    {"columns", Family::View, "M2.5 3H13.5V13H2.5ZM6.2 3V13M9.8 3V13"},
    {"gallery", Family::View, "M3.5 2.8H12.5V9H3.5ZM2.6 11.4H4.8V13.2H2.6ZM6.9 11.4H9.1V13.2H6.9ZM11.2 11.4H13.4V13.2H11.2Z"},
    {"preview", Family::View, "M2.5 3H13.5V13H2.5ZM9 3V13M10.8 5.6H11.8M10.8 7.8H11.8"},
    {"sort", Family::Plain, "M4.8 3V13M2.6 10.8L4.8 13L7 10.8M9 4H13.6M9 8H12.4M9 12H11.2"},
    {"wand", Family::Add, "M3 13L10 6M11.5 2.5V4.5M10.5 3.5H12.5M13 7V8.6M12.2 7.8H13.8M7 2.8V4M6.4 3.4H7.6"},
    // the groups of a device (devices/design.h, "@name"): a reel of tape, what is cut away, left and right, echoes that fade, heads on a tape, what comes down
    {"reel", Family::Sound, "M2.5 8a5.5 5.5 0 1 0 11 0a5.5 5.5 0 1 0 -11 0M6.6 8a1.4 1.4 0 1 0 2.8 0a1.4 1.4 0 1 0 -2.8 0M8 2.5V5M3.3 10.8L5.4 9.5M12.7 10.8L10.6 9.5"},
    {"band", Family::Sound, "M2 12.5L5 4.5H11L14 12.5"},
    {"sides", Family::Sound, "M6 4.5L2.5 8L6 11.5M10 4.5L13.5 8L10 11.5M8 3V13"},
    {"echoes", Family::Sound, "M3 3V13M6.5 5V13M10 7.5V13M13.5 10.5V13"},
    {"heads", Family::Sound, "M2 11.5H14M3.5 4H5.5V9H3.5ZM7 4H9V9H7ZM10.5 4H12.5V9H10.5Z"},
    {"duck", Family::Sound, "M2 4H4.5C5.5 4 5.5 12 7 12C9 12 10 4 14 4"},
    {"smear", Family::Sound, "M3 8h.01M6 5h.01M6.5 10.5h.01M9 7.5h.01M10 12h.01M10.5 4h.01M13 9h.01"},
    // kinds of microphone (Ilja, 27 Dec 2026: "icons for each microphone"), used by room correction
    {"mic.measure", Family::Sound, "M8 1.67v4.33M7.2 6h1.6l1.2 2.33v5a1 1 0 0 1 -1 1h-2a1 1 0 0 1 -1 -1v-5zM6 11.67h4"},
    {"mic.omni", Family::Sound, "M5.67 1.67h4.67v12.67h-4.67zM5.67 5.33h4.67M5.67 2.87h4.67M5.67 4.13h4.67"},
    {"mic.lavalier", Family::Sound, "M6 5.67v-1.67a2 2 0 0 1 4 0v1.67zM8 5.67v2M4.33 7.67h7.33v2.33h-7.33zM9.67 7.67v2.33M6.67 10v1.33c0 2.33 2.67 3 5.67 3"},
    {"mic.phone", Family::Sound, "M6 1.67h4a1.33 1.33 0 0 1 1.33 1.33v10a1.33 1.33 0 0 1 -1.33 1.33h-4a1.33 1.33 0 0 1 -1.33 -1.33v-10a1.33 1.33 0 0 1 1.33 -1.33zM7.13 12.47h1.73"},
    {"mic.studio", Family::Sound, "M5.67 4.33a2.33 2.33 0 0 1 4.67 0v3.33h-4.67zM5.67 5.67h4.67M8 2v5.67M5.67 7.67l0.47 4h3.73l0.47 -4M3.33 6v3.67a4.67 3.67 0 0 0 9.33 0v-3.67M8 13.33v1.33"},
    {"mic.stage", Family::Sound, "M8.8 4a2.8 2.8 0 1 1 3.2 3.2M8.8 4l3.2 3.2M8.2 4.6l3.2 3.2M8.2 4.6l-6 7.67 1.53 1.53 7.67 -6"},
    {"mic.shotgun", Family::Sound, "M1.67 4.67h12.67v3h-12.67zM4.67 4.67v3M6.67 6.17h1.33M9.33 6.17h1.33M12 6.17h0.67M5.67 7.67l1 2.67h2l1 -2.67M7.67 10.33v3.67M6 14h3.33"},
    {"mic.computer", Family::Sound, "M3.67 3.33h8.67a0.67 0.67 0 0 1 0.67 0.67v6.67h-10v-6.67a0.67 0.67 0 0 1 0.67 -0.67zM1.67 10.67h12.67v1a1 1 0 0 1 -1 1h-10.67a1 1 0 0 1 -1 -1z"},
    {"mic.headset", Family::Sound, "M3 9.33v-1.67a5 5 0 0 1 10 0v1.67M2.33 8.67h2.33v3.67h-2.33zM11.33 8.67h2.33v3.67h-2.33zM3.47 12.33c0 1.33 1 1.87 3.53 1.87M7 13.33h2v1.67h-2z"},
};

// Splice's own mark as it stands at the top of splice.com (26 Dec 2026), 192 x 192. Used only as the sign of the Splice tab;
// its shape stays as it is.
constexpr const char* kSplice =
    "M76.1782 119.33C76.9912 119.246 77.6312 118.56 77.6312 117.726C77.6312 117.281 77.4504 116.878 77.1574 116.586L75.1818 114.614C70.453 109.894 70.453 102.241 75.1818 97.5213L119.515 53.2699C123.899 48.8952 126.612 42.8508 126.612 36.1739C126.612 22.823 115.769 12 102.393 12C95.7055 12 89.6509 14.7056 85.2681 19.0804L46.64 57.6369C40.066 64.1982 36 73.2635 36 83.2766C36 103.303 52.2644 119.537 72.3278 119.537C73.6291 119.537 74.9132 119.466 76.1782 119.33ZM119.518 68.2862C118.217 68.2867 116.929 68.3661 115.665 68.5019C114.851 68.5854 114.215 69.2636 114.215 70.0969C114.215 70.5423 114.396 70.9457 114.689 71.2376L116.664 73.209C121.393 77.9291 121.393 85.5824 116.664 90.3025L68.1434 138.733C63.7605 143.108 61.0499 149.151 61.0499 155.827C61.0499 169.177 71.8925 180 85.268 180C91.9558 180 98.0104 177.294 102.393 172.92L145.197 130.194C151.776 123.632 155.846 114.564 155.846 104.546C155.846 84.5205 139.582 68.2867 119.518 68.2862Z";

// The Browser's tabs (Ilja's picks of 26 Dec 2026, 16 x 16): a shape filled softly under its lines; the open folder of
// Files alone is filled solid. Drawn only there, so menus keep their line pictures.
struct TabPic { const char *name, *body; float fill; const char *lines, *solid; };
const TabPic kTabPics[] = {
    {"tab.all",
     "M8 2L14 5.3L8 8.6L2 5.3Z",
     0.32f,
     "M2 8.2L8 11.5L14 8.2M2 11L8 14.3L14 11",
     ""},
    {"tab.instruments",
     "M2.4 2.8h11.2a1.2 1.2 0 0 1 1.2 1.2v8a1.2 1.2 0 0 1 -1.2 1.2h-11.2a1.2 1.2 0 0 1 -1.2 -1.2v-8a1.2 1.2 0 0 1 1.2 -1.2Z",
     0.32f,
     "M5.73 9.4V13M10.27 9.4V13",
     "M4.4 2.8h2.7v6.2h-2.7ZM8.9 2.8h2.7v6.2h-2.7Z"},
    {"tab.effects",
     "",
     0.32f,
     "M7.6 3.2C5.4 2.5 4.7 3.6 4.4 5.4L3.2 12.2C2.9 13.5 2.3 13.9 1.3 13.6M2 6.6H6.6M8.6 6.9L13.9 13M14.3 6.9L8 13",
     ""},
    {"tab.presets",
     "M4.6 1.8H11.4a1.2 1.2 0 0 1 1.2 1.2V14L8 10.8L3.4 14V3a1.2 1.2 0 0 1 1.2 -1.2Z",
     0.32f,
     "",
     ""},
    {"tab.library",
     "M2.3 2h1.9a0.7 0.7 0 0 1 0.7 0.7v10.6a0.7 0.7 0 0 1 -0.7 0.7h-1.9a0.7 0.7 0 0 1 -0.7 -0.7v-10.6a0.7 0.7 0 0 1 0.7 -0.7ZM6.6 2h1.9a0.7 0.7 0 0 1 0.7 0.7v10.6a0.7 0.7 0 0 1 -0.7 0.7h-1.9a0.7 0.7 0 0 1 -0.7 -0.7v-10.6a0.7 0.7 0 0 1 0.7 -0.7ZM10.3 3.4L12.5 2.8a.6 .6 0 0 1 .7 .4L15 12.4a.6 .6 0 0 1 -.4 .7L12.6 13.6a.6 .6 0 0 1 -.7 -.4Z",
     0.32f,
     "",
     ""},
    {"tab.samples",
     "",
     0.32f,
     "",
     "M2.2 6.5h0a1 1 0 0 1 1 1v1a1 1 0 0 1 -1 1h0a1 1 0 0 1 -1 -1v-1a1 1 0 0 1 1 -1ZM5 4.3h0a1 1 0 0 1 1 1v5.4a1 1 0 0 1 -1 1h0a1 1 0 0 1 -1 -1v-5.4a1 1 0 0 1 1 -1ZM7.8 1.7h0a1 1 0 0 1 1 1v10.6a1 1 0 0 1 -1 1h0a1 1 0 0 1 -1 -1v-10.6a1 1 0 0 1 1 -1ZM10.6 5h0a1 1 0 0 1 1 1v4a1 1 0 0 1 -1 1h0a1 1 0 0 1 -1 -1v-4a1 1 0 0 1 1 -1ZM13.4 3.2h0a1 1 0 0 1 1 1v7.6a1 1 0 0 1 -1 1h0a1 1 0 0 1 -1 -1v-7.6a1 1 0 0 1 1 -1Z"},
    {"tab.files",
     "M3.6 7H15L13 13.4H1.7Z",
     1.f,
     "M1.7 13.2V4a1.2 1.2 0 0 1 1.2 -1.2H5.8L7.4 4.6H11.9a1.2 1.2 0 0 1 1.2 1.2V6.8",
     ""},
    {"tab.snapshots",  // a camera: hump, lens, flash (Ilja, 31 Dec: it looked like a box with a ring; other drawings are up for a pick)
     "M5.6 3H10.4L11.6 4.9H13a1.6 1.6 0 0 1 1.6 1.6V11.6a1.6 1.6 0 0 1 -1.6 1.6H3a1.6 1.6 0 0 1 -1.6 -1.6V6.5a1.6 1.6 0 0 1 1.6 -1.6H4.4Z",
     0.32f,
     "M8 6.5a2.5 2.5 0 1 0 0.01 0Z",
     "M12.6 6.2a0.75 0.75 0 1 0 0.01 0Z"},
    {"tab.stash",
     "M1.6 9.4H4.9L6.1 11.4H9.9L11.1 9.4H14.4V12.9a1.2 1.2 0 0 1 -1.2 1.2H2.8A1.2 1.2 0 0 1 1.6 12.9Z",
     0.32f,
     "M8 1.6V7.4M5.4 5L8 7.6L10.6 5",
     ""},
};

// the first word of an entry (lower case) -> a picture. Two words where the first alone would be wrong.
const std::pair<const char*, const char*> kWords[] = {
    {"cut", "scissors"}, {"copy", "copy"}, {"paste", "paste"}, {"delete", "bin"}, {"remove", "minus"}, {"clear", "cross"},
    {"throw", "bin"}, {"close", "cross"}, {"add", "plus"}, {"new", "plus"}, {"insert", "plus"}, {"create", "plus"},
    {"duplicate", "twin"}, {"repeat", "twin"}, {"rename", "pencil"}, {"edit", "pencil"}, {"draw", "pencil"}, {"write", "pencil"},
    {"colour", "drop"}, {"colours", "drop"}, {"paint", "drop"}, {"reset", "back"}, {"revert", "back"}, {"undo", "back"},
    {"back", "back"}, {"restore", "back"}, {"show", "eye"}, {"see", "eye"}, {"look", "eye"}, {"hide", "eyeoff"},
    {"move", "move"}, {"place", "down"}, {"put", "down"}, {"bring", "down"}, {"park", "down"}, {"split", "split"},
    {"slice", "split"}, {"open", "folder"}, {"group", "folder"}, {"ungroup", "folder"}, {"save", "save"}, {"saved", "save"},
    {"import", "save"}, {"export", "export"}, {"bounce", "export"}, {"send", "into"}, {"sends", "into"}, {"note", "note"},
    {"notes", "note"}, {"chord", "keys"}, {"chords", "keys"}, {"keyboard", "keys"}, {"scale", "keys"}, {"root", "keys"},
    {"voicing", "keys"}, {"warp", "warp"}, {"groove", "groove"}, {"stretch", "warp"}, {"stop", "stop"}, {"play", "play"}, {"launch", "play"},
    {"hear", "speaker"}, {"listen", "speaker"}, {"sound", "speaker"}, {"record", "record"}, {"arm", "record"},
    {"disarm", "record"}, {"reverse", "swap"}, {"change", "swap"}, {"replace", "swap"}, {"groups", "folder"}, {"mono", "speaker"}, {"stereo", "speaker"}, {"flip", "swap"}, {"swap", "swap"}, {"quantize", "grid"}, {"snap", "grid"},
    {"grid", "grid"}, {"loop", "loop"}, {"automation", "curve"}, {"curve", "curve"}, {"simplify", "curve"}, {"smooth", "curve"},
    {"shape", "curve"}, {"velocity", "bars"}, {"select", "select"}, {"selected", "select"}, {"mute", "mute"}, {"solo", "phones"},
    {"normalize", "level"}, {"gain", "level"}, {"crop", "crop"}, {"trim", "crop"}, {"freeze", "frost"}, {"unfreeze", "frost"},
    {"archive", "box"}, {"consolidate", "box"}, {"tempo", "clock"}, {"time", "clock"}, {"tap", "clock"}, {"pitch", "updown"},
    {"transpose", "updown"}, {"sidechain", "into"}, {"input", "into"}, {"customise", "sliders"}, {"settings", "sliders"},
    {"find", "find"}, {"search", "find"}, {"bypass", "power"}, {"off", "power"}, {"track", "tracks"}, {"tracks", "tracks"},
    {"capture", "target"}, {"keep", "lock"}, {"hold", "lock"}, {"lock", "lock"}, {"unlock", "lock"}, {"crossfade", "cross2"},
    {"fade", "cross2"}, {"fades", "cross2"}, {"fit", "fit"}, {"zoom", "fit"}, {"fill", "fill"}, {"make", "wand"},
    {"build", "wand"}, {"generate", "wand"}, {"convert", "wand"}, {"pin", "pin"}, {"unpin", "pin"}, {"follow", "target"},
    {"waveform", "wave"}, {"spectrum", "wave"}, {"spectral", "wave"}, {"strip", "crop"}, {"about", "info"}, {"help", "info"},
    {"what", "info"}, {"where", "find"}, {"window", "window"}, {"master", "bars"}, {"favourite", "star"}, {"star", "star"},
    {"merge", "box"}, {"join", "box"}, {"glue", "box"}, {"audio", "wave"}, {"midi", "keys"}, {"presets", "star"},
    {"preset", "star"}, {"file", "save"}, {"clip", "crop"}, {"transport", "play"}, {"mix", "sliders"}, {"view", "eye"}, {"take", "tracks"}, {"takes", "tracks"}, {"playhead", "play"}, {"start", "play"}, {"restart", "play"},
};

// the parts of a picture that close: they end where they began. A line that stays open (an arrow, a wave) gets no fill
SkPath closedParts(const SkPath& p) {
  SkPathBuilder out;
  SkPathMeasure m(p, false);
  do {
    SkPoint a, z;
    SkVector v;
    const float l = m.getLength();
    if (l < 6 || !m.getPosTan(0, &a, &v) || !m.getPosTan(l, &z, &v)) continue;
    if (m.isClosed() || SkPoint::Distance(a, z) < 0.05f) m.getSegment(0, l, &out, true);
  } while (m.nextContour());
  return out.detach();
}

struct Table {
  std::unordered_map<std::string, Glyph> byName, byWord;
  std::vector<SkPath> paths;
  Table() {
    paths.reserve(2 * std::size(kPics) + 1 + 3 * std::size(kTabPics));
    for (auto& p : kPics) {
      paths.push_back(SkParsePath::FromSVGString(p.d).value_or(SkPath()));
      Glyph g{&paths.back(), p.family, false};
      if (SkPath soft = closedParts(*g.path); !soft.isEmpty()) { paths.push_back(std::move(soft)); g.soft = &paths.back(); }
      byName[p.name] = g;
    }
    const float k = 14.6f / 168;  // the mark is 168 high in its box
    paths.push_back(SkParsePath::FromSVGString(kSplice).value_or(SkPath()).makeTransform(SkMatrix::Translate(8, 8).preScale(k, k).preTranslate(-96, -96)));
    byName["splice"] = Glyph{&paths.back(), Family::Sound, true};
    auto parsed = [this](const char* d) -> const SkPath* {
      paths.push_back(SkParsePath::FromSVGString(d).value_or(SkPath()));
      return &paths.back();
    };
    for (auto& p : kTabPics) {
      Glyph g{parsed(p.lines), Family::Plain, false};
      if (*p.body) g.body = parsed(p.body), g.bodyFill = p.fill;
      if (*p.solid) g.parts = parsed(p.solid);
      byName[p.name] = g;
    }
    for (auto& w : kWords)
      if (auto it = byName.find(w.second); it != byName.end()) byWord[w.first] = it->second;
  }
};
const Table& table() { static const Table t; return t; }

}  // namespace

Glyph glyphNamed(const std::string& name) {
  auto& t = table();
  auto it = t.byName.find(name);
  return it == t.byName.end() ? Glyph{} : it->second;
}

Glyph menuGlyph(const std::string& label) {
  static std::unordered_map<std::string, Glyph> seen;  // the UI thread only
  if (auto it = seen.find(label); it != seen.end()) return it->second;
  std::string w;
  for (unsigned char ch : label) {
    if (std::isalpha(ch)) w += (char)std::tolower(ch);
    else if (!w.empty()) break;
    else if (ch >= 0x80 || std::isdigit(ch)) break;  // "1/16", "+ Add": no word in front, no picture
  }
  auto& t = table();
  if (label.rfind("Off-beat", 0) == 0) w.clear();  // a place in the bar, not a switch
  auto it = t.byWord.find(w);
  Glyph g = it == t.byWord.end() ? Glyph{} : it->second;
  // wishes on the song (song/carry.h): "Keep" alone means a lock
  if (label.rfind("Keep Going", 0) == 0) g = t.byName.at("into");
  if (label.rfind("Keep Rising", 0) == 0) g = t.byName.at("curve");
  if (seen.size() < 4000) seen[label] = g;
  return g;
}

SkColor familyColor(const Theme& t, Family f) {
  SkColor c;
  switch (f) {
    case Family::Danger: c = 0xffff6b6b; break;
    case Family::Add: c = t.ok; break;
    case Family::Time: c = t.warn; break;
    case Family::Sound: c = t.accent; break;
    case Family::View: c = t.light ? 0xff7a52d6 : 0xffb79bff; break;
    case Family::File: c = t.unit; break;
    default: return t.lab;
  }
  return mix(c, t.lab, 0.78f);  // quiet: the words stay the first thing read
}

// ---- pictures fitted to the screen's pixels (Ilja, 30 Dec 2026: icons are worked out again for every size). Straight lines and
// the outer edges of round shapes are put on whole pixels; what lies between them follows. Equal gaps stay equal and a picture
// that is the same on both sides stays so.
namespace {

struct Fit { SkPath path, body, parts, soft; float width = 1, side = 16; };

struct Stops {
  std::vector<float> at, to;  // units of the 16 x 16 drawing, and the pixels they go to
  void add(float v) {
    for (float a : at) if (std::fabs(a - v) < 0.12f) return;
    at.push_back(v);
  }
  float solve(float k, float w, float side) {  // how far it had to go: 0 = nothing moved
    std::sort(at.begin(), at.end());
    const size_t n = at.size();
    to.resize(n);
    std::vector<float> want(n), low(n), best(n);
    for (size_t i = 0; i < n; ++i) { want[i] = at[i] * side / 16 - w / 2; low[i] = std::floor(want[i]); best[i] = std::round(want[i]); }
    float least = 0;
    if (n && n <= 8) {
      least = 1e9f;
      std::vector<float> p(n);
      for (unsigned m = 0; m < 1u << n; ++m) {
        float e = 0;
        for (size_t i = 0; i < n; ++i) { p[i] = low[i] + float(m >> i & 1); e += (p[i] - want[i]) * (p[i] - want[i]); }
        bool ok = true;
        for (size_t i = 1; i < n && ok; ++i) ok = p[i] > p[i - 1] || (at[i] - at[i - 1]) * k < 0.75f;
        if (!ok) continue;
        // a gap that could be seen stays open
        for (size_t i = 1; i < n; ++i) if ((at[i] - at[i - 1]) * k > w + 0.5f && p[i] - p[i - 1] < w + 1) e += 4;
        auto off = [&](float a) { e += 20 * a * a; };
        for (size_t a = 0; a + 2 < n; ++a)
          for (size_t b = a + 1; b + 1 < n; ++b)
            if (std::fabs((at[a + 1] - at[a]) - (at[b + 1] - at[b])) < 0.06f) off((p[a + 1] - p[a]) - (p[b + 1] - p[b]));
        for (size_t a = 0; a < n; ++a)
          for (size_t b = a; b < n; ++b)
            if (std::fabs(at[a] + at[b] - 16) < 0.06f) off(p[a] + p[b] - (side - w));
        if (e < least - 1e-6f) { least = e; best = p; }
      }
    }
    for (size_t i = 0; i < n; ++i) to[i] = best[i] + w / 2;
    return least;
  }
  float map(float v, float k) const {
    if (at.empty()) return v * k;
    if (v <= at.front()) return to.front() + (v - at.front()) * k;
    if (v >= at.back()) return to.back() + (v - at.back()) * k;
    size_t i = 1;
    while (at[i] < v) ++i;
    return to[i - 1] + (to[i] - to[i - 1]) * (v - at[i - 1]) / (at[i] - at[i - 1]);
  }
};

void findStops(const SkPath& p, Stops& xs, Stops& ys) {
  SkPathBuilder one;
  bool any = false;
  auto shut = [&] {
    if (!any) return;
    const SkRect b = one.detach().computeTightBounds();
    if (b.width() > 0.5f) xs.add(b.left()), xs.add(b.right());
    if (b.height() > 0.5f) ys.add(b.top()), ys.add(b.bottom());
    any = false;
  };
  SkPoint first{0, 0}, last{0, 0};
  auto line = [&](SkPoint a, SkPoint b) {
    if (std::fabs(a.x() - b.x()) < 0.02f && std::fabs(a.y() - b.y()) > 0.5f) xs.add(a.x());
    if (std::fabs(a.y() - b.y()) < 0.02f && std::fabs(a.x() - b.x()) > 0.5f) ys.add(a.y());
  };
  SkPath::Iter it(p, false);
  SkPoint q[4];
  for (SkPath::Verb v; (v = it.next(q)) != SkPath::kDone_Verb;) switch (v) {
    case SkPath::kMove_Verb: shut(); one.moveTo(q[0]); first = last = q[0]; break;
    case SkPath::kLine_Verb: one.lineTo(q[1]); line(q[0], q[1]); last = q[1]; any = true; break;
    case SkPath::kQuad_Verb: one.quadTo(q[1], q[2]); last = q[2]; any = true; break;
    case SkPath::kConic_Verb: one.conicTo(q[1], q[2], it.conicWeight()); last = q[2]; any = true; break;
    case SkPath::kCubic_Verb: one.cubicTo(q[1], q[2], q[3]); last = q[3]; any = true; break;
    case SkPath::kClose_Verb: line(last, first); break;
    default: break;
  }
  shut();
}

SkPath moved(const SkPath& p, const Stops& xs, const Stops& ys, float k) {
  SkPathBuilder o;
  auto P = [&](SkPoint a) { return SkPoint{xs.map(a.x(), k), ys.map(a.y(), k)}; };
  SkPath::Iter it(p, false);
  SkPoint q[4];
  for (SkPath::Verb v; (v = it.next(q)) != SkPath::kDone_Verb;) switch (v) {
    case SkPath::kMove_Verb: o.moveTo(P(q[0])); break;
    case SkPath::kLine_Verb: o.lineTo(P(q[1])); break;
    case SkPath::kQuad_Verb: o.quadTo(P(q[1]), P(q[2])); break;
    case SkPath::kConic_Verb: o.conicTo(P(q[1]), P(q[2]), it.conicWeight()); break;
    case SkPath::kCubic_Verb: o.cubicTo(P(q[1]), P(q[2]), P(q[3])); break;
    case SkPath::kClose_Verb: o.close(); break;
    default: break;
  }
  return o.detach();
}

const Fit& fitted(const Glyph& g, float side, float width) {
  static std::unordered_map<std::string, Fit> kept;  // the UI thread only
  const struct { const SkPath *a, *b, *c; int s, w; } id{g.path, g.body, g.parts, (int)side, (int)width};
  std::string key;
  for (const SkPath* p : {id.a, id.b, id.c}) key.append((const char*)&p, sizeof p);
  key.append((const char*)&id.s, sizeof id.s).append((const char*)&id.w, sizeof id.w);
  if (auto it = kept.find(key); it != kept.end()) return it->second;
  if (kept.size() > 1500) kept.clear();
  Stops xs, ys;
  const float k = side / 16;
  findStops(*g.path, xs, ys);
  if (g.body) findStops(*g.body, xs, ys);
  // a pixel more or less in size where the middle line would not stand in the middle otherwise
  float all = side, least = 1e9f;
  for (float t : {side, side - 1, side + 1})
    if (const float e = xs.solve(k, width, t) + ys.solve(k, width, t) + 0.6f * (t - side) * (t - side); e < least - 1e-4f) least = e, all = t;
  xs.solve(k, width, all);
  ys.solve(k, width, all);
  Fit f;
  f.path = moved(*g.path, xs, ys, k);
  if (g.body) f.body = moved(*g.body, xs, ys, k);
  if (g.parts) f.parts = moved(*g.parts, xs, ys, k);
  if (g.soft) f.soft = moved(*g.soft, xs, ys, k);
  f.width = width;
  f.side = all;
  return kept[key] = f;
}

}  // namespace

void drawGlyph(SkCanvas* c, const Glyph& g, SkPoint centre, SkColor col, float size) {
  if (!g.path) return;
  // on the screen itself, upright: with whole pixels. In a recorded picture nobody knows the pixels yet
  if (const SkMatrix m = c->getTotalMatrix(); sharp.icons && !g.solid && surfaceOf(c) && m.isScaleTranslate() && m.getScaleX() > 0 && m.getScaleX() == m.getScaleY()) {
    const float z = m.getScaleX(), side = std::round(size * z);
    if (side >= 7 && side <= 96) {
      const Fit& f = fitted(g, side, std::max(1.f, std::round(1.3f * z) + sharp.iconLine));
      const SkPoint at = m.mapPoint(centre);
      SkPaint s, p;
      s.setAntiAlias(true);
      s.setColor(col);
      p = s;
      s.setStyle(SkPaint::kStroke_Style);
      s.setStrokeWidth(f.width + 0.02f);  // at exactly 1 Skia draws another kind of line, softer at one corner
      s.setStrokeCap(SkPaint::kRound_Cap);
      s.setStrokeJoin(SkPaint::kRound_Join);
      c->save();
      c->setMatrix(SkMatrix::Translate(std::round(at.x() - f.side / 2), std::round(at.y() - f.side / 2)));
      if (g.body) {
        SkPaint b = p;
        b.setAlphaf(b.getAlphaf() * g.bodyFill);
        c->drawPath(f.body, b);
        c->drawPath(f.body, s);
      }
      if (g.soft) {
        SkPaint b = p;
        b.setAlphaf(b.getAlphaf() * 0.28f);
        c->drawPath(f.soft, b);
      }
      c->drawPath(f.path, s);
      if (g.parts) c->drawPath(f.parts, p);
      c->restore();
      return;
    }
  }
  SkPaint s;
  s.setAntiAlias(true);
  s.setColor(col);
  if (!g.solid) s.setStyle(SkPaint::kStroke_Style);
  s.setStrokeWidth((1.4f + 0.55f * sharp.iconLine) * 16 / size);
  s.setStrokeCap(SkPaint::kRound_Cap);
  s.setStrokeJoin(SkPaint::kRound_Join);
  c->save();
  c->translate(centre.x() - size / 2, centre.y() - size / 2);
  c->scale(size / 16, size / 16);
  SkPaint f;
  f.setAntiAlias(true);
  f.setColor(col);
  if (g.body) {
    f.setAlphaf(f.getAlphaf() * g.bodyFill);
    c->drawPath(*g.body, f);
    f.setColor(col);
    c->drawPath(*g.body, s);
  }
  if (g.soft && !g.solid) {
    f.setAlphaf(f.getAlphaf() * 0.28f);
    c->drawPath(*g.soft, f);
    f.setColor(col);
  }
  c->drawPath(*g.path, s);
  if (g.parts) c->drawPath(*g.parts, f);
  c->restore();
}

}  // namespace fn::ui
