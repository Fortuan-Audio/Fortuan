// Fortuan Native: the Community window (community.open, Settings > Account): the four rooms of the forum, and shared music
// and sounds. The same things as on the website (login/src/community.js), drawn the app's way. Each room has its colour,
// and so does each kind of shared thing.
#pragma once
#include <functional>
#include <memory>

namespace fn {
class AppCore;
namespace account { class Client; }
}

namespace fn::community {

// registers community.open; returns what brings in the server's answers (AppCore::engineReady)
std::function<void()> install(AppCore& app, std::shared_ptr<account::Client> account);

}  // namespace fn::community
