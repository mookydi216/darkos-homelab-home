#!/bin/bash
# the single-file installers and the updates, in a pretend console with a pretend GitHub.   /rel/panel and /rel/home: from release.sh
useradd -m ark; own=/usr/bin/emulationstation; mkdir -p $own/resources /opt/system/Tools /etc/systemd/system /roms/tools /roms/ports /home/ark/.emulationstation
printf '#!/bin/bash\necho classic\n' > $own/emulationstation; cp $own/emulationstation $own/emulationstation.sh; chmod +x $own/*; touch /etc/systemd/system/emulationstation.service
echo '<?xml version="1.0"?>' > /home/ark/.emulationstation/es_settings.cfg
b=/usr/local/bin; printf '#!/bin/sh\necho "$*" >> /tmp/ctl; [ "$1" = is-active ] && echo active; true\n' > $b/systemctl
printf '#!/bin/sh\necho aarch64\n' > $b/uname; printf '#!/bin/sh\necho "libc.so.6 => /lib"\n' > $b/ldd
printf '#!/bin/sh\nexec "$@"\n' > $b/sudo
# GitHub: the download addresses of the installers, and the api for github.py
cp -r /rel /tmp/rel; cat > $b/curl <<'X'
#!/bin/bash
for a; do case $a in https://*) u=$a;; esac; [ "$p" = -o ] && o=$a; p=$a; done
echo "curl $u" >> /tmp/web; r=panel; [[ $u = */darkos-homelab-home/* ]] && r=home; cp "/tmp/rel/$r/${u##*/}" "$o"
X
chmod +x $b/*
cat > /tmp/web.py <<'X'
import http.server, json, os
class H(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): open("/tmp/web", "a").write(self.path + "\n")
    def do_GET(self):
        p = self.path.split("/")
        if p[1] != "repos": return super().do_GET()
        d = "home" if "home" in p[3] else "panel"
        if os.path.exists("/tmp/private"): return self.send_error(404)
        b = json.dumps({"assets": [{"name": n, "browser_download_url": f"http://127.0.0.1:99/{d}/{n}"} for n in os.listdir(f"/tmp/rel/{d}")]}).encode()
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
os.chdir("/tmp/rel"); http.server.HTTPServer(("127.0.0.1", 99), H).serve_forever()
X
python3 /tmp/web.py & export QP_GITHUB=http://127.0.0.1:99; sleep 1
# the real qp is for the consoles' processor
stub() { :; }
q=/home/ark/quickpanel; v() { echo "panel $(cat $q/VERSION 2>/dev/null) home $(cat /home/ark/homelab-home/VERSION 2>/dev/null)"; }
bump() { python3 - "$1" "$2" <<'X'   # bump panel|home VERSION: a newer release
import sys, zipfile, hashlib, io
d, v = sys.argv[1:]; f, z = (("quickpanel", "quickpanel-dArkOS.zip") if d == "panel" else ("homelab-home", "homelab-home-dArkOS.zip"))
p = f"/tmp/rel/{d}/{z}"; a = {i.filename: zipfile.ZipFile(p).read(i) for i in zipfile.ZipFile(p).infolist() if not i.is_dir()}
a[f + "/VERSION"] = (v + "\n").encode(); s = a[f + "/SHA256SUMS"].decode().splitlines()
a[f + "/SHA256SUMS"] = "".join((hashlib.sha256(a[f + "/VERSION"]).hexdigest() + "  VERSION" if l.split(maxsplit=1)[1] == "VERSION" else l) + "\n" for l in s).encode()
with zipfile.ZipFile(p, "w") as o: [o.writestr(k, b) for k, b in a.items()]
open(f"/tmp/rel/{d}/{f}.version", "w").write(v + "\n")
X
}
fake() { printf '#!/bin/sh\ntrue\n' > $q/qp; }
echo "== no internet"; mv /tmp/rel/panel /tmp/rel/x; cp /rel/panel/install-quick-panel.sh "/roms/tools/Install.sh"; sed -i 's/sleep [48]/true/' /roms/tools/Install.sh; bash /roms/tools/Install.sh; echo "code $?"; v; mv /tmp/rel/x /tmp/rel/panel
echo "== panel only"; bash /roms/tools/Install.sh 2>&1 | tail -4; v; ls $q
echo "== steam menu, brings nothing twice"; cp /rel/home/install-homelab-home.sh /tmp/i.sh; sed -i 's/sleep [48]/true/' /tmp/i.sh; bash /tmp/i.sh 2>&1 | tail -4; v; ls /home/ark/homelab-home /opt/system/Tools
echo "== everything gone, then the steam menu alone brings the panel"; rm -rf $q /home/ark/homelab-home; bash < /tmp/i.sh 2>&1 | tail -4; v
echo "== nothing new"; touch /dev/shm/quickpanel.look; rm -f /tmp/web; sh $q/update.sh; echo "code $?"; cat /tmp/web; python3 $q/github.py check
echo "== asked today already"; rm -f /tmp/web; sh $q/update.sh; echo "code $?, asked: $(cat /tmp/web 2>/dev/null | wc -l)"
echo "== both newer"; bump panel 209901010101; bump home 209901010102; python3 $q/github.py check; touch /dev/shm/quickpanel.look; sh $q/update.sh; echo "code $?"; v; ls -d /home/ark/homelab-home/quickpanel $q/home 2>&1; cat /etc/systemd/system/emulationstation.service.d/homelab-home.conf | tail -1 | cut -c1-60
echo "== damaged package"; bump panel 209902010101; python3 - <<'X'
import zipfile
p="/tmp/rel/panel/quickpanel-dArkOS.zip"; a={i.filename: zipfile.ZipFile(p).read(i) for i in zipfile.ZipFile(p).infolist()}; a["quickpanel/install.sh"]=b"bad"
with zipfile.ZipFile(p,"w") as o: [o.writestr(k,b) for k,b in a.items()]
X
touch /dev/shm/quickpanel.look; sh $q/update.sh; echo "code $?"; v
echo "== switched off"; mkdir -p /home/ark/.config/quickpanel; echo autoupdate=0 > /home/ark/.config/quickpanel/conf; rm -f /var/tmp/quickpanel-github/asked.* /tmp/web; sh $q/update.sh; echo "code $?, asked: $(cat /tmp/web 2>/dev/null | wc -l)"
echo "== still private"; touch /tmp/private; python3 $q/github.py check; rm /tmp/private
echo "== back"; sh $q/home.sh remove; sh $q/home.sh install; v; sh /home/ark/homelab-home/install.sh remove; sh $q/install.sh remove | tail -1; ls /home/ark /opt/system/Tools /etc/systemd/system
