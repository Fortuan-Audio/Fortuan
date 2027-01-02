// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once

#include <cstddef>
#include <string_view>

namespace fn {

enum class LinkPlace { Unknown, Settings, Performance, Push, Mixer, Browser, Front };

struct PlaceLink {
  LinkPlace place = LinkPlace::Unknown;
  std::string_view setting;
};

inline constexpr std::size_t kPlaceLinkMax = 256;

// Paths and row ids are literal. A row id can only name a row in the Settings schema.
constexpr PlaceLink parsePlaceLink(std::string_view url) {
  constexpr std::string_view prefix = "fortuan://go/";
  if (url.size() > kPlaceLinkMax || url.size() <= prefix.size()) return {};
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    char ch = url[i];
    if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';  // scheme and host are case insensitive
    if (ch != prefix[i]) return {};
  }
  const auto path = url.substr(prefix.size());
  if (path == "settings") return {LinkPlace::Settings, {}};
  if (path == "help/performance") return {LinkPlace::Performance, {}};
  if (path == "push") return {LinkPlace::Push, {}};
  if (path == "mixer") return {LinkPlace::Mixer, {}};
  if (path == "browser") return {LinkPlace::Browser, {}};
  if (path == "front") return {LinkPlace::Front, {}};  // only brings the app forward (the sign-in page's button)
  if (!path.starts_with("settings/")) return {};
  const auto id = path.substr(std::string_view("settings/").size());
  if (id.empty() || id.front() == '.' || id.back() == '.' || id.find("..") != std::string_view::npos) return {};
  for (char ch : id)
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
          ch == '.' || ch == '_' || ch == '-')) return {};
  return {LinkPlace::Settings, id};
}

}  // namespace fn
