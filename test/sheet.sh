#!/bin/bash
# sheet.sh OUT NAME…  several pictures next to each other
cd "$(dirname "$0")/out"; O=$1; shift; docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/w" -w /w home-build montage -label "" $(printf '%s.png ' "$@") -tile 2x -geometry +8+8 -background '#ddd' $O.png
