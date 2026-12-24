#!/bin/bash
# the installer and the way back, in a pretend console
useradd -m ark; own=/usr/bin/emulationstation; mkdir -p $own/resources /opt/system/Tools /etc/systemd/system; echo x > $own/resources/NanumMyeongjo.ttf
cat > $own/emulationstation <<'X'
#!/bin/bash
echo "classic menu"; touch /tmp/end
X
cat > $own/emulationstation.sh <<'X'
#!/bin/bash
esdir="$(dirname $0)"
while true; do rm -f /tmp/es-restart; "$esdir/emulationstation" "$@"; ret=$?; [ -f /tmp/es-restart ] && continue; break; done; exit $ret
X
chmod +x $own/*; touch /etc/systemd/system/emulationstation.service
printf '#!/bin/sh\necho "systemctl $*" >> /tmp/ctl; [ "$1" = is-active ] && echo active; true\n' > /usr/local/bin/systemctl
printf '#!/bin/sh\necho aarch64\n' > /usr/local/bin/uname; printf '#!/bin/sh\necho "libc.so.6 => /lib"\n' > /usr/local/bin/ldd; chmod +x /usr/local/bin/*
cp -r /p /tmp/p; printf '#!/bin/bash\necho "home app $HOMELAB_HOME $(ls -L $(dirname $0)/resources | wc -l)"; exit $(cat /tmp/how)\n' > /tmp/p/bin/emulationstation
start() { eval "$(sed -n 's/^ExecStart=\(\/bin.*\)/\1/p' /etc/systemd/system/emulationstation.service.d/homelab-home.conf 2>/dev/null | sed "s/[$][$]/\$/g; s/^/runuser -u ark -- /" || true)"; }
echo "== install"; sh /tmp/p/install.sh; cat /etc/systemd/system/emulationstation.service.d/homelab-home.conf; find /home/ark/homelab-home -maxdepth 1 | xargs ls -ld | cut -c1-10,40-
echo 0 > /tmp/how; chmod 666 /tmp/how; echo "== normal"; start
echo 139 > /tmp/how; echo "== crashes"; start; cat /home/ark/.config/homelab-home/trouble.txt; echo "== later start, same day"; start
rm -f /tmp/homelab-home.tries; echo 0 > /tmp/how; k=/home/ark/.config/homelab-home/classic; runuser -u ark -- cp /proc/sys/kernel/random/boot_id $k; echo "== classic asked for"; start
echo old-boot > $k; echo "== switched off and on after that"; start; ls $k 2>&1
printf '2\nold-boot\n' > /tmp/homelab-home.tries; chown ark /tmp/homelab-home.tries; echo "== it crashed twice the day before"; start
runuser -u ark -- cp /proc/sys/kernel/random/boot_id $k
echo "== update"; sh /tmp/p/install.sh update; ls /home/ark/.config/homelab-home/classic; sh /tmp/p/install.sh; start; mv /home/ark/homelab-home /home/ark/gone; echo "== folder gone"; start; mv /home/ark/gone /home/ark/homelab-home
echo "== remove"; sh /home/ark/homelab-home/install.sh remove; ls /etc/systemd/system/emulationstation.service.d /opt/system/Tools /home/ark; sort /tmp/ctl | uniq -c
