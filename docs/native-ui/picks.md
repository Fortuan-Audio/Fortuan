# Picks

Settings > Developer > Picks (`rest/picks_page.cpp`): every pick still open, with a count, "New" and a tick. Newest presets
are a sound round of only the latest release's presets (`rest/newest_sounds.inc`; replace the list each release that adds
sounds). Rounds play every sound at the same loudness.

## Picks send themselves (`rest/pick_send.cpp`)

What is picked in Fortuan waits in `pick-send.json` in the settings folder and, after a quiet minute, goes in one POST to a
Claude routine's fire address. Each message starts one Claude session.

- Key: on the routine's page at claude.ai/code/routines, add an API trigger and make a token. Paste "trig_… sk-ant-…" into
  the field on the Picks page. The key is kept in the Keychain, never in a file or this repository.
- On only where a key or Fortuan Link is. Everywhere else it does nothing.
- Nothing shows while it works. A notification that stays says why a pick will not arrive: no key, key refused, no
  connection, limit reached, or Fortuan Link off (phone picks reach Fortuan through Link only).
- Lab picks made in Fortuan may also be sent by Link: the reader takes each pick once.
- Not proven against the real server yet: tests use a stand-in.
