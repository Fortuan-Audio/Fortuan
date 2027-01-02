# The Device Workshop

One place where users build their own instruments, sound effects and note effects (Ilja, 2 Jan 2027). Window menu > Device Workshop
(`device.workshop`, native/app/rest/device_workshop.cpp). The name is not decided: it stands once as `kWorkshop` in
devices/grid_patch.cpp, and once in the command and the menu entry.

- **Window**: what to make, what to start with, My Devices, a file of any kind. A click puts the device into the song (an instrument on
  a new track, effects on the selected one) and opens its editor.
- **My Devices**: `<settings folder>/devices/*.421d`, one device file each (device-file.md).
- **Three kinds, one editor**: `grid`, `grfx`, `grnt` (devices/grid_patch.h, `Make`).
- **Everything in one instrument**: note modules fit into an instrument too. Its steps show two rows, Notes and Sound. For the engine the
  scene builder puts a hidden note effect with the same patch at the end of the track's chain (`Builder::notesFx`, id `@notes`,
  native/model/scene.h); nothing is added while no cable leads from Notes In to Notes Out (`notesInside`). A dial goes live to both
  (`paramsEntry`, devices/song_link.cpp).
- **Not there**: note steps of a Grid inside Electrum are not played. Dice gives the notes and the sound each a number of its own.
