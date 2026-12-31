FROM debian:trixie-slim
RUN dpkg --add-architecture arm64 && apt-get update && apt-get install -y --no-install-recommends \
  cmake make ccache git pkg-config g++ crossbuild-essential-arm64 rapidjson-dev \
  xvfb xauth x11-apps imagemagick xdotool vlc-plugin-base libgl1-mesa-dri ffmpeg gettext \
  libfreeimage-dev libfreetype-dev libsdl2-dev libsdl2-mixer-dev libcurl4-openssl-dev libvlc-dev libasound2-dev libgl-dev libgles-dev libegl-dev libdrm-dev libevdev-dev \
  libfreeimage-dev:arm64 libfreetype-dev:arm64 libsdl2-dev:arm64 libsdl2-mixer-dev:arm64 libcurl4-openssl-dev:arm64 libvlc-dev:arm64 libasound2-dev:arm64 libgl-dev:arm64 libgles-dev:arm64 libegl-dev:arm64 libdrm-dev:arm64 libevdev-dev:arm64
