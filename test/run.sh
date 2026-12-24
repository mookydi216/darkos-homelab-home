#!/bin/bash
# run.sh FOLDER WxH STEPS…   starts the PC build in a pretend console and does STEPS in it, one after the other:
#   key names (Up a Return 3 …), +a / -a press / let go, w500 wait 500 ms, shot:NAME take a picture (test/out/NAME.png)
cd "$(dirname "$0")/.."; F=$1 R=$2; shift 2; mkdir -p test/out
timeout 90 docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/w" -v "$PWD/$F/.emulationstation:/etc/emulationstation" -w /w -e HOME="/w/$F" -e ENVX="$ENVX" -v "$PWD/test/bin/retroarch:/usr/local/bin/retroarch:ro" home-build bash -c '
R=$1; shift; mkdir -p /tmp/x; export XDG_RUNTIME_DIR=/tmp/x LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy PATH=/w/test/bin:$PATH
Xvfb :7 -screen 0 ${R}x24 >/dev/null 2>&1 & sleep .6; export DISPLAY=:7
ln -sfn /w/es/resources /w/out/pc/resources
eval "export $ENVX _=1"
B=$(date +%s%N); /w/out/pc/emulationstation --windowed --resolution ${R%x*} ${R#*x} > /w/test/out/log.txt 2>&1 & E=$!
sleep 2.2
for s in "$@"; do case $s in
 shot:*) import -window root /w/test/out/${s#shot:}.png;;
 w[0-9]*) n=${s#w}; sleep $((n/1000)).$(printf %03d $((n%1000)));;
 +*) xdotool keydown ${s#+};; -*) xdotool keyup ${s#-};;
 cpu) a=$(cut -d" " -f14,15 /proc/$E/stat); sleep 2; b=$(cut -d" " -f14,15 /proc/$E/stat); set -- $a $b "$@"; echo "cpu: $(( ($3+$4-$1-$2)/2 ))%"; shift 4; grep VmRSS /proc/$E/status;;
 *) xdotool key --delay 60 $s; sleep .16;; esac; done
kill -0 $E 2>/dev/null && echo running || { wait $E; echo "GONE, code $?"; }
kill $E 2>/dev/null; wait $E 2>/dev/null; echo "end code $?"' _ "$R" "$@"
tail -3 "$F/.emulationstation/es_log.txt" 2>/dev/null | cut -c1-200
