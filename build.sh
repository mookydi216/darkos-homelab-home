#!/bin/bash
# build.sh arm|pc   compiles the menu for the consoles or for a test on this PC; the program lands in out/
set -e
cd "$(dirname "$0")"; W=$1; mkdir -p "b/$W" out ccache
[ "$W" = arm ] && X="-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_C_COMPILER=/usr/bin/aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=/usr/bin/aarch64-linux-gnu-g++ -DCMAKE_LIBRARY_ARCHITECTURE=aarch64-linux-gnu -DCMAKE_LIBRARY_PATH=/usr/lib/aarch64-linux-gnu -DGLES=ON -DOPENGLES_gl_LIBRARY=/w/b/arm/stub/libEGL.so -DCMAKE_IGNORE_PATH=\"/usr/include/x86_64-linux-gnu;/usr/lib/x86_64-linux-gnu\"" || X="-DGL=ON"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/w -e CCACHE_DIR=/w/ccache -v "$PWD:/w" -w "/w/b/$W" home-build bash -c "
  # The consoles' libEGL.so is the driver itself (Mali) with all of OpenGL in it, and their own menu is linked to only that. The
  # general libGLESv1_CM.so.1 starts there too but answers nothing. So: an empty library with the driver's name to link against.
  if [ $W = arm ] && [ ! -f stub/libEGL.so ]; then
    mkdir -p stub; aarch64-linux-gnu-nm -D --defined-only /usr/lib/aarch64-linux-gnu/libGLESv1_CM.so | awk '\$2==\"T\"{print \"void \" \$3 \"(void){}\"}' > stub/gl.c
    aarch64-linux-gnu-gcc -shared -fPIC -Wl,-soname,libEGL.so -o stub/libEGL.so stub/gl.c
  fi
  [ -f Makefile ] || cmake /w/es -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DEXECUTABLE_OUTPUT_PATH=/w/out/$W -DCMAKE_RUNTIME_OUTPUT_DIRECTORY=/w/out/$W $X > cmake.log 2>&1 || { tail -30 cmake.log; exit 1; }
  make -j11 2>&1 | grep -E 'error|Error|undefined|\*\*\*|Built target' | head -40; exit \${PIPESTATUS[0]}"
