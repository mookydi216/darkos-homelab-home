#!/bin/sh
# release.sh <folder> [quickpanel-dArkOS.zip]   the files of a GitHub release, from the console build in out/arm
# The quick panel comes from its own project's newest release, unless its package is given.
set -e; cd "$(dirname "$0")"; mkdir -p "$1"; O="$(cd "$1" && pwd)"; t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
if [ -n "$2" ]; then cp "$2" "$t/p.zip"; else curl -fL -o "$t/p.zip" https://github.com/mookydi216/darkos-quick-panel/releases/latest/download/quickpanel-dArkOS.zip; fi
python3 -m zipfile -e "$t/p.zip" "$t"; rm -rf "$O"/homelab-home* "$O/install-homelab-home.sh"; sh ./pack.sh "$O/homelab-home" "$t/quickpanel"
(cd "$O" && python3 -m zipfile -c homelab-home-dArkOS.zip homelab-home); cp "$O/homelab-home/VERSION" "$O/homelab-home.version"
cp pack/install-homelab-home.sh "$O/"; rm -rf "$O/homelab-home"; ls -l "$O"
