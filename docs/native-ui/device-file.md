# The device file (.421d)

One file with everything a device built in the Grid needs. JSON, data only: it is never run as a program. Written by
`deviceText`, read by `deviceFrom` (native/app/devices/grid_front.cpp), at most 48 MB.

| Key | What |
|---|---|
| `fortuan` | always `"device"` |
| `v` | the version of this format: 1 |
| `kind` | `instrument`, `effect` or `notes` |
| `name`, `maker`, `text` | for a page of devices, without looking into the patch |
| `license` | `CC-BY-4.0`, `CC-BY-SA-4.0` or `CC0-1.0`; everybody may look inside and remix |
| `from` | what it was made from, `{name, maker}`, the first one first; never shortened at the first |
| `demo` | ten seconds of its sound, FLAC 16 bit, base64 |
| `g` | the patch: `mods`, `cables`, `front` (name, colour, dials, `pic`, `photo` as JPEG, `scr`), `look` |
| `sounds` | the sounds its Sample modules play, FLAC 24 bit, base64, by id |

Reading takes nothing on trust: at most 128 modules and 512 cables, texts cut to length (`cleanFront`), a photo that is not
a picture is dropped, unknown keys of the front are dropped, unknown modules stay in the song and are silent.

**Whose it is** (`claim`, `isTheirs` in grid_share.cpp): an opened device stays its maker's until a module, a cable or a dial
that is not on its front changes. Then it is a remix: the new maker's name on it, the earlier ones in `from`.

**An instrument with note steps**: a `g` of kind `instrument` may hold note modules (`nin` ... `nout`) beside its sound. They work
only when cables lead from `nin` to `nout`. An app from before the Device Workshop opens such a file and plays its sound without them.
See device-workshop.md.
