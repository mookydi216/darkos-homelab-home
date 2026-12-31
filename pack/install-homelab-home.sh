#!/bin/bash
# Installs Homelab Home and the quick panel it works with. Two ways to start it:
#   - without a computer: put this file into the "tools" folder of the SD card and start it from Options, Tools
#   - over ssh:           curl -fL https://github.com/mookydi216/darkos-homelab-home/releases/latest/download/install-homelab-home.sh | sudo bash
# It downloads the newest release from GitHub. Without internet: put the package (the zip, or its folder) beside this file.
name="Homelab Home"; folder=homelab-home; zip=homelab-home-dArkOS.zip
from="https://github.com/mookydi216/darkos-homelab-home/releases/latest/download/$zip"
if [ "$(id -u)" != 0 ]; then exec sudo bash "$0" "$@"; fi
[ -t 1 ] || [ ! -w /dev/tty1 ] || exec > /dev/tty1 2>&1   # started from the menu: write on the screen
stop() { echo; echo "$1"; echo "Nothing was changed."; sleep 8; exit 1; }
[ "$(uname -m)" = aarch64 ] || stop "$name needs a 64 bit console with dArkOS or ArkOS."
here=""; [ -f "$0" ] && here="$(cd "$(dirname "$0")" && pwd)"
t="$(mktemp -d /var/tmp/install.XXXXXX)" || stop "There is no room on the console."
trap 'rm -rf "$t"' EXIT
at=""
for d in ${here:+"$here" "$here/.."}; do
  [ -f "$d/$folder/install.sh" ] && { at="$d/$folder"; break; }
  [ -f "$d/$zip" ] && { cp "$d/$zip" "$t/p.zip"; break; }
done
if [ -z "$at" ]; then
  if [ ! -f "$t/p.zip" ]; then
    echo "Downloading $name…"
    curl -fL --retry 2 --connect-timeout 15 -o "$t/p.zip" "$from" || stop "The download did not work. Is Wi-Fi on?"
  fi
  python3 -m zipfile -e "$t/p.zip" "$t" 2>/dev/null || stop "The package is damaged."
  at="$t/$folder"
fi
(cd "$at" 2>/dev/null && sha256sum -c --quiet SHA256SUMS) || stop "The package is not complete."
echo "Installing $name…"
sh "$at/install.sh" "$@"; end=$?
sleep 4; exit $end
