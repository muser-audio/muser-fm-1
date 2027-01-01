#!/bin/sh
# ./build.sh            the firmware: the engine and the wavetables of firmware/tables.txt, no sounds (bank.sh): firmware/build/muser.fwsc
# ./build.sh --host     the simulator instead: firmware/build/host/muser_host
# YINSE_ROOT (../muser-yinse), JIELI_TOOLCHAIN, AC79_SDK, JIELI_DOCKER_IMAGE: see README.md
set -e
VERSION=0.3.0                                  # the identity is made of it (firmware/fm1.toml): a new one for each release
cd "$(dirname "$0")"
BASE=third_party/fm1-base
REV=30ec73719322a81822e74907e08712e9a22a92f3
[ -d $BASE ] || git clone --recursive https://github.com/charlesvestal/fm1-base $BASE
[ "$(git -C $BASE rev-parse HEAD)" = $REV ] || git -C $BASE checkout -q --recurse-submodules $REV
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/jieli-linux-toolchains-20260730.1}" AC79_SDK="${AC79_SDK:-$HOME/.jieli/ac79-sdk}"
uv run -q tools/yinse2c.py "${YINSE_ROOT:-../muser-yinse}" --tables $(grep -v '^#' firmware/tables.txt) > firmware/tables.tmp
grep TABLES_TAG firmware/tables.tmp > firmware/tables_tag.h
grep -v TABLES_TAG firmware/tables.tmp > firmware/tables.h
rm firmware/tables.tmp
build() { uv run -q --no-project --with pillow python $BASE/tools/build.py firmware "$@"; }
[ "$1" != --host ] || { build "$@"; exit; }
build --release $VERSION "$@"
mv firmware/build/muser-$VERSION.fwsc firmware/build/muser.fwsc
