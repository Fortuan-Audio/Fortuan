# Fewer things, not more

Ilja, Roast Room round five (31 December 2026): 853 commands and 365 settings are too many to look through. Their pick: "Show what you
use often. A new command must replace or join an old one."

- **Nothing is taken away without Ilja's pick.** Not a command, not a setting. What looks unused goes to them as a question.
- **A new command replaces or joins an old one.** Before `cmds.add`: is there one that does nearly this? Then it gets the new job, a
  choice in its menu, or a modifier. A second name for the same thing is `palette = false`.
- **The same for a setting.** First ask whether one behaviour is simply right. Then whether it is one more choice of a setting that is
  there. A new row is the last way.
- **The pull request says it in one line:** "New command X: joins Y" or "replaces Y" or "nothing like it, because ...".
- **The count.** `tools/native-app/check_fewer.py` counts both in the code on every build and compares with
  `tools/native-app/fewer.txt`. More than there: a yellow note on the build, not a stop, so an update never hangs on it. Whoever adds with
  a good reason raises the number in the same pull request, with the reason behind it. Fewer: lower it (`--write`).

## What comes first

`frame/often.h` counts what is used and lets it fade: half is gone after 120 other uses. Ids only, in the session file on this
computer.

- **Palette** (nothing typed): up to eight commands that were used more than once lately, then the last ones, then all others.
  With words typed they get a small push up. Counted: from the palette, a menu or a button. Not counted: a command run by its key
  (the hands know it), Play, Stop and Record.
- **Settings > Often used**: a button beside the search as soon as three settings were changed more than once. Up to twelve rows, each under the
  name of its own page, and Settings opens there the first time. A setting counts once each time the window is open.
