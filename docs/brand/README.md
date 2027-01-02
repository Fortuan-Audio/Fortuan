# The Fortuan logo

Ilja chose it on 23 December 2026. It replaces the 4-2-1 rings.

**The logo is the cartouche:** a solid pill with a wave cut out of it, and an end line on its right, like the frame Egyptians
drew around a name. The wave has seven swings in three steps (1, 2 and 4), each step lower and shorter than the one before.

**Measures (Ilja's pick in the Logo workshop, 2 Jan 2027):** `tools/native-app/make_logo.py` holds them and writes every picture;
`--check` finds one that differs. The line is 0.0955 of the pill's height and gets finer as the swings get lower. The end
line is always gold: `#f4c35a` on dark, `#c48a1c` on light.

**It adapts to its size:** from a pill 128 px tall down to 16 px the gap before the end line grows by two line widths and the
end line gets 80 % fatter. Take the file made for the size, or draw it with `ui::drawFortuanLogo`, which does it by itself.

**Flat:** no gradient, glow or shadow in the logo or behind it (Ilja, 2 Jan 2027).

| Where | Version | File |
|---|---|---|
| Shortcut icon (Dock, desktop, taskbar, Finder, Explorer) | the cartouche with a gold end line over faint hieroglyphs in columns (Ilja, 26 Dec 2026) | `fortuan-app-icon.svg` |
| The same icon up to 64 px | the cartouche larger, without the hieroglyphs | `fortuan-app-icon-small.svg` |
| The logo alone | the cartouche | `fortuan-logo.svg`; navy on a light ground: `fortuan-logo-light.svg` |
| Inside the software | the cartouche with dots under it: four, two, one | `fortuan-logo-dots.svg`; drawn live by `ui::drawFortuanLogo` with `dots = true` (`native/app/arrange/fortuan_logo.h`) |
| The logo with the name (an extra version, it replaces nothing; Ilja, 27 Dec 2026) | the cartouche with a gold end line, then "Fortuan"; used on the feedback page | `fortuan-wordmark.svg` for dark backgrounds, `fortuan-wordmark-navy.svg` with its own navy one; `.png` of both |
| Settings button, left end of the transport bar | the pill alone is the whole button; under the pointer it goes a little sideways and the end line comes out in gold, and it stays so while Settings is open | `native/app/arrange/settings_mark.cpp` |

Rules Ilja set:
- The wave is cut out of a solid pill. The pill is never an outline in the main logo.
- Centred by eye, not by measure. With the dots: the pair of dots sits exactly on the middle line, and the cartouche with
  its end line a little to the left of it. The app icon (Ilja, 26 Dec 2026; it replaces the one with the numbers 4:2:1): the
  pill a little left of the middle with the end line on its right. The hieroglyphs stay faint and never run behind the pill.
  Ilja picked them on 28 Dec 2026: 16 real, famous signs (eye of Horus, eye, beetle, ankh, owl, jackal on its shrine, cat,
  lion, moon, water, double crown, Seth, Anubis, Ra, Heh, a seated god) and one dinosaur, the triceratops at the bottom right.
  The start pictures of the app and of Fortuan OS have real sentences instead (hieroglyphs.md).
- Colours: navy `#1b2060`, light `#f4f6ff`, gold `#f4c35a` (also the single dot).
- The assistant's animals (the axolotl and, from 30 Dec 2026, others: docs/assistant/team.md) are not the logo.

Kept for other places, not used yet: the line cartouche and the rope cartouche (a double line), and the golden-ratio
circles (three circles, each 1.618 times smaller than the last).

The hieroglyphs are outlines from Noto Sans Egyptian Hieroglyphs (SIL Open Font License 1.1), stored as paths, so no font is needed.
The dinosaur is drawn for Fortuan.

The name in the wordmark is Schibsted Grotesk, weight 600 (SIL Open Font License 1.1), stored as paths too.

The logo's files: `python3 tools/native-app/make_logo.py`. The icon's files after it: `python3 tools/native-app/make_icon.py` builds `native/app/res/icon/icon.icns`, `icon.ico` and
`fortuan-app-icon.png` from the five `fortuan-app-icon-*master.png` (one for each range of sizes), and `python3 tools/store/make_assets.py` the Store's pictures; `python3 tools/native-app/check_icon.py` checks them.
