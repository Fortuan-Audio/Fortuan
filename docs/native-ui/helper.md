# Fortuan Native: a helper computer runs heavy plug-ins

View > Helper Computer…, on both computers. On the helper: switch **This computer helps** on; it shows a code. On the main one: type the
code, **Find** (or type the address). The helper then says what it can do, and the window names every plug-in of the song it lacks.
Set a track from **Here** to **On helper**, or press **Heavy ones to helper**. Its plug-ins move over with their settings.

Code: `native/engine/plug/apart_helper.inc` (the two relays), `helper_net.h` (sockets, the code, finding), `apart.cpp` (who runs where),
`native/app/rest/helper_window.cpp` (the window), `helper_plan.h` (abilities, what is missing, which tracks are worth it). Tests, both ends
on one computer: `al-apart-check <bad-test> helper`; the whole app, with the helper taken away while it plays: `fortuan_native_standby_test`.

## How
A plug-in that runs apart already talks to the app through a small protocol and shared memory (apart.h). For the helper that process is a
**bridge**: it passes everything over TCP to the helper's app, which starts an ordinary plug-in process there. The app's sound thread does not
change and knows nothing of a network. A block goes there and back within its own time, so **no delay is added**; a block that is late is
left out, as for any slow plug-in. Measured over one computer's own network only: 0.11 ms in the middle, 0.27 ms for 99 of 100. Over a real
cable or Wi-Fi it is **not measured yet**.

## Who gets in
- A helper listens only while switched on (TCP and UDP 4213), only to addresses of this computer or a home or studio network.
- Only who knows the code (60 bits, never sent; both sides prove they know it) gets anything.
- It loads only plug-ins of its own list, by their id: never a path that came over the network.
- **What this does not protect against:** the sound and settings are not encrypted. A network you trust, best a cable between the two.

## Which tracks go
- Kept with the song (view value `helper`: {track: true}, `@master`), no undo step. The engine gets `"away":true` on those plug-ins; two
  of the same kind can run one here, one there. Nothing goes without an address and a code of this computer's own settings, so a song from
  somebody else sends nothing by itself.
- **Heavy ones to helper**: tracks whose plug-ins need 15 % of a core or more and that the helper can run whole. Armed tracks stay: somebody
  may play them. The numbers are those of the devices' CPU, so the song has to have played.
- What the helper lacks (`lacks()` in helper_plan.h: by id and format, and another version) is named before a track goes, with the maker's page
  where it is known. Such a plug-in stays here; the track's others can go. ARA plug-ins stay here.
- The helper tells its plug-ins' names, makers, versions and formats, its system and its cores, only to who knows the code. Never a path.

## When the helper disappears
- While playing: a closed line is noticed at once, a pulled cable after a second. From the first late block the track's recording is heard
  (plugins.md, "Recordings that stand in"; it is made while the song stands), then its plug-ins run here with their settings as last read.
  No plug-in is blamed. Nothing goes back by itself: **Back to helper**, in the notice and in the window.
- Without a recording (just moved, or the setting is off) the track is silent until its plug-ins have loaded here. The Master's effects, groups
  and returns have no recording: they pass the sound on or are silent for that time. Notes played by hand are not in a recording.
- Not there when the song opens: everything runs here, and a notice says so. Only the first plug-in waits for it (up to 2 s).
- A plug-in that crashes over there counts as a crash, as here.

## One computer at a time
Native Instruments lets its plug-ins be installed on two or three computers but "It is not allowed to use your installations
simultaneously" ([their page](https://support.native-instruments.com/support/solutions/articles/69000879152-on-how-many-computers-can-i-activate-my-native-instruments-product-),
read 2 Jan 2027). So all of them in a song run on the helper, or all here (`app/rest/one_place.h`): moving one moves the others,
new ones follow, and if one cannot run over there they all run here. Other makers' licences are not checked by Fortuan. What the
helper computer plays on its own, outside this, is yours to keep to one place.

## Not built yet
Both computers need the plug-in installed (same id), the same Fortuan version, and each its own licence. Each plug-in in a chain makes its own
trip: a whole track does not go in one. The plug-in's window opens on the helper's screen (Mac and Windows), not on this one. No stick that
starts an old laptop as a helper. A phone runs no plug-ins: it is a screen and dials (phone.md). Never tried between two real computers.
