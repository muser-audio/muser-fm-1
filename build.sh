#!/bin/sh
# ./build.sh [OWNER/NAME]          the firmware with that muser sound in it: firmware/build/muser.fwsc
# ./build.sh [OWNER/NAME] --host   the simulator instead: firmware/build/host/muser_host
# VOICES=3: at most so many notes at once
# YINSE_ROOT (../muser-yinse), JIELI_TOOLCHAIN, AC79_SDK, JIELI_DOCKER_IMAGE: see README.md
set -e
cd "$(dirname "$0")"
BASE=third_party/fm1-base
REV=30ec73719322a81822e74907e08712e9a22a92f3
[ -d $BASE ] || git clone --recursive https://github.com/charlesvestal/fm1-base $BASE
[ "$(git -C $BASE rev-parse HEAD)" = $REV ] || git -C $BASE checkout -q --recurse-submodules $REV
case "$1" in ''|--*) SOUND=cloudbeer/restless-bass ;; *) SOUND=$1; shift ;; esac
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/jieli-linux-toolchains-20260730.1}" AC79_SDK="${AC79_SDK:-$HOME/.jieli/ac79-sdk}"
uv run -q tools/yinse2c.py "${YINSE_ROOT:-../muser-yinse}" "$SOUND" > firmware/patch.tmp
mv firmware/patch.tmp firmware/patch.h
exec uv run -q --no-project --with pillow python $BASE/tools/build.py firmware "$@"
