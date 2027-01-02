// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what fills the Map's view box (Ilja, 2 Jan 2027: the inside darker, and fills to try). Settings > Arrange >
// Map box fill sets it (core/app_settings.cpp), arrange/map_box.cpp draws it.
#pragma once

namespace fn::ui {

enum class BoxFill { Dark, Clear, Grey, White, Shade, Loupe, Colour };
inline BoxFill boxFill = BoxFill::Dark;
inline BoxFill boxFillOf(const auto& s) {
  return s == "clear" ? BoxFill::Clear : s == "grey" ? BoxFill::Grey : s == "white" ? BoxFill::White
       : s == "shade" ? BoxFill::Shade : s == "loupe" ? BoxFill::Loupe : s == "colour" ? BoxFill::Colour : BoxFill::Dark;
}

}  // namespace fn::ui
