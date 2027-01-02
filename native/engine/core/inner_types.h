// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The effects that take an Inner rate (inner_rate.h): they bend the sound, and hand on no frames, keys or sounds of another rate.
// The engine, the song's scene and the device's card all read this one list.
#pragma once
#include <string_view>

namespace al::inner {
inline bool takes(std::string_view type) {
    for (std::string_view t : {"drive", "sat", "heat", "dbus", "afilt", "filter2", "comb", "tdelay", "ech", "etape"}) if (type == t) return true;
    return false;
}
}   // namespace al::inner
