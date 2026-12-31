#!/bin/bash
# In the classic menu, under Options, Tools: back to Homelab Home
rm -f "$HOME/.config/homelab-home/classic" /tmp/homelab-home.tries
sudo systemd-run --quiet --collect /bin/systemctl restart emulationstation
