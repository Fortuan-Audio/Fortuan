// Fortuan Native (Windows): the bridge from core/ui/reader.h to UI Automation, which Narrator, NVDA and JAWS read.
#pragma once
#include <windows.h>

#include <functional>
#include <string>

namespace fn::ui { class Reader; }
namespace fn::win {
// WM_GETOBJECT; true = answered, `out` is the window procedure's result. scale: pixels a point
constexpr UINT kReaderPress = WM_APP + 44;  // wp = the element: Reader::press
bool readerAsk(HWND h, ui::Reader& r, std::function<float()> scale, WPARAM wp, LPARAM lp, LRESULT& out);
// a screen reader came or went: asked at the start, when the app comes to the front, on a settings change and when one asks
void readerLook(HWND h, ui::Reader& r, std::function<float()> scale);
void readerGone(HWND h);  // the window closes
// the window check: a UI Automation client of its own, on another thread, reads the whole window as Narrator would; JSON
std::string readerCheck(HWND h);
}  // namespace fn::win
