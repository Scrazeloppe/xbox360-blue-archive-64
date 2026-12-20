#!/bin/bash
# Runs every step: fetch and patch the sources, build the toolchain, xsdk, the libraries, the game and the
# player download. Everything goes under $WORK (default ~/sm64coopdx-360).
set -e
D="$(dirname "$0")"
bash "$D/01-fetch.sh"
bash "$D/02-toolchain.sh"
bash "$D/03-xsdk.sh"
bash "$D/04-libs.sh"
bash "$D/05-game.sh"
bash "$D/06-package.sh"
