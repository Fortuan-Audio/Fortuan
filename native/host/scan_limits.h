// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include <cstddef>

namespace al {
inline constexpr std::size_t kScannerOutputBytes = 4 * 1024 * 1024;
inline constexpr char kScannerOutputTooLarge[] = "Scanner output exceeds 4 MiB";
}
