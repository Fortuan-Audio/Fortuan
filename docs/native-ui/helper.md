# Fortuan Native: a helper computer runs heavy plug-ins

View > Helper Computer…, on both computers. On the helper: switch **This computer helps** on; it shows a code. On the main one: type the
code, **Find** (or type the address), then set a plug-in of the song from **Here** to **On Helper**. It moves over with its settings.

Code: `native/engine/plug/apart_helper.inc` (the two relays), `helper_net.h` (sockets, the code, finding), `apart.cpp` (who runs where),
`native/app/rest/helper_window.cpp` (the window). Test: `al-apart-check <bad-test> helper`, both ends on one computer (plugins-apart.yml).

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

## When something is missing
- Helper not there when the song opens: the plug-in runs here, and a notice says so.
- Helper lost while playing: the plug-in is silent and grey, as after a crash; nobody is counted as crashed. Set it to Here to play it here.
- A plug-in that crashes over there counts as a crash, as here.

## One computer at a time
Native Instruments lets its plug-ins be installed on two or three computers but "It is not allowed to use your installations
simultaneously" ([their page](https://support.native-instruments.com/support/solutions/articles/69000879152-on-how-many-computers-can-i-activate-my-native-instruments-product-),
read 2 Jan 2027). So all of them in a song run on the helper, or all here (`app/rest/one_place.h`): moving one moves the others,
new ones follow, and if one cannot run over there they all run here. Other makers' licences are not checked by Fortuan. What the
helper computer plays on its own, outside this, is yours to keep to one place.

## Not built yet
Both computers need the plug-in installed (same id), the same Fortuan version, and each its own licence. One plug-in at a time, not a whole
track: each in a chain makes its own trip. The plug-in's window opens on the helper's screen (Mac and Windows), not on this one. The
recording does not take over when the helper drops. No suggestion by itself. No stick that starts an old laptop as a helper. ARA stays here.
