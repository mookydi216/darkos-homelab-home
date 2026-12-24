#!/bin/sh
# Homelab Home in place of the console's menu:  sudo sh install.sh          (sudo sh install.sh remove  brings the old menu back)
# The console's own menu stays where it is, untouched.
[ "$(id -u)" = 0 ] || exec sudo sh "$0" "$@"
what="$1"; H="$(cd "$(dirname "$0")" && pwd)"; D=/home/ark/homelab-home; own=/usr/bin/emulationstation; drop=/etc/systemd/system/emulationstation.service.d
# Started from the menu itself? It restarts below and would take this script with it.
if [ "$what" != update ] && grep -q 'emulationstation' /proc/self/cgroup 2>/dev/null; then
  t=/tmp/homelab-home-install.$$; mkdir "$t" && cp -r "$H/." "$t/" && systemd-run --quiet --collect --unit=homelab-home-install /bin/sh -c 'sh "$0/install.sh" "$@"; rm -rf "$0"' "$t" "$@" && { echo "The menu restarts in a moment, then it is done."; exit 0; }
fi
tools="/opt/system/Tools"; [ -d "$tools" ] || tools=/opt/system
# "update": the new one is there the next time the menu starts, a game goes on
[ "$1" = update ] && [ ! -e "$drop/homelab-home.conf" ] && exit 0
restart() { [ "$what" = update ] && { systemctl daemon-reload; return 0; }; systemctl daemon-reload; [ "$(systemctl is-active emulationstation)" = active ] && systemctl restart emulationstation; return 0; }
if [ "$1" = remove ]; then
  rm -f "$drop/homelab-home.conf" "$tools/Homelab Home.sh"; restart; rm -rf "$D"
  echo "removed (your settings stay in ~/.config/homelab-home)"; exit 0
fi
[ "$(uname -m)" = aarch64 ] || { echo "this console is not 64 bit"; exit 1; }
[ -x "$own/emulationstation.sh" ] && [ -f /etc/systemd/system/emulationstation.service -o -f /lib/systemd/system/emulationstation.service ] || { echo "this console starts its menu in another way"; exit 1; }
if ! LD_PRELOAD= ldd "$H/bin/emulationstation" > /tmp/homelab-home.libs 2>&1 || grep -q 'not found' /tmp/homelab-home.libs; then
  echo "this console's system does not have what Homelab Home needs:"; grep 'not found' /tmp/homelab-home.libs; exit 1
fi
# the quick panel (Start + X, and most of the settings) comes along, unless a newer one is here
number() { v=$(cat "$1/VERSION" 2>/dev/null); echo "${v:-0}"; }
if [ "$what" != update ] && [ -f "$H/quickpanel/install.sh" ] && [ "$(number "$H/quickpanel")" -gt "$(number /home/ark/quickpanel)" ]; then
  echo "Installing the quick panel…"; sh "$H/quickpanel/install.sh" || echo "The quick panel does not run on this console. Homelab Home works without it."
fi
rm -rf "$D.new"; mkdir -p "$D.new" && cp -r "$H/." "$D.new/" && rm -rf "$D.new/quickpanel" || { rm -rf "$D.new"; echo "there is no room for the files"; exit 1; }
ln -sf "$own/emulationstation.sh" "$D.new/emulationstation.sh"
for f in "$own"/resources/*.ttf; do [ -e "$D.new/bin/resources/${f##*/}" ] || ln -s "$f" "$D.new/bin/resources/"; done
chmod 755 "$D.new/emulationstation" "$D.new/bin/emulationstation"; chown -Rh ark:ark "$D.new"
rm -rf "$D.old"; [ -d "$D" ] && mv "$D" "$D.old"; mv "$D.new" "$D" && rm -rf "$D.old"
mkdir -p "$drop"; cat > "$drop/homelab-home.conf" <<X
[Service]
ExecStart=
ExecStart=/bin/bash -c 'x=$D/emulationstation.sh; [ -x "\$\$x" ] && [ -x $D/emulationstation ] || x=$own/emulationstation.sh; exec "\$\$x"'
X
cp "$D/Homelab Home.sh" "$tools/Homelab Home.sh"; chmod 755 "$tools/Homelab Home.sh"
rm -f /tmp/homelab-home.tries; [ "$what" = update ] || rm -f /home/ark/.config/homelab-home/classic; restart; echo "Homelab Home is installed"
