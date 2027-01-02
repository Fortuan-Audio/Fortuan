# Fortuan as its own system

A small Linux that starts straight into Fortuan: no desktop, no sleep, sound straight to the card. Ilja's pick of 26 December
2026: his 2017 15-inch MacBook Pro (MacBookPro14,3), Fortuan in its own part of the inside disk beside macOS, the Touch Bar
showing the song. Set-up it is made for: Ableton Push 1 and a Zoom AMS-24 over USB.

**State:** starts in a virtual machine, with Fortuan's Linux package in it; the installer was run there on a disk laid out
as a Mac's. **Never started on a real MacBook.** Nothing here writes to a disk by itself: the installer is started by the
person in front of the computer, from the stick, after two questions.

```
sudo tools/own-system/drivers/make.sh out                                    # the MacBook's sound and Touch Bar (2 min)
sudo DRIVERS=out/drivers.tar.zst tools/own-system/build.sh out [fortuan.deb] # out/fortuan-system.img (3 min)
tools/own-system/test/start_test.py out/fortuan-system.img shots --drivers   # starts it in QEMU, pictures in shots/
```

The workflow "Own system" does the same at GitHub and keeps the image with Fortuan in it as `Fortuan-OS-MacBook`
(`Fortuan-OS-MacBook.img.xz`). It takes the driver pack from the branch `own-system-drivers` (checksum in `versions.env`)
and compiles no outside code.

## Onto the MacBook

1. Back up the Mac (Time Machine).
2. In macOS: Disk Utility, View > Show All Devices, the inside disk, Partition, +, Add Partition. Name `FORTUAN`, format
   MS-DOS (FAT), 40 GB or more. macOS shrinks itself for it; nothing of Fortuan runs yet.
3. Write `Fortuan-OS-MacBook.img.xz` to a USB stick of 4 GB or more (balenaEtcher takes the file as it is).
4. Start from the stick: hold Option while switching on, choose "EFI Boot". Everything runs from the stick now and nothing
   on the Mac is changed. Try it: sound, Push, Zoom, Touch Bar. Songs made now are kept on the stick.
5. Power button > More > Install Fortuan. A page shows every place it knows; the ones it won't use are grey and say why.

An outside USB disk or a second stick (12 GB or more) can be a place too: it is erased as a whole, after a typed word, unless
it holds anything in a Mac format (it may be a Time Machine backup) or something this system can't read. The inside disk is never offered as a whole. The stick
itself can also simply stay the computer: songs, settings and updates work on it.

On the Mac's inside disk `fortuan-system/install` only writes to the part named FORTUAN, and only while it is empty. It makes two parts of it (a
start part and Fortuan's own), and a third where it is 32 GB or more (`FORTUANSWAP`, 8 GB, exFAT, for copying songs between
macOS and Fortuan), by changing two or three lines of the disk's list of parts: FORTUAN's and empty ones. It refuses
when there is no such part, more than one, files in it, a Boot Camp disk, or a low battery. It never writes the Mac's own
start part (the Touch Bar chip's software lives in `EFI/APPLE/EMBEDDEDOS`), macOS, or the Mac's start settings: the system
mounts those settings read-only. It saves the list of parts first, compares all of it afterwards and puts the saved one
back if anything else came out different. It marks every part that stays before and after.

After that the Mac starts macOS as before. Fortuan starts with Option held, "EFI Boot"; with Control held while choosing,
it becomes the one that starts by itself. A stick with a newer system offers "Update" there, too (songs stay).
To take Fortuan away again, in macOS: Disk Utility, the inside disk, Partition, the minus button on each of its parts. It may
not show the small start part (its kind is EFI). Then in Terminal: `diskutil list internal`, find FORTUAN-START, Fortuan and
FORTUANSWAP, for each `sudo diskutil eraseVolume free free disk0sN` with its own number, never another one, and at last
`sudo diskutil apfs resizeContainer disk0s2 0` (disk0s2: macOS's own container in that list). Tried on disk images on a Mac
with macOS 15 (the list of parts is as before afterwards), not on the MacBook itself.

## Without a stick

`Fortuan-OS-MacBook.zip` is for the Mac app (`mac-app/`): macOS's own diskutil makes room and two FAT32 parts, `FORTUANMAC`
(2 GB) and `FORTUAN` (12 GB or more). The app unpacks the zip onto the first and writes `fortuan/first.txt`: one line, the
Partition UUID of the second. Started with Option, the system runs from the first part and moves into the second
(`fortuan-system/first`, `install first`): only that one, only on the same disk, only while it is empty. It changes the kind
and the name of these two in the list of parts, never where anything is. Stopped halfway, the next start does it again.

## Updates

Power button > More > Update Fortuan (`fortuan-system/update`, `update-ask`). It looks at the newest GitHub release only when
asked, never starts anything by itself, and works on the inside disk, an outside disk and the stick alike.

- The Fortuan inside the download has to be the one the release's name says.
- `Fortuan-OS-MacBook.img.xz` is downloaded to `data/update/` (it goes on where it stopped), compared with the checksum GitHub
  gives for it, unpacked, opened and looked through. Until here nothing of the system was touched.
- Two places, `a` and `b`: the new version goes into the one that does not run (its start line is taken away first and written
  last, every file is compared after copying). Songs, settings and plug-ins are in `data/`, which no update writes.
- Its start line has three tries (systemd-boot counts them in the file's name, `fortuan-b+3.conf`). `fortuan-good.service` keeps
  it once Fortuan ran for 45 seconds on the screen, and restarts otherwise (not while somebody plays, not when it was closed by hand; switched off early, the try is given back). After three tries the version before starts by
  itself, the new one is taken out, and the power button's menu says so.
- More > Previous Version goes back by hand. The start part written to is the one this start came from, never the Mac's own.

1.865 and older have no updater: start a newer stick and choose Update in its installer once. Songs and settings stay.

## On the release page

Every release brings its own Fortuan OS (Ilja, 27 December 2026). The publishing run (`native-ui.yml`) starts "Own system" on `main`
with the release's tag and its own run number, so exactly the published Linux package goes in. When every check has passed, about 15
minutes later, `Fortuan-OS-MacBook.img.xz` (also what installed copies fetch), `Fortuan-OS-MacBook.zip` (for the Mac app) and their
checksums are on the release, and the page's table is written again. Then the job "page" does what an installed copy does: it fetches
the new version from the public page and restarts into it. Until the image is there, an installed copy says that the version is out
but not yet for Fortuan OS. If a check fails, the release has no image: look why, then run it again by hand on `main` with
`release_tag` (a tag, or `latest`) and `app_run`. For a link that stays right use `releases/latest/download/Fortuan-OS-MacBook.img.xz`:
an older release goes away when a new one comes. It is a test
build: Ilja chose on 26 December 2026 to publish it before its first start on a real MacBook.

**Since 2 January 2027 GitLab does this** (`.gitlab/own-system.yml`, GitHub's machines are locked): after the Linux package is out,
and at every scheduled run, `release.py due` looks whether the newest release holds its own image; if not, the job makes it from
that release's Linux package, starts it in a virtual machine and puts it on the release. Until then the release carries the image of
the one before. `Fortuan-OS-MacBook.version` beside it says which version the image is ("1.874 sha256:..."), and an installed copy
reads it before it downloads anything. The checks that need a fast virtual machine (`install`, `update`, `files`, `web`) are not
part of that job: run `test/start_test.py` by hand after changing those parts. Check of the script: `test/release_test.py`.

It is made from Ubuntu's packages, changed, and is not Ubuntu nor approved by Canonical; it calls itself Fortuan OS.
Canonical's policy asks for more than another name (every package compiled again), which this is not: moving to Debian would settle that.

Sources and licences: Fortuan is GPL-3.0-or-later, this repository. Everything from Ubuntu is unchanged, its sources are at
snapshot.ubuntu.com at the moment in `versions.env`, and each package's licence is in the image under `/usr/share/doc`. The
drivers are davidjo/snd_hda_macbookpro (GPL-2.0), standardagents/t1bridge (MIT, its kernel modules GPL-2.0; `drivers/touchbar.patch` puts fingers and pictures on threads of
their own) and
ukbodypilot/applespi-haptic (GPL-2.0, changed by `drivers/trackpad.patch`), at the commits
in `versions.env`, built by `drivers/make.sh`. Nothing of Apple's or Broadcom's is in the image.

## What is in it

| Part | What |
|---|---|
| Base | Ubuntu 26.04 packages as they were at one fixed moment (`versions.env`), Ubuntu's own real-time kernel |
| Start | systemd-boot, the wave draws itself inside the logo and rows of signs light up with it, with faint lines at the bottom left that say what is being started (`starting`, pictures from `start/pictures.py`), then X with one window. Hold the space bar while starting for the start menu: Fortuan with the text of what happens while it starts, Fortuan with a simple picture (no graphics driver, for a screen that stays dark), and "Repair", a terminal |
| Disk | a start part (FAT) and one more part: `system/a.squashfs` (locked, never changed while running; `b` is the place for the next version) and `data/` (songs, settings, Wi-Fi, logs). Everything else a program writes is gone after switching off |
| Sound | the USB card is the default while it is plugged in, otherwise the computer's own; again whenever a card comes or goes (`sound`). The default always has a recording side too (the USB card's inputs, else the inside card's, else silence): a default that cannot be opened for recording counts as broken for many programs. Fortuan (since 1.863) follows the default by itself: pulled, it plays on the inside card within half a second, and back on the USB card when that returns. Fortuan is started only once the inside sound chip's card is there and the default is chosen. USB and sound interrupts at real-time priority 80, Fortuan's sound thread at 60 |
| Volume | every card has one, `Master` (`sound`; ALSA's softvol, unless the card has its own). The MacBook's own sound starts at -15 dB, never above -9 dB, whatever was left; a USB card starts where it was left. **The MacBook's chip has no volume in its Linux driver, its amplifiers run at full loudness, and macOS's filters for the small speakers are missing: 1.865 played everything at full loudness (27 December).** So the driver itself has a ceiling, 15 dB below full (`drivers/build.sh`), that no program can go round. Do not raise it without a crossover and a limiter |
| Equalizer | every output has one in front of its volume: `programs/fortuan-eq.c`, a part of ALSA (`libasound_module_pcm_fortuan.so`) that runs inside Fortuan's sound thread. Up to 32 bands, then a limiter that never lets anything over full scale. Settings: `data/eq/<card>`, one line a band (`fortuan-eq.h`), written as a new file and renamed; heard within a tenth of a second, faded so that nothing clicks. No file: the sound passes unchanged. **The MacBook's chip is played with four channels: bass to the woofers, highs to the tweeters (`split 2500`, a first guess, never heard yet), both alike while something is in the headphone socket.** A card that can't be opened this way plays without. Measured by `test/eq_test.py`. No window for it yet |
| Silence | Control + Option + M, the Mute key, or the power button and then Q; the same again brings the sound back. Works while Fortuan is busy (`fortuan-awake` reads the keyboard itself). The volume keys go in steps of 3 dB |
| Settings | Settings > System in Fortuan: trackpad and mouse speed, acceleration, scrolling, three fingers grab, keyboard, double letters, fans, time zone (`settings`, `fans`, `programs/fortuan-input.c` inside X). docs/native-ui/own-system-settings.md |
| No sleep | every way to sleep is masked, `nohibernate`, lid and power key do nothing by themselves |
| Forgotten | after 30 minutes without use the screen goes dark (`DARK_AFTER` in `data/settings.env`); sound and controllers go on. Playing or recording holds that back (Fortuan's `keepAwake`), a note or a knob brings the picture back. Dark and the battery at 4 %: it switches off cleanly. In use: never |
| Power button | a small window in Fortuan's look (`fortuan-power`): Restart, Restart in macOS (where there is one), Shut Down, below them Restart Fortuan (it saves, ends and starts again; ended hard after 10 s if it hangs), More, Cancel. More: Wi-Fi, Update Fortuan, Install Fortuan (from a stick), Stage Check, About, Previous Version. The same menu stands there when Fortuan was closed |
| Notice | a small pill in the top right corner, drawn by `fortuan-awake`, that clicks go through: the charger is out (in full for 10 s, then only the percent, until the charger is back), the battery is at 15 % or less (red), a USB sound card that was there is unplugged (red), the processor was slowed down by heat in the last half minute. Nothing else is ever shown there. The power button's menu has three lines: where the sound goes, battery, heat |
| Touch Bar | Fortuan draws it (docs/native-ui/touch-bar.md): Esc, Play, Record, the page that belongs to what is open (song, volumes, parts, device, presets, stage, notes), volume, screen light and key light (a touch is a step, hold and slide); with Fn buttons for Fortuan and, one touch on, F1 to F12. Before Fortuan is there and after it ended, T1Bridge's own keys stand there (`t1-touchbar.service`) |
| Trackpad | `trackpad`: the computer starts with the kernel's own driver, then the one that taps back and feels pressure takes its place, before Fortuan opens. It goes back by itself, and stays back, when keyboard and trackpad do not come up or a start ended without a touch (power button held). The start menu's simple picture never changes over. `/dev/fortuan-touch` gives Fortuan each finger's place and pressure and plays single taps (docs/native-ui/own-system-settings.md). Check: `test/trackpad_test.sh`. Never felt yet: its maker tried it only on the 12-inch MacBook |
| Wi-Fi, Bluetooth | off at every start until switched on in Settings > System > Wireless or the menu (`WIFI=on`, `BLUETOOTH=on` in `data/settings.env` keep them on): `radio` |
| Locked screen, pictures, film | `programs/fortuan-lock.c`, `programs/fortuan-shot.c` |
| Second screen | `screens`, `programs/fortuan-stage.c`: the same picture, a page for the stage, or dark |
| First start | Fortuan asks once with everything found and chosen; Start fresh puts every setting back, songs stay |
| All of these | [own-system-settings.md](../../docs/native-ui/own-system-settings.md) |
| Outputs, their equalizers and DIM | [own-system-outputs.md](../../docs/native-ui/own-system-outputs.md) |
| Desktops | the song, the Mixer over the whole screen, then every other program that fills the screen; three fingers sideways slide between them (four with `TOUCH_GRAB=on` in `data/settings.env`), or Command + left or right arrow. Fortuan does it itself (docs/native-ui/desktops.md) |
| Files | drives open by themselves (`drives`, started by udev; a Mac's newer drives through `programs/fortuan-apfs.c`, read only), never a part of the inside disk but the one shared with macOS. Sharing with another Mac's Finder and a phone page (`share`, `phone-page`) is off until it is switched on in Fortuan. Plug-ins: `plugins`. All of it: docs/native-ui/own-system-files.md |
| Web | Firefox, unchanged, fetched from Mozilla on the first press (`web-get`, never in the image), as a service of its own (`web`), with its own sound server that never holds a card; `programs/fortuan-web-window.c` cuts its corners. All of it: docs/native-ui/own-system-web.md |
| Stage check | two minutes beside the running Fortuan: how late a real-time thread wakes that wants to wake every millisecond, the hottest part, how often heat slowed the processor. In plain words, kept in `~/stage-check.txt` |
| Speed and heat | `fortuan-pace`: full speed from the first key, touch, note or played bar on (within some thousandths of a second), while Fortuan plays or records, and while anything works hard; 20 s after the last use the processor and the graphics clock may slow down. Before, every core was held at full speed from the start on. The MacBook's firmware allows its 45 W processor 100 W; here it gets the 45 W it was made for, 56 W for short work. The fans stay with the Mac's own chip. `PACE=full` in `data/settings.env`: always full speed, firmware's limits. `PACE=quiet`: 25 W, 35 W for short work, and the processor chooses its speed, also while playing, but never while Live is on (`systemctl restart fortuan-pace.service` takes a change over). Check: `sudo test/pace_test.py <fortuan-pace>`. How much cooler it is on a real MacBook: Fortuan's Help > Performance > Heat Test (docs/native-ui/benchmark.md) |
| Shortest way to the card | USB: Linux's driver keeps up to 18 ms of sound at the USB controller, behind the program's own buffer; `drivers/usb-queue.patch` limits that to 2 ms (`queue_us` in `etc/modprobe.d/fortuan.conf`, 0: as before). In the virtual machine with a 1 ms USB card, key to sound at 128 samples: 8.9 ms before, 5.6 ms now, every frame right, no dropouts. Not yet tried on a real card |
| The sound's own core | with 4 cores or more `fortuan-pace` keeps the last one ready while Fortuan is used: no deep sleep there, the sound card's and USB's interrupts and Fortuan's sound thread go to it, all others leave it. The first time Fortuan plays on a new system version it measures for a minute, in turns with and without, how late a thread wakes that is due every 32 samples (late: more than half of that); the core is only kept if it is not late more often and the longest wait gets shorter (`data/sound-lane`, shown by `report about`). `LANE=on` or `LANE=off` in `data/settings.env` decides it by hand. Fortuan's code that was used once stays in memory (`keepCode` in native/common/alsa.cpp), so the sound never waits for the stick |
| Session log | `~/session.log`: when the system started, with which sound card, and whenever Fortuan ended |
| MacBook | sound (CS8409, davidjo), Touch Bar (T1Bridge, standardagents), Wi-Fi (`wifi-file.sh`) |

`fortuan-system/report` writes what works on a computer to `data/report.json` 20 s after every start; nothing leaves the computer.

## What Fortuan has to do itself (not there yet)

- `FORTUAN_SYSTEM=1` in the environment says that it runs here: offer Switch off, Restart and Wi-Fi (`/usr/lib/fortuan-system/menu`), leave out sleep.
- Say on its own screen what the notice in the corner says now (battery low, sound card unplugged), in its own look.

## Not known until it runs on the MacBook

Speakers, Touch Bar, Wi-Fi, trackpad and keyboard, the lid, battery level, the picture on the Radeon, heat, and how small the
sound buffer can go. The drivers load on this kernel in the virtual machine, which has none of those parts. T1Bridge calls
the MacBookPro14,3 only partly confirmed. The camera and Touch ID are left out on purpose.

The Mac's start part holds the T1 chip's own software (`EFI/APPLE/EMBEDDEDOS`). Nothing may ever format it or write to it:
without it the Touch Bar stays dark in macOS too. The check of the installer compares it byte for byte.

Also not known: whether the Mac's own start chooser shows the stick and the installed start part (a virtual machine has
other firmware), and whether Disk Utility names and formats the new part exactly as the installer expects. If it does
not, the installer says so and changes nothing.
