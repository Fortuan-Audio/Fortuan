# Publishing by hand (GitHub Actions locked)

`tools/native-app/hand_publish.py` publishes build outputs that may come from different machines. It only shows its plan unless `--publish` is given.

    python3 tools/native-app/hand_publish.py --version 1.873 --build 2000 --sha <commit built> \
        --notes native/app/res/update-notes.txt --mac-zip Fortuan-Native-mac-universal.zip --mac-pkg Fortuan-macOS.pkg

- Also `--win-zip`, `--win-setup`, `--linux <folder>`, and `--server root@<download server>` to copy to downloads.fortuan421.com at once (otherwise within the hour).
- The build number is above 1899 and never below what is already out. Use the same version and build for every system of one commit.
- The Mac zip must be universal (Apple Silicon and Intel). The installer comes from `tools/native-app/mac/make_pkg.sh`.
- Latest, which installed copies up to 1.871 read, moves only when Mac and Windows are both out. A copy that reads its own system's list (PR 2089) gets that system at once.
- Installers and packages not given are copied from the release before, so no download link breaks; they are then still the old version.
- Nothing is deleted. Run the same command again after an interruption. One publisher at a time.
- Tests: `python3 -B tools/native-app/test_hand_publish.py`.

With `--linux <folder>`, the AppImage in it also goes into the list, so Linux copies update themselves.
