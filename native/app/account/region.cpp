// Fortuan Native: the country of the computer's region setting and the system's name (account/client.h). Its own file,
// so that the system headers stay out of the rest.
#include "account/client.h"

#include <cctype>
#include <cstdlib>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace fn::account {

std::string region() {
  std::string c;
#if defined(_WIN32)
  wchar_t w[16] = {};
  if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SISO3166CTRYNAME, w, 16) > 0)
    for (const wchar_t* p = w; *p && *p < 128; ++p) c += static_cast<char>(*p);
#elif defined(__APPLE__)
  if (CFLocaleRef l = CFLocaleCopyCurrent()) {
    char b[16] = {};
    const auto code = static_cast<CFStringRef>(CFLocaleGetValue(l, kCFLocaleCountryCode));
    if (code && CFStringGetCString(code, b, sizeof b, kCFStringEncodingUTF8)) c = b;
    CFRelease(l);
  }
#elif !defined(__EMSCRIPTEN__)
  for (const char* name : {"LC_ALL", "LC_ADDRESS", "LANG"}) {  // "nl_BE.UTF-8"
    const char* v = std::getenv(name);
    if (!v || !*v) continue;
    const std::string s = v;
    if (const size_t u = s.find('_'); u != std::string::npos && u + 2 < s.size()) c = s.substr(u + 1, 2);
    break;
  }
#endif
  return c.size() == 2 && std::isupper(static_cast<unsigned char>(c[0])) && std::isupper(static_cast<unsigned char>(c[1])) ? c : "";
}

std::string systemName() {
#if defined(_WIN32)
  return "Windows";
#elif defined(__APPLE__)
  return "macOS";
#else
  return std::getenv("FORTUAN_OS_SETTINGS") ? "Fortuan OS" : "Linux";
#endif
}

}  // namespace fn::account
