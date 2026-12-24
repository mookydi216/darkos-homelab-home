# Homelab Home

![Home](docs/home.png)

A different main menu for [dArkOS](https://github.com/christianhaitian/dArkOS) handhelds, in the style of the Steam Deck. It replaces the EmulationStation screen you normally see, using the games, pictures and settings that are already on your card. The console starts with it every time. The original menu stays installed: you can open it from the settings, until the next start, or remove Homelab Home to have it back for good.

You need a 64 bit console with [dArkOS](https://github.com/christianhaitian/dArkOS) on it. For R36S consoles and their clones there is [dArkOSRE](https://github.com/southoz/dArkOSRE-R36), a version made for them. The older [ArkOS](https://github.com/christianhaitian/arkos/wiki), which dArkOS continues, is too old for this menu.

It runs on an R36H. Other screen sizes were only tried on a PC so far. If the menu crashes twice in a row, the original one starts by itself, so you can't lock yourself out.

## Installing

Download `install-homelab-home.sh` from the [latest release](../../releases/latest), put it in the `tools` folder of the SD card, turn on Wi-Fi and run it from Options > Tools. The menu restarts when it is done.

No internet on the console? Put `homelab-home-dArkOS.zip` in the same folder.

Over ssh:

    curl -fL https://github.com/mookydi216/darkos-homelab-home/releases/latest/download/install-homelab-home.sh | sudo bash

This also installs the [quick panel](https://github.com/mookydi216/darkos-quick-panel), the menu that opens over a running game with Start + X.

## Using it

![Library](docs/library.png)

L1 and R1 switch between the pages at the top. A starts a game, or continues from your last save state if there is one. Hold A to start from the beginning. Y opens the page of a game, X searches. In the library, hold L2 or R2 to jump through the alphabet.

![A game's page](docs/game.png)

A game's page has its video, its save states with pictures, and lets you change the cover or put the game in a collection.

![Settings](docs/settings.png)

Select opens the settings, which also include the ones from the original menu. Start opens the quick panel.

## PC games

![PC games](docs/pc.png)

This page only shows up if the console is connected to a [Homelab](https://github.com/mookydi216/Homelab) server. It lists the Steam games of the PC the server runs on, and the games the server downloaded. If [PortMaster](https://portmaster.games) has a port for one, the server puts your own game files where the port needs them and copies it to the console. The others can be streamed with Moonlight.

It doesn't download any games you don't have.

The games in all of these pictures are made up.

## Updating and removing

It checks for a new version here once a day. That can be turned off in Settings > Updates. A new version is used the next time the menu starts.

To get the original menu back for good:

    sudo sh /home/ark/homelab-home/install.sh remove

## Building

    docker build -t home-build docker
    ./build.sh arm
    ./release.sh out/release

To try it on a PC: `./build.sh pc`, then `DEMO_AT=/w/test/demo python3 test/demo.py test/demo` and `test/run.sh`.

This is a fork of [EmulationStation-fcamod](https://github.com/christianhaitian/EmulationStation-fcamod) (branch 351v), see `LICENSE.md` and `es/CREDITS.md`. The new code is in `es/es-app/src/home`. Scraping needs a key that only the original menu has, so that part still opens there.
