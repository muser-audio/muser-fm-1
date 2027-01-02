# muser-fm-1

muser's synth on the M-VAVE FM-1, with a library of sounds that keeps growing, over 360 now: synths, pianos, guitars, harps, gamelan, winds, strings, choirs, organs, drum kits.
Each is an instrument and its picture, plugged in and out from a web page.
The library has no limit; the FM-1 holds what you pick from it, up to 128 sounds in 276 KB (a synth sound 1 to 2 KB, a measured instrument mostly 5 to 20, more if it brings a wavetable of its own).
The sounds come from [muser-yinse](https://github.com/muser-audio/muser-yinse); the scripts expect it beside this repository (or `YINSE_ROOT`).
The firmware is the engine; the sounds are a file beside it in the flash, replaced over USB without touching the firmware.

- `engine/`: the synth in C (single precision, no heap, no libm), after `muser-engine/src/yinse_synth.rs`
- `tools/yinse2c.py`: sounds as C tables, `tools/mkbank.c`: those as a bank file. What the engine cannot play is an error, never left out quietly
- `firmware/`: the FM-1 app, on [fm1-base](https://github.com/charlesvestal/fm1-base) (fetched by `build.sh`, MPL-2.0)
- `tests/`: the same notes on muser and on the C engine, compared (`compare.py` synth sounds, `measured.py` measured instruments)

## Build and check

    ./build.sh                                    # the firmware: firmware/build/muser.fwsc (the version is in build.sh)
    ./bank.sh                                     # the sounds of firmware/sounds.txt: bank/sounds.bank
    ./bank.sh cloudbeer/fractal-pad --send        # only this one, and into the connected FM-1 (the sound stops meanwhile)
    uv run tests/compare.py ../muser-yinse cloudbeer/restless-bass       # the engine against muser
    cc -std=c99 -fsanitize=address,undefined -Iengine tests/bank.c engine/msart.c -o bank/test && bank/test bank/sounds.bank
    cc -std=c99 -fsanitize=address,undefined -Iengine tests/play.c engine/msart.c -o bank/play && bank/play bank/sounds.bank
    cc -std=c99 -O2 -Iengine tests/bend.c -lm -o bank/bend && find bank/library -name '*.bank' | xargs -n 1 bank/bend      # after site.py: every measured sound, bent

`tests/bank_sim.py` says how to run the firmware in the simulator (`firmware/tests/buttons.txt`: the buttons, `loop.txt`: the loop; `tests/song_sim.py`, then `bun test`: loops read by a computer and made into MIDI files). The firmware needs Docker, JieLi's Linux toolchain (`third_party/fm1-base/tools/get_toolchain.sh`) and three files of the AC79 SDK
(`third_party/fm1-base/bsp/tools/get_sdk.sh`). When gcr.io is out of reach, set `JIELI_DOCKER_IMAGE` to the same image on a mirror,
by the digest in fm1-base's `tools/toolchain.lock`.

## The page

**https://fm-1.abig.fun** installs the engine and manages the sounds: connect the FM-1 over USB, plug sounds in and out, sync. It needs Chrome or Edge
(Web MIDI). Once allowed, it connects by itself. Sets of sounds can be kept by name, in the browser. It reads the bank in the FM-1, builds the new one from the library's pieces (`web/bank.js`) and writes it whole, in 8 seconds.

    ./build.sh && uv run tools/site.py            # site/: plain files, any https host can serve them
    tools/publish.sh                              # site/ to GitHub Pages (the branch gh-pages)
    python3 tools/serve.py                        # http://127.0.0.1:8791, on this computer only; --sim: with the simulator for an FM-1
    ./bank.sh && bun test ./tests/bank.test.js

Its library is `firmware/sounds.txt` (also the starter set) and `firmware/library.txt`: a new sound is a line there, and needs no new engine if this one can play it. A sound
without a picture has a figure made from its name. Drum kits are measured as they are first built: that needs `muser` itself, and some minutes.

## Install, and leave again

Install it from the page above, or `muser-X.Y.Z.fwsc` of a release with any FM-1 installer, then plug sounds in on the page: the engine comes without.
To leave, install any other firmware from its own page, or the official one from [the Firmware Hub](https://thefirmwarehub.com/#official).
Another firmware may overwrite the sounds and what SAVE kept. muser-fm-1 does not read other firmwares' projects or sounds.

## The pictures

A sound can have a picture that lives from what is played: `art/OWNER/NAME.json`, 0.2 to 8 KB in the bank. It is data only: one of
six scenes of the engine (`water`, `grow`, `spark`, `road`, `bars`, `pulse`: `engine/msart.c`), 16 colours, settings, what the knobs do to them, and little
pixel drawings. `tools/art.py` says what is in the file. The FM-1 draws it at 120 x 120 pixels, twice as large, 30 times a second;
a sound without one has the bars.
Measured instruments share figures with faces: `art/figures.txt` puts each of `art/figures/` into one of the places of `art/places.json`. `tools/show.c` makes a film of one on the computer, `firmware/tests/art.txt` tests them in the simulator.

## What the engine plays

4 wavetable oscillators (unison up to 7; FM, ring, AM and sync between them; the `sync` and `squeeze` warps), sine sub, white
and pink noise, the clean filters (`lp12` `lp24` `hp12` `hp24` `bp12` `notch`) with drive, 3 envelopes, 6 LFOs (`chaos` and drawn
ones too), the modulation matrix, 4 macros, glide and legato, delay, reverb, chorus, a send to an aux reverb, up to 6 voices.
Not yet: body, join, drift, samples, the other warps and filters, `step` LFOs, arpeggiator, the other effects. Beats are turned into seconds at 120 BPM.

It sings, too: a sound can have up to 8 filters after all its notes (`eq`: lowpass, highpass, peak) that the macros move like a mouth, 5 envelopes,
`wander` LFOs, and up to 4 layers of the same build, each a singer with a throat and a place of its own. `cloudbeer/bel-canto-woman` and `-man` are soloists (one note,
legato), `-sopranos` `-altos` `-tenors` `-basses` are four singers on every note, up to 4 notes. Their macros are OPEN and FRONT (the vowel: ah, oo, oh, eh, ee), OPERA and BREATH.
Such a sound is not oversampled, so it has no drive, warp or FM. The chip is at 14 % with a soloist, and with a choir at 26 % for one note and 63 % for four, 10 % more with delay and reverb on.

It also plays measured instruments (up to 40 partials a note, each with its own fade, and noise in octave bands, at 3 velocities; `engine/msmodal.h`), no samples:

- struck and plucked (`muser-yinse-modal`): `strike/grand-piano` is a Yamaha C5 in 30 pitches, 13 KB. Macros: TONE, LENGTH, HAMMER (the noise of it) and
  RING (up: the dampers stay off the strings, as with the pedal)
- blown, bowed, sung (`muser-yinse-held`, `tools/held.py`): the partials stay while the key is down, and the breath or the bow is the noise. Macros: TONE, VIBRATO, BREATH, RING.
  Those that play one note at a time in muser do here too, legato
- drums (`muser-yinse-kit` and `-drum`, `tools/kit.py`): each key has its own piece, a hat closes the open one. Keys as in muser-yinse, mostly General MIDI's (36 the kick): OCT- to get there

They are near, not the same: on average 2 dB from muser in third octaves for the struck ones, 2 to 5 for the held ones, 1 to 6 for drums, whose noise has one level an octave.
Their licences are of many kinds (CC0, CC BY, CC BY-SA, MIT, Apache, Artistic): the page's [licences.txt](https://fm-1.abig.fun/licences.txt) names every source.
With one piano note the chip is at 25 to 38 %, with six low ones at up to 89 %; fast four-note chords with delay and reverb on can have short gaps.

The voices are shared out over the chip's two cores; if the
second one fails, the first does it all until power-off. `cloudbeer/pluck` (4 waves and a stereo filter a voice) takes
12 % with no note, 27 % with 2, 43 % with 4 and 58 % with 6, and 10 %
more with delay and reverb on (`uv run tests/load.py 6`).

## On the FM-1

PRESET picks the sound (so does a MIDI program change), K1..K4 turn its macros, ALGO its delay and SELECT its reverb (every sound
has both, at 0 if it does not ask for them), OCT- / OCT+ move the keys (the one they are moved by stays lit), MASTER is the volume.

A drum kit begins two octaves down, where most have (from the left, as in General MIDI) the kick on the 5th white key, the snare on the 6th, and the closed
and open hat on the 6th and 8th black key; one without a kick and a snare there begins where most of its drums are.

These buttons open a page, where K1..K4 are what the screen says; the same button or HOME goes back to the picture:

| | K1 | K2 | K3 | K4 |
|---|---|---|---|---|
| ENV | attack | decay | sustain | release |
| EDIT | cutoff | resonance | drive | level |
| LFO | vibrato | its speed | wobble (of the filter, or the level) | its speed |
| FX | delay time | repeats | reverb time | chorus |
| ARP | mode | rate | octaves | hold (also without the arpeggiator) |
| GLO | key | scale | tempo | chord |
| SEQ | tempo | grid of the loop | click | volume of the loop |

- ARP held turns the arpeggiator on and off
- SAVE keeps the sound as it is turned now (120 sounds at most), and the ARP and GLO pages, over power-off; held for a second, the sound is as it was made
- SEL held shows 16 favourites: a white key picks one; held, it keeps the sound that is playing there
- HOME shows the four macros and the load; held, silence

REC and PLAY make a loop of what you play, up to 16 bars of four beats and 256 notes:

- REC, and the click gives the tempo; the first note begins the loop. REC again ends it, at the nearest whole bar, and it plays
- REC while it plays records over it, and REC again stops recording; each time is a layer. REC held takes the last layer back
- PLAY stops and starts it; held for a second, the loop is gone
- The grid (SEQ, K2) moves the notes to the nearest 1/16, or what you choose, when they play: what you played is kept, so it can be changed later
- The volume (SEQ, K4) is the loop's alone: what you play over it stays as loud. It is kept with the loop; a new loop begins at 100
- Each sound is a track of its own: record the drums, turn PRESET to a bass and the drums play on as they were, REC records the bass over them. Four sounds
  at most, with the one at the keys; after that PRESET changes that one. With SEQ's page open PRESET always does: the same notes, another sound
- All sounds together have 6 notes; when they run out, the sound with the most gives one up. They share one delay, reverb and chorus: those of the first
- It keeps notes, not audio, so it follows the tempo. Kept or not, it is gone from the keys at power-off
- SEQ held shows eight places for loops: a white key held keeps the loop there, with its tempo and its sounds as they are turned; tapped, it opens the one
  there and plays it. They outlast updates and new banks, as long as the bank has their sounds. The page lists them and makes MIDI files of them, a track for each sound
- The first place has a loop from the start (NIGHT DRIVE: 808, OCTAVE BASS, WARM PAD, all in the starter set): hold SEQ and tap the first white key, then play GLIDE LEAD over it. One you keep there goes before it; deleted, the first is back
- The page has more of them under Loops (`tools/loops.py` writes them, and `firmware/demo.h`): drums, bass and pads as needed, never a lead, that is yours. Plugging one in plugs in its instruments and the sound meant for the lead; Sync puts it in a free place

After a minute with nothing touched and nothing heard the screen goes black (the light behind it stays on: dimmed, the FM-1 reads no keys). Any key, knob, button or MIDI note wakes it, and does what it always does.

With a scale its keys glow, and a key outside it plays the nearest one below. A chord is made of the notes of the scale. With everything turned up
the heaviest sounds are too much for 6 notes: there is then a note or two less until a sound is chosen.

MIDI comes in over USB and the TRS jack:
notes, pitch bend (2 semitones), modulation wheel, channel pressure, CC 94 (delay) and CC 91 (reverb), CC 102 (the loop: 1 REC, 2 PLAY, 3 the last layer back, 4 gone, 11 to 18 keep it, 21 to 28 open one). CC 119 asks for the load: the answer is CC 119 (CPU, %)
CC 118 (audio blocks that came too late since power-on) and CC 117 (how deep the second core's stack has been, in 64 bytes; 0: that core is off).

## Where things are

The app has room for 568 KB, 151 of them free: the engine, and the 3 wavetables most sounds use (`firmware/tables.txt`). The bank has 276 KB of its
own (flash 0x97000 to 0xDC000): the sounds, mostly 1 to 4 KB each with their pictures (a sung choir 13), the partials of measured ones, and any other wavetable they need, 31 KB a frame. A firmware update
leaves the bank alone. A bank only opens in an engine with the same structs and the wavetables it counts on; else, or after a
transfer cut short, the screen says NO SOUNDS until a bank is sent.
