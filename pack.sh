#!/bin/sh
# pack.sh FOLDER [folder with the quick panel]   everything a console needs, from the console build in out/arm
set -e; cd "$(dirname "$0")"; rm -rf "$1"; mkdir -p "$1/bin"
cp pack/emulationstation pack/install.sh "pack/Homelab Home.sh" "$1/"; cp out/arm/emulationstation "$1/bin/"; cp -r es/resources "$1/bin/resources"
rm "$1/bin/resources/DroidSansFallbackFull.ttf" "$1/bin/resources/NanumMyeongjo.ttf" # large, and in every console's own menu: install.sh links them
cp es/LICENSE.md es/CREDITS.md "$1/"; [ -z "$2" ] || cp -r "$2" "$1/quickpanel"
date -u +%Y%m%d%H%M > "$1/VERSION"; chmod 755 "$1/emulationstation" "$1/bin/emulationstation"
cd "$1"; find . -type f ! -name SHA256SUMS | sed 's|^\./||' | sort | tr '\n' '\0' | xargs -0 sha256sum > SHA256SUMS; du -sh . | cut -f1
