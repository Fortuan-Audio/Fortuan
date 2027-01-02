# GitLab release builds

Open [New pipeline](https://gitlab.com/fortuan/fortuan-app/-/pipelines/new) and choose a branch or tag.
Leave `SYSTEM=all` or select `mac`, `windows` or `linux`. The pipelines API and schedules
can set the same variable. Pushes and merge requests start nothing.

Releases start by themselves: a schedule on main (every half hour) runs the job `release-start`. When the version on
main has news lines and is not out, it starts the full build and numbers main for the next version
(tools/release-watch/release_start.py). A commit whose build failed is not built again; the next commit is.

GitLab hosts all three jobs. They fetch dependencies directly and need neither GitHub Actions
nor the Mac mini. Each job sets `GITHUB_RUN_NUMBER` to `2000 + CI_PIPELINE_IID`.
Use one pipeline for a release so every package has the same build number.

Download each successful job's artifacts within seven days. Check the version, build and
commit in `build-info.txt` before using `tools/native-app/hand_publish.py`.

| Job | Files | Publisher arguments |
| --- | --- | --- |
| mac | Universal update ZIP and macOS PKG | `--mac-zip`, `--mac-pkg` |
| windows | x64 update ZIP and Setup EXE | `--win-zip`, `--win-setup` |
| linux | AppImage, DEB and RPM in `dist/` | `--linux dist` |

Each app runs its self-test. Linux uses Ubuntu 22.04 (glibc 2.35) and checks the window
under Xvfb with Mesa. Windows and Mac test replacing an older copy from the ZIP.
Mac checks both architectures and the ad hoc signature. A missing Metal device gives
a warning. The jobs skip the long test suites and publish nothing.

`own-system` makes the Fortuan OS image of the newest release once its Linux package is out, and does nothing when the image
is there (tools/own-system/README.md, "On the release page"). It publishes by itself, like the three `publish-` jobs.

## The whole test suite on a branch of your own, before its merge
Push the branch to GitHub, `POST .../mirror/pull`, and when GitLab has it: `POST .../repository/branches?branch=check-tests-<name>&ref=<branch>`,
then `POST .../pipeline?ref=check-tests-<name>`. Only the job `tests` runs (16 processors). Delete that GitLab branch afterwards.
