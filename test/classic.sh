#!/bin/bash
# classic.sh [KEYS…]   a picture of every classic window, to see that none of them keeps the old look (PC build)
cd "$(dirname "$0")/.."
for n in ${N:-collections screensaver slides videos theme emulators scraper input detect buttons meta gamescraper message popup text}; do
ENVX="HOMELAB_HOME=1 HOMELAB_SHOW=$n HOMELAB_QP=/w/test/qp/qp HOMELAB_RETRO=/w/test/out/retro" bash test/run.sh test/home 640x480 w900 "$@" shot:c_$n 2>&1 | grep -i gone; done
