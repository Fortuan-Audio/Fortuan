#!/bin/sh
# Installs Fortuan on a Mac or on Linux:
#   curl -fsSL https://github.com/Fortuan421/Fortuan/releases/latest/download/install.sh | sh
# A file the Terminal fetches carries no "from the internet" mark, so macOS does not stop it. Its checksum is checked
# instead. fill_lines.py writes the @...@ values for each release.
set -eu
TAG=@TAG@
VERSION=@VERSION@
SUM_MAC=@SUM_MAC@
MAC_URL=@MAC_URL@
SUM_DEB=@SUM_DEB@
SUM_RPM=@SUM_RPM@
SUM_IMG=@SUM_IMG@
FROM=${FORTUAN_FROM:-https://github.com/@REPO@/releases/download/$TAG}

say() { printf '%s\n' "$*"; }
stop() { printf '%s\n' "$*" >&2; exit 1; }

# everything is in here, so a download of this script that breaks off does nothing
main() {
  W=$(mktemp -d)
  trap 'rm -rf "$W"' EXIT
  case "$(uname -s)" in
    Darwin) mac ;;
    Linux) linux ;;
    *) stop "Fortuan runs on Mac, Windows and Linux." ;;
  esac
}

fetch() { # name, checksum, address when it is not on the release's own page
  [ -n "$2" ] || stop "This release has no $1."
  url=$FROM/$1
  if [ -n "${3:-}" ] && [ -z "${FORTUAN_FROM:-}" ]; then url=$3; fi
  say "Downloading Fortuan $VERSION"
  curl -fL --progress-bar -o "$W/$1" "$url" || stop "The download did not work. Nothing was changed."
  if command -v sha256sum > /dev/null 2>&1; then got=$(sha256sum "$W/$1"); else got=$(shasum -a 256 "$W/$1"); fi
  [ "${got%% *}" = "$2" ] || stop "The download is damaged. Nothing was changed."
}

mac() {
  name="Fortuan Native.app"
  # a release may carry the Mac build of an earlier version along: say the version of the file itself
  case $MAC_URL in */Fortuan-Native-*-build*) VERSION=${MAC_URL##*/Fortuan-Native-}; VERSION=${VERSION%%-build*} ;; esac
  fetch Fortuan-Native-mac-universal.zip "$SUM_MAC" "$MAC_URL"
  ditto -x -k "$W/Fortuan-Native-mac-universal.zip" "$W/new"
  codesign --verify --deep --strict "$W/new/$name" || stop "The download is damaged. Nothing was changed."
  to=/Applications
  [ -w "$to" ] || { to="$HOME/Applications"; mkdir -p "$to"; }
  if pgrep -f "$to/$name/Contents/MacOS/" > /dev/null; then stop "Fortuan is open. Close it and run the line again."; fi
  # the old copy goes only after the new one is in place
  ditto "$W/new/$name" "$to/.$name.new"
  rm -rf "$W/old"
  if [ -e "$to/$name" ]; then mv "$to/$name" "$W/old"; fi
  mv "$to/.$name.new" "$to/$name" || { [ -e "$W/old" ] && mv "$W/old" "$to/$name"; stop "Fortuan could not be put into $to."; }
  say "Fortuan $VERSION is in $to."
  [ -n "${NO_OPEN:-}" ] || open "$to/$name"
}

root() { if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi; }

linux() {
  [ "$(uname -m)" = x86_64 ] || stop "Fortuan for Linux needs a 64-bit PC (x86_64)."
  if command -v apt-get > /dev/null 2>&1; then
    fetch Fortuan-Linux.deb "$SUM_DEB"
    chmod 755 "$W"
    root apt-get install -y "$W/Fortuan-Linux.deb"
  elif command -v dnf > /dev/null 2>&1; then
    fetch Fortuan-Linux.rpm "$SUM_RPM"
    root dnf install -y "$W/Fortuan-Linux.rpm"
  elif command -v zypper > /dev/null 2>&1; then
    fetch Fortuan-Linux.rpm "$SUM_RPM"
    root zypper --non-interactive install --allow-unsigned-rpm "$W/Fortuan-Linux.rpm"
  else
    fetch Fortuan-Linux.AppImage "$SUM_IMG"
    mkdir -p "$HOME/.local/bin"
    chmod +x "$W/Fortuan-Linux.AppImage"
    mv "$W/Fortuan-Linux.AppImage" "$HOME/.local/bin/fortuan"
    say "Fortuan $VERSION is in ~/.local/bin/fortuan."
    return
  fi
  say "Fortuan $VERSION is installed. It is with your apps."
}

main
