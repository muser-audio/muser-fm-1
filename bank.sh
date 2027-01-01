#!/bin/sh
# ./bank.sh [OWNER/NAME ...]          a bank with those muser sounds (none: firmware/sounds.txt): bank/sounds.bank
# ./bank.sh [OWNER/NAME ...] --send   and into the connected FM-1 with it, instead of the one there
# VOICES=3: at most so many notes at once. YINSE_ROOT: ../muser-yinse
set -e
cd "$(dirname "$0")"
SOUNDS= SEND=
for a; do case "$a" in --send) SEND=1 ;; *) SOUNDS="$SOUNDS $a" ;; esac; done
[ -n "$SOUNDS" ] || SOUNDS=$(grep -v '^#' firmware/sounds.txt)
ROOT="${YINSE_ROOT:-../muser-yinse}"
mkdir -p bank
uv run -q tools/yinse2c.py "$ROOT" --tables $(grep -v '^#' firmware/tables.txt) > bank/tables.h 2> /dev/null
uv run -q tools/yinse2c.py "$ROOT" $SOUNDS > bank/patch.h
cc -std=c99 -O1 -Wall -Wextra -Iengine -DPATCH_H='"../bank/patch.h"' -DTABLES_H='"../bank/tables.h"' tools/mkbank.c -o bank/mkbank
bank/mkbank > bank/sounds.tmp
mv bank/sounds.tmp bank/sounds.bank
[ -z "$SEND" ] || exec uv run -q --no-project --python 3.12 --with mido --with python-rtmidi python third_party/fm1-base/tools/fm1_companion.py put bank/sounds.bank
