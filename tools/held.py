"""muser's held instruments (blown, bowed: held.rs) as partials that do not fade, for the engine that plays the struck ones (msmodal.h).

A recording's harmonics are its partials, at their levels for as long as the key is down. What makes muser's move (slow random swells of each
harmonic, the noise in a pipe, several players) is here another string beside each partial, which beats with it; the first stroke is the part
of a partial that fades; the breath or the bow is the noise, which stays.
"""
import math
import random

STAYS = 1e9                      # a t60: never fades


AT = [0.03, 0.06, 0.09, 0.12, 0.16, 0.2, 0.25, 0.3, 0.4, 0.5, 0.65, 0.8, 1.0, 1.3, 1.6, 2.0]          # held.rs, ONSET_AT


def start(doc):
    """how a note begins: (seconds until it is there, how much louder than later it is then, that one's t60, how loud later is)"""
    onset = doc.get("onset") or [doc.get("attack_db", 0.0) * math.exp(-t / doc.get("attack_len_s", 0.06)) for t in AT]
    level = [(1 - math.exp(-t / doc["attack_s"])) * 10 ** (x / 20) for t, x in zip(AT, onset)]
    later = sum(level[8:15]) / 7
    level = [x / later for x in level]
    top = max(range(10), key=lambda i: level[i])
    if level[top] < 1.05:
        return 2 * doc["attack_s"], 0.0, 0.1, later
    up = next(t for t, x in zip(AT, level) if x >= 0.8 * level[top])
    down = next((t for t, x in zip(AT[top:], level[top:]) if x - 1 < 0.5 * (level[top] - 1)), 2.0)
    return min(2 * doc["attack_s"], up), level[top] - 1, max(0.1, 10 * (down - AT[top])), later


def table(doc):
    """a held instrument as the struck kind: notes of partials and noise bands"""
    _, accent, accent_t, later = start(doc)
    wobble, people, edges, dice = doc.get("wobble") or {}, doc.get("ensemble"), doc["bands"], random.Random(1)
    notes = []
    for note in doc["notes"]:
        f0 = 440 * 2 ** ((note["pitch"] - 69) / 12)
        turns = [dice.random() for _ in range(128)]
        for layer in note["layers"]:
            def at(key, i, default=0.0):
                row = layer.get(key) or []
                return row[i] if i < len(row) else default

            partials, bands = [], []
            for i, amp in enumerate(layer["partials"]):
                if amp <= 0:
                    continue
                hz = f0 * (i + 1)
                if people:       # four who never agree: nearly all of it comes and goes
                    deep, rate = 0.8, min(40.0, hz * people["cents"] * 1.4 * 5.776e-4 * (0.6 + 0.8 * turns[i]))
                else:
                    deep = min(0.45, math.hypot(wobble.get("depth", 0.05), layer.get("air", 0.0)))
                    rate = wobble.get("rate_hz", 4.0) * (0.35 + 0.65 * turns[i])
                beat = 2 * deep / (1 + deep)                                   # depth = beat / (2 - beat) ... as the engine reads 510 * (beat / 2)
                first = (1 + accent) * 10 ** (at("early", i) / 20) - 1          # at first, over what stays
                left = at("left", i, 1.0)
                level = later * amp / math.sqrt(1 + deep * deep / 2)
                partials.append({"n": i + 1, "ratio": float(i + 1), "amp": level, "t60": STAYS, "fast_amp": level * max(0.0, first),
                                 "fast_t60": accent_t if accent > 10 ** (at("early", i) / 20) - 1 else 6.9 * doc.get("early_s", 0.6), "beat": beat / 2, "beat_cents": rate / (hz * 5.776e-4),
                                 "left": left, "right": math.sqrt(max(0.0, 2 - left * left)), "start": at("phases", i)})
            for k in range(10):                                                # its bands into octaves, by how much of each lies there
                lo, hi, power, puff = 31.25 * 2 ** (k - 0.5), 31.25 * 2 ** (k + 0.5), 0.0, 0.0
                for j in range(len(edges) - 1):
                    part = max(0.0, min(hi, edges[j + 1]) - max(lo, edges[j])) / (edges[j + 1] - edges[j])
                    power += part * at("noise", j) ** 2
                    puff += part * at("puff", j) ** 2
                if power or puff:
                    bands.append({"hz": 31.25 * 2 ** k, "amp": math.sqrt(puff), "t60": 0.35, "tail": math.sqrt(power), "tail_t60": STAYS, "left": 1.0, "right": 1.0})
            notes.append({"pitch": float(round(note["pitch"])), "velocity": layer["at"], "partials": partials, "bands": bands})
    return {"notes": notes, "held": True}


def sound(doc):
    """its envelope, vibrato, tremolo and macros, in the words of a synth"""
    stroke, shake, release = doc.get("stroke_s"), doc.get("tremolo"), 6.9078 * doc["release_s"]
    amp = {"attack": start(doc)[0], "sustain": 1.0, "release": release, "curve": 6.9078}
    if stroke:
        amp.update(hold=max(0.0, stroke - start(doc)[0]), decay=release, sustain=0.0)
    cents, solo = doc.get("vibrato_cents", 0.0), bool(doc.get("mono"))
    lfo = [{"shape": "sine", "rate": doc.get("vibrato_hz", 5.0), "delay": doc.get("vibrato_delay_s", 0.25), "rise": doc.get("vibrato_ramp_s", 0.3)},
           {"shape": "wander", "rate": 2.0, "retrigger": False}]
    mod = [{"source": "lfo1", "via": "vibrato", "target": "pitch", "amount": 0.5}, {"source": "lfo2", "target": "pitch", "amount": 0.02 * min(6.0, doc.get("wobble", {}).get("cents", 0.0))}]
    if shake:
        lfo.append({"shape": "sine", "rate": shake["rate_hz"], "phase": 0.75, "bipolar": False, "delay": doc.get("attack_hold_s", 0.0)})
        mod.append({"source": "lfo3", "target": "level", "amount": -shake["depth"]})
    return {"env": {"amp": amp}, "lfo": lfo, "mod": mod,
            "macros": [{"name": "tone", "value": 0.5}, {"name": "vibrato", "value": min(1.0, cents / 50)}, {"name": "breath", "value": 0.5}, {"name": "ring", "value": 0.0}],
            "voice": {"mono": True, "legato": True, "glide": min(0.06, 2 * doc.get("glide_s", 0.005))} if solo else {"polyphony": 6}}
