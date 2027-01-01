# muser-fm1

muser's wavetable synth on the M-VAVE FM-1: sounds from [muser-yinse](../muser-yinse), 53 in one firmware (`firmware/sounds.txt`).

- `engine/`: the synth in C (single precision, no heap, no libm), after `muser-engine/src/yinse_synth.rs`
- `tools/yinse2c.py`: sounds as C tables. What the engine cannot play is an error, never left out quietly
- `firmware/`: the FM-1 app, on [fm1-base](https://github.com/charlesvestal/fm1-base) (fetched by `build.sh`, MPL-2.0)
- `tests/`: the same notes on muser and on the C engine, compared

## Build and check

    ./build.sh                                    # the sounds of firmware/sounds.txt: firmware/build/muser.fwsc
    ./build.sh cloudbeer/restless-bass cloudbeer/arp-pluck --host     # the simulator
    firmware/build/host/muser_host firmware/tests/basic.txt firmware/build/host
    uv run tests/compare.py ../muser-yinse cloudbeer/restless-bass

Needs Docker, JieLi's Linux toolchain (`third_party/fm1-base/tools/get_toolchain.sh`) and three files of the AC79 SDK
(`third_party/fm1-base/bsp/tools/get_sdk.sh`). When gcr.io is out of reach, set `JIELI_DOCKER_IMAGE` to the same image on a mirror,
by the digest in fm1-base's `tools/toolchain.lock`.

## What the engine plays

4 wavetable oscillators (unison up to 7; FM, ring, AM and sync between them; the `sync` and `squeeze` warps), sine sub, white
and pink noise, the clean filters (`lp12` `lp24` `hp12` `hp24` `bp12` `notch`) with drive, 3 envelopes, 6 LFOs (`chaos` and drawn
ones too), the modulation matrix, 4 macros, glide and legato, delay, reverb, chorus, a send to an aux reverb, up to 6 voices.
Not yet: several layers, partials, body, join, drift, samples, the other warps and filters, `wander` and `step` LFOs, arpeggiator,
the other effects. Beats are turned into seconds at 120 BPM. 61 of muser-yinse's 129 synth sounds convert.

The voices are shared out over the chip's two cores; if the
second one fails, the first does it all until power-off. `cloudbeer/pluck` (4 waves and a stereo filter a voice) takes
12 % with no note, 27 % with 2, 43 % with 4 and 58 % with 6, and 10 %
more with delay and reverb on (`uv run tests/load.py 6`).

## On the FM-1

PRESET picks the sound (so does a MIDI program change), K1..K4 turn its macros, ALGO its delay and SELECT its reverb (every sound
has both, at 0 if it does not ask for them), OCT- / OCT+ move the keys, MASTER is the volume. MIDI comes in over USB and the TRS jack:
notes, pitch bend (2 semitones), modulation wheel, channel pressure, CC 94 (delay) and CC 91 (reverb). CC 119 asks for the load: the answer is CC 119 (CPU, %)
and CC 118 (audio blocks that came too late since power-on).

The app has room for about 568 KB. Wavetables take most of it (31 KB a frame) and sounds share them: with its table there
already, one more sound is about 1 KB.
