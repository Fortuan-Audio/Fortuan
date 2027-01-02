# The bug watch

Ilja, 29 December 2026: Fortuan should find and fix its own bugs, learn from every mistake, compare pictures of the real app, never
force anybody to send anything, and cost little usage. So: **plain scripts watch all the time, for free. An AI only starts when a
script found something new.**

| Watches | When | Finds |
|---|---|---|
| Crash reports people chose to send, also sound gaps and slow pictures | every 3 hours | the same crash together, named, new or come back |
| Random clicks over the whole app, in a build that stops at any wrong use of memory | every night, a new seed | crashes nobody has had yet |
| Pictures of every window, menu and device at a retina screen's own pixels | every night | what looks different from the last approved set, reported once per published update; one change counts once, however many windows show it |
| Controls that are shown but cannot be clicked | the same run | something over them, or off the window |
| Straight edges beside the screen's pixels, at 1, 1.375, 1.85, 2 and 2.125 | the same run | a size that got more than 3 % more soft edges |

All of it is `.github/workflows/bug-watch.yml` on GitHub's free machines, with `tools/bugs/watch.mjs` and `pictures.py`.

**Since 2 January 2027** GitHub starts no jobs, so the random clicks and pictures run as the GitLab job `bugs` (3 seeds). It only
writes findings; the daily repair run starts it, takes the newest artifacts and makes the branches. Crash reports are read by the GitLab job
`reports`, which `tools/release-watch/conductor.py --start` runs every 6 hours, opening the branches itself.

**From finding to repair**
1. The script makes a branch `bug/<id>` with the finding: at most 2 waiting and 3 a day, the worst first. The rest waits.
2. One Claude run a day (the project's scheduled task "Bug watch: repair what was found") takes the oldest branch nobody was on yet,
   opens its pull request and follows [FIX.md](FIX.md): a test that shows the bug first, then the repair, then the lesson.
3. The repair goes out with the next update. A crash that comes back in a version with its repair opens again by itself.
4. Who sent the report is told by their own app, once: "Fixed: the crash you reported" (`native/app/res/fixed-reports.txt`).

**What it learned** is `ledger.json`: cause, test and lesson of every bug. The run reads the lessons before it starts, and
`watch.mjs check` refuses a repaired bug without a test. The tests run with every update, so a bug that was repaired once is watched for ever.

**Strangers write the reports.** Nothing they typed gets this far: the server leaves their words out, `clean()` keeps only words the
app itself has, and a crash counts only if its places have names in a build we released. This repository is public, so a finding
holds function names and steps, never who or what song.

GitHub's own clock is not relied on: the daily run starts the workflow by hand when none ran in the last 20 hours.

**Approve pictures:** run the workflow with `approve` ticked; that night's set becomes the reference. The picked design is compared with
the real app once, when it is built; after Ilja's yes the approved picture stands for it.

**Set up once** (secrets, never in a file): `WATCH_KEY` in the Cloudflare server and in GitLab's CI/CD variables (hidden), the same
random value; it can only read crash reports without people's words. `WATCH_URL` is in the workflow.
