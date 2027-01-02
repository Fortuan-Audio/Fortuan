// Fortuan Native: the front page (README.md) says the same numbers as the program. A device added or taken out changes
// them, and this check says so before the change reaches the page.
//   fortuan_native_page_numbers_test --repo DIR          (exit 0 = the page is right)
//   fortuan_native_page_numbers_test --repo DIR --fix    (writes the program's numbers into the page)
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

#include "devices/catalog.h"

int main(int argc, char** argv) {
  std::string repo = ".";
  bool fix = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--fix") fix = true;
    else if (a == "--repo" && i + 1 < argc) repo = argv[++i];
  }
  const auto& cat = fn::dev::Catalog::get();
  const std::string inst = std::to_string(cat.builtIn(true)), fx = std::to_string(cat.builtIn(false));
  const std::string path = repo + "/README.md";
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string was = ss.str();
  in.close();
  const std::regex ri("[0-9]+ built-in instruments"), rf("[0-9]+ built-in effects");
  if (!std::regex_search(was, ri) || !std::regex_search(was, rf)) {
    std::printf("FAIL %s no longer has the two lines with the numbers\n", path.c_str());
    return 1;
  }
  const std::string now = std::regex_replace(std::regex_replace(was, ri, inst + " built-in instruments"), rf, fx + " built-in effects");
  if (now == was) { std::printf("ok   the front page says %s instruments and %s effects, as the program does\n", inst.c_str(), fx.c_str()); return 0; }
  if (fix) {
    std::ofstream(path, std::ios::binary) << now;
    std::printf("ok   the front page now says %s instruments and %s effects\n", inst.c_str(), fx.c_str());
    return 0;
  }
  std::printf("FAIL the program has %s instruments and %s effects, README.md says otherwise. Run: build/fortuan_native_page_numbers_test --repo . --fix\n", inst.c_str(), fx.c_str());
  return 1;
}
