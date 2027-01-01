# muser-fm1

muser's wavetable synth on the M-VAVE FM-1: one sound from [muser-yinse](../muser-yinse) per firmware.

- `engine/`: the synth in C (single precision, no heap, no libm), after `muser-engine/src/yinse_synth.rs`
- `tools/yinse2c.py`: a sound as a C table. What the engine cannot play is an error, never left out quietly
- `firmware/`: the FM-1 app, on [fm1-base](https://github.com/charlesvestal/fm1-base) (fetched by `build.sh`, MPL-2.0)
- `tests/`: the same notes on muser and on the C engine, compared

## Build and check

    ./build.sh cloudbeer/restless-bass            # firmware/build/muser.fwsc
    ./build.sh cloudbeer/restless-bass --host     # the simulator
    firmware/build/host/muser_host firmware/tests/basic.txt firmware/build/host
    uv run tests/compare.py ../muser-yinse cloudbeer/restless-bass

Needs Docker, JieLi's Linux toolchain (`third_party/fm1-base/tools/get_toolchain.sh`) and three files of the AC79 SDK
(`third_party/fm1-base/bsp/tools/get_sdk.sh`). When gcr.io is out of reach, set `JIELI_DOCKER_IMAGE` to the same image on a mirror,
by the digest in fm1-base's `tools/toolchain.lock`.

## What the engine plays

2 wavetable oscillators (unison up to 4), sine sub, white noise, the clean filters (`lp12` `lp24` `hp12` `hp24` `bp12`
`notch`) with drive, 3 envelopes, 2 LFOs (`chaos` too), the modulation matrix, 4 macros, glide and legato, up to 6 voices.
Not yet: warp, FM / ring / sync, partials, samples, body, the other filters, layers, arpeggiator, effects.

## On the FM-1

K1..K4 turn the sound's macros, OCT- / OCT+ move the keys, MASTER is the volume. MIDI comes in over USB and the TRS jack:
notes, pitch bend (2 semitones), modulation wheel, channel pressure. CC 119 asks for the load: the answer is CC 119 (CPU, %)
and CC 118 (audio blocks that came too late since power-on).
