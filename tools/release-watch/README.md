# An update every evening, and the watch over it

Ilja, 30 Dec 2026: every day with something new, an update is out between about 18:00 and 20:00 Belgian time, holding what
was done the day before (Ilja's working day ends about midday). Nobody should have to notice by hand that an update did not
arrive. The hours may move.

## The day

| Brussels | What happens |
|---|---|
| 12:23 | Cut-off. Everything handed over in the open joint file goes into today's update; it is joined, tested and started. |
| 16:37 | Check: is it publishing? Repair while there is still time. A part that would make the update late moves to tomorrow. |
| 19:41 | Check: out, complete, in the Store's queue? If not, repair, and tell Ilja what is late and why. |

A promised feature or hotfix comes first: it is never the part that moves to tomorrow without Ilja hearing of it.

## The watch (watch.py, `.github/workflows/release-watch.yml`)

Runs on GitHub twice an hour, also when no Claude session can run. It checks the Latest release as an installed copy sees it
(update list, both zips, checksums), the download page's files, Fortuan OS, the model downloads, the Store's last run, and
whether main carries a version that is not out. By itself it starts again: a download page or OS image that is missing, a
model that is gone, a failed Store run, and a publishing run for which GitHub found no machine. Everything else goes into
the issue "Update watch", which closes itself. It names the owner only when the day's update is not out by 20:00.

`python3 tools/release-watch/watch.py` looks without changing anything.

## Nothing waits (Ilja, 2 Jan 2027)

What is ready is released at once. `nothing_waits.py` (run by the watch) names each system that is built and not out,
and pull requests left untouched. A line from it is work to do now: publish that system alone, or merge that part.
The hours above are the latest time for a release, never a reason to hold one.

It also reads the newest GitLab run (`build_times.py`, alone with `-v` for every step in minutes): a job that failed or ran
out of time though the run says passed, a job close to its limit, one slower than usual, and one that spends its time
setting the machine up. A new build job prints `== name` before each step so this can see it.

**Moving a build to another machine:** first write down its time on the old one, the cores of both and the time limit of
the new one. Old minutes x old cores / new cores over two thirds of the limit: split it or cache it before the first run.

## Each system goes out by itself (1 Jan 2027)

`publish-mac` and `publish-win` in native-ui.yml each write their own update list on the release `update-lists` as soon as
their build passed. The release marked Latest, with the combined list that copies up to 1.871 read, follows once both are
out; the Linux packages when they are ready. A red Linux suite stops the next publishing (`tools/native-app/linux_gate.py`).
To take a bad build back, upload the previous list to `update-lists` again as well as re-marking the previous release.

## Traps already met

- Never re-run a native-ui run from before 1 Jan 2027: its release clean-up deletes `update-lists`.
- A merge that changes `.github/workflows` while a publishing run goes makes `gh release create` fail with 403.
- GitHub's Macs are sometimes not to be had; the Mac mini build goes through `tools/mac-gate`.

## Getting better

After a late or failed update, the repair also adds what would have caught or prevented it: a check in `watch.py` with a
test, or a line under "Traps already met".

## Real songs and the scoreboard (songs.py, GitLab job `songs`)

After each Linux release, and when the conductor asks: the songs named in SONGS (songs.py; today the three B1 songs) are rendered with the
real 421Thalamus and compared at every point of the mixer with the run of the version before (docs/sound-seal.md).
`songs-out/scoreboard.json` in the job's artifacts holds the release's numbers and the history of the earlier ones: delay,
processor time, memory and load time of each song; download size, start time, processor use and memory of the released
app. It fails when a song sounds different (old and new are in `songs-out/ab`, for Ilja's ears) or a number got clearly
worse (`WORSE` in songs.py). A change that was meant fails once: the next run compares with this one. Every run checks
itself with a track turned down by 0.2 dB. A public song is one line in SONGS. Ilja's own songs are the project's
"Secure Files" on GitLab (private; their sound is never kept in the artifacts).
