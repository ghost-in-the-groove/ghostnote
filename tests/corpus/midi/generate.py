# SPDX-License-Identifier: CC0-1.0
"""Writes the MIDI files of the test corpus, byte for byte the same on every run.

    python tests/corpus/midi/generate.py

Every event is written out here, from the Standard MIDI File 1.0 specification;
"played" timing comes from a fixed pseudo-random sequence, not a recording.
"""

from __future__ import annotations

import pathlib
import struct

HERE = pathlib.Path(__file__).resolve().parent


class Jitter:
    """A tiny linear congruential generator: the same numbers on every Python."""

    def __init__(self, seed: int) -> None:
        self.state = seed

    def next(self, low: int, high: int) -> int:
        self.state = (self.state * 1103515245 + 12345) % (1 << 31)
        return low + self.state % (high - low + 1)


def var_length(value: int) -> bytes:
    groups = [value & 0x7F]
    value >>= 7
    while value:
        groups.append(0x80 | (value & 0x7F))
        value >>= 7
    return bytes(reversed(groups))


def meta(kind: int, data: bytes) -> bytes:
    return bytes([0xFF, kind]) + var_length(len(data)) + data


def text(kind: int, value: str) -> bytes:
    return meta(kind, value.encode("utf-8"))


def tempo(bpm: float) -> bytes:
    return meta(0x51, round(60_000_000 / bpm).to_bytes(3, "big"))


def time_signature(numerator: int, denominator: int, clocks: int) -> bytes:
    return meta(0x58, bytes([numerator, denominator.bit_length() - 1, clocks, 8]))


def key_signature(fifths: int, minor: bool = False) -> bytes:
    return meta(0x59, struct.pack("bB", fifths, 1 if minor else 0))


def on(channel: int, key: int, velocity: int) -> bytes:
    return bytes([0x90 | channel, key, velocity])


def off(channel: int, key: int) -> bytes:
    return bytes([0x80 | channel, key, 64])


def program(channel: int, number: int) -> bytes:
    return bytes([0xC0 | channel, number])


def controller(channel: int, number: int, value: int) -> bytes:
    return bytes([0xB0 | channel, number, value])


def pitch_bend(channel: int, value: int) -> bytes:
    """A pitch bend from -8192 to 8191, 0 the centre."""
    value += 8192
    return bytes([0xE0 | channel, value & 0x7F, value >> 7])


def track(events: list[tuple[int, bytes]]) -> bytes:
    """An MTrk chunk from (tick, event) pairs; stable-sorted by tick, note-offs
    first at equal ticks so a key struck again is not cut short."""
    order = sorted(
        range(len(events)),
        key=lambda i: (events[i][0], 0 if (events[i][1][0] & 0xF0) == 0x80 else 1, i),
    )
    body = bytearray()
    now = 0
    for i in order:
        tick, data = events[i]
        body += var_length(tick - now) + data
        now = tick
    body += var_length(0) + meta(0x2F, b"")
    return b"MTrk" + struct.pack(">I", len(body)) + bytes(body)


def smf(fmt: int, division: int, tracks: list[bytes]) -> bytes:
    return b"MThd" + struct.pack(">IHHH", 6, fmt, len(tracks), division) + b"".join(tracks)


def note(events, channel, start, length, key, velocity=80):
    events.append((start, on(channel, key, velocity)))
    events.append((start + length, off(channel, key)))


def played_piano() -> bytes:
    """Two hands played without quantization: starts off by up to 24 ticks,
    releases early or late, uneven velocities and a sustain pedal."""
    q = 480
    jitter = Jitter(2026)
    conductor = [
        (0, text(0x03, "Corpus Played Piano")),
        (0, text(0x02, "CC0 1.0")),
        (0, time_signature(4, 4, 24)),
        (0, key_signature(2)),
        (0, tempo(92)),
    ]
    piano = [(0, text(0x03, "Piano")), (0, program(0, 0))]
    # Right hand: eighths, then a dotted quarter and an eighth, in D major.
    melody = [
        (74, 1), (73, 1), (71, 1), (69, 1), (71, 1), (73, 1), (74, 2),
        (76, 1), (78, 1), (79, 1), (78, 1), (76, 3), (74, 1),
        (73, 1), (74, 1), (76, 1), (73, 1), (69, 2), (66, 2),
        (74, 8),
    ]
    at = 0
    for key, eighths in melody:
        start = max(0, at + jitter.next(-24, 24))
        length = eighths * q // 2 + jitter.next(-60, 20)
        note(piano, 0, start, length, key, jitter.next(58, 96))
        at += eighths * q // 2
    # Left hand: half-note chords (root and fifth), a little behind the beat.
    for measure, (root, fifth) in enumerate([(50, 57), (43, 50), (45, 52), (50, 57)]):
        for half in range(2):
            start = measure * 4 * q + half * 2 * q + jitter.next(0, 30)
            length = 2 * q + jitter.next(-90, -10)
            note(piano, 0, start, length, root, jitter.next(50, 70))
            note(piano, 0, start + jitter.next(0, 8), length, fifth, jitter.next(50, 70))
    piano.append((0, controller(0, 64, 127)))
    piano.append((8 * q, controller(0, 64, 0)))
    return smf(1, q, [track(conductor), track(piano)])


def drums() -> bytes:
    """A two-measure rock beat at a low division: kick, snare, closed and open
    hi-hat, crash, pedal hi-hat, with short drum-machine note lengths."""
    q = 96
    conductor = [(0, text(0x03, "Corpus Drums")), (0, time_signature(4, 4, 24)), (0, tempo(120))]
    kit = [(0, text(0x03, "Drums"))]
    hit = 12
    for measure in range(2):
        base = measure * 4 * q
        for eighth in range(8):
            at = base + eighth * q // 2
            last = measure == 1 and eighth == 7
            note(kit, 9, at, hit, 46 if last else 42, 70 if eighth % 2 else 90)  # hi-hat
        for beat in (0, 2):
            note(kit, 9, base + beat * q, hit, 36, 110)  # kick
        note(kit, 9, base + 2 * q + q // 2, hit, 36, 90)  # kick on the "and" of 3
        for beat in (1, 3):
            note(kit, 9, base + beat * q, hit, 38, 105)  # snare
            note(kit, 9, base + beat * q, hit, 44, 60)  # pedal hi-hat
    note(kit, 9, 0, hit, 49, 120)  # crash
    return smf(1, q, [track(conductor), track(kit)])


def band_format0() -> bytes:
    """One format 0 track with three channels: fingered bass, steel guitar and a
    flute with a triplet; 3/4 then 6/8, B-flat major, a tempo change and a lyric."""
    q = 120  # triplet eighths are 40 ticks
    events = [
        (0, text(0x03, "Corpus Band")),
        (0, time_signature(3, 4, 24)),
        (0, key_signature(-2)),
        (0, tempo(100)),
        (0, program(0, 33)),
        (0, program(1, 25)),
        (0, program(2, 73)),
    ]
    # Two measures of 3/4 (360 ticks each), then two of 6/8 (360 ticks each).
    events.append((2 * 3 * q, time_signature(6, 8, 36)))
    events.append((2 * 3 * q, tempo(80)))
    bass = [(46, 0, 2 * q), (53, 2 * q, q), (51, 3 * q, 3 * q), (46, 6 * q, 3 * q),
            (41, 9 * q, 3 * q)]
    for key, start, length in bass:
        note(events, 0, start, length, key, 90)
    # Guitar: three-note chords on each beat of the 3/4 measures, then dotted quarters.
    for beat in range(6):
        for key in (58, 62, 65):
            note(events, 1, beat * q, q, key, 64)
    for dotted in range(4):
        for key in (58, 63, 67):
            note(events, 1, 6 * q + dotted * 3 * q // 2, 3 * q // 2, key, 64)
    # Flute: quarter, triplet eighths, quarter; then eighths in 6/8.
    flute = [(70, 0, q), (72, q, 40), (74, q + 40, 40), (75, q + 80, 40), (77, 2 * q, q),
             (74, 3 * q, 3 * q)]
    for i in range(6):
        flute.append((72 + (i % 3) * 2, 6 * q + i * q // 2, q // 2))
    for i in range(6):
        flute.append((77 - i, 9 * q + i * q // 2, q // 2))
    for key, start, length in flute:
        note(events, 2, start, length, key, 76)
    events.append((0, text(0x05, "la")))
    return smf(0, q, [track(events)])


def karaoke() -> bytes:
    """A karaoke file: the "@K" mark, a track of words in text events after a
    header of "@" lines (title and author), words parted by spaces with "\\" and
    "/" starting a paragraph and a line, a sung melody and a piano under it."""
    q = 480
    marker = [(0, text(0x01, "@KMIDI KARAOKE FILE")), (0, time_signature(4, 4, 24)),
              (0, tempo(96))]
    words = [(0, text(0x03, "Words")), (0, text(0x01, "@V0100")), (0, text(0x01, "@LENGL")),
             (0, text(0x01, "@TCorpus Song")), (0, text(0x01, "@TGhost in the Groove"))]
    syllables = ["\\Hel", "lo ", "lit", "tle ", "/song ", "of ", "mine"]
    melody = [(67, 1), (64, 1), (65, 1), (62, 1), (64, 1), (62, 1), (60, 2)]
    voice = [(0, text(0x03, "Melody")), (0, program(0, 53))]
    at = 0
    for syllable, (key, beats) in zip(syllables, melody):
        words.append((at, text(0x01, syllable)))
        note(voice, 0, at, beats * q, key, 90)
        at += beats * q
    piano = [(0, text(0x03, "Piano")), (0, program(1, 0))]
    for measure, chord in enumerate([(48, 55, 64), (43, 53, 59)]):
        for key in chord:
            note(piano, 1, measure * 4 * q, 4 * q, key, 60)
    return smf(1, q, [track(marker), track(words), track(voice), track(piano)])


def guitar_strings() -> bytes:
    """A MIDI guitar in mono mode, as a hexaphonic pickup sends it and Guitar
    Pro's MIDI capture takes it: string 1 (high E) on channel 1 to string 6 on
    channel 6, no program. An E minor chord; a melody whose notes could lie on
    other strings; a bend on the G string sent as pitch bend; a string's note
    released a little after its next one starts."""
    q = 480
    conductor = [(0, text(0x03, "Corpus MIDI Guitar")), (0, time_signature(4, 4, 24)),
                 (0, key_signature(1, True)), (0, tempo(100))]
    guitar = [(0, text(0x03, "MIDI Guitar"))]
    # (channel, start in eighths, length in eighths, key): channel s - 1 is string s.
    notes = [(5, 0, 4, 40), (4, 0, 4, 47), (3, 0, 4, 52), (2, 0, 4, 55), (1, 0, 4, 59),
             (0, 0, 4, 64),
             (1, 4, 1, 62), (1, 5, 1, 64), (2, 6, 2, 57), (0, 8, 2, 64), (1, 10, 1, 67),
             (0, 11, 1, 67), (3, 12, 2, 57), (4, 14, 2, 52), (5, 16, 4, 45)]
    for channel, start, length, key in notes:
        note(guitar, channel, start * q // 2, length * q // 2, key, 84)
    # The G string's A3 bent up a whole step and back, as the pickup sends it.
    for i, value in enumerate([0, 2048, 4096, 4096, 2048, 0]):
        guitar.append((3 * q + i * q // 6, pitch_bend(2, value)))
    # String 1's last E4 is still held 20 ticks into the next note.
    note(guitar, 0, 10 * q, q // 2 + 20, 76, 84)
    note(guitar, 0, 10 * q + q // 2, 3 * q // 2, 74, 84)
    return smf(1, q, [track(conductor), track(guitar)])


def bass_strings_format0() -> bytes:
    """A format 0 file: piano chords on channel 1, drums on channel 10 and a
    four-string bass on channels 8, 9, 11 and 12, one a string around the
    drums', each with the fingered bass's program."""
    q = 480
    events = [(0, text(0x03, "Corpus Bass Strings")), (0, time_signature(4, 4, 24)),
              (0, tempo(110)), (0, program(0, 0))]
    channels = [7, 8, 10, 11]  # strings 1 (G) to 4 (E)
    for channel in channels:
        events.append((0, program(channel, 33)))
    for measure, chord in enumerate([(52, 55, 60), (50, 53, 57)]):
        for key in chord:
            note(events, 0, measure * 4 * q, 4 * q, key, 60)
    for beat in range(8):
        note(events, 9, beat * q, q // 8, 36 if beat % 2 == 0 else 38, 100)
    # (string, beat, key): C on the A string, G on the E string and the open G.
    bass = [(3, 0, 36), (3, 1, 36), (4, 2, 31), (2, 3, 40), (2, 4, 38), (3, 5, 33),
            (4, 6, 35), (1, 7, 43)]
    for string, beat, key in bass:
        note(events, channels[string - 1], beat * q, q, key, 96)
    return smf(0, q, [track(events)])


def guitar_strings_named() -> bytes:
    """A guitar a channel a string as Ghostnote's export writes it (ADR-0258):
    its tuning and capo named in a text event, drop D with a capo at the
    second fret; each string's channel with the overdriven guitar's program
    and a pitch bend range of 24 semitones (RPN 0); a bend on the B string as
    pitch bend; standard tuning named again from the third measure."""
    q = 480
    conductor = [(0, text(0x03, "Corpus Named Strings")), (0, time_signature(4, 4, 24)),
                 (0, tempo(90))]
    guitar = [(0, text(0x03, "Overdrive")),
              (0, text(0x01, "tuning: D2 A2 D3 G3 B3 E4, capo 2"))]
    for channel in range(6):
        guitar.append((0, program(channel, 29)))
        for number, value in [(101, 0), (100, 0), (6, 24), (38, 0), (101, 127), (100, 127)]:
            guitar.append((0, controller(channel, number, value)))
    # (string, start in quarters, length in quarters, key), drop D above the
    # capo: the strings sound E2 B2 E3 A3 C#4 F#4 open.
    notes = [(6, 0, 2, 40), (5, 0, 2, 49), (4, 0, 2, 54),  # a power chord, frets 0 2 2
             (6, 2, 2, 40), (5, 2, 2, 49), (4, 2, 2, 54),
             (3, 4, 1, 59), (2, 5, 2, 64), (1, 7, 1, 66)]  # frets 2, 3 (bent), 0
    # From the third measure, standard tuning above the capo: F#2 B2 E3 A3 C#4 F#4.
    guitar.append((8 * q, text(0x01, "tuning: E2 A2 D3 G3 B3 E4, capo 2")))
    notes += [(6, 8, 2, 42), (5, 8, 2, 50), (4, 10, 2, 59)]  # frets 0, 3, 7
    for string, start, length, key in notes:
        note(guitar, string - 1, start * q, length * q, key, 96)
    # The B string's note bent a whole step by half its length: 683 of 8192
    # for 24 semitones, a step each 16th note.
    for i, value in enumerate([0, 171, 341, 512, 683]):
        guitar.append((5 * q + i * q // 4, pitch_bend(1, value)))
    return smf(1, q, [track(conductor), track(guitar)])


def mix_changes() -> bytes:
    """A guitar and a drum kit whose volume, pan and program change as they
    play (ADR-0191, ADR-0208): the start mix and program set before the first
    note, then changes at a beat, two at one place, ones that repeat the value
    in force, one at the very start after the first note, and program changes
    on the drums' channel."""
    q = 480
    measure = 4 * q
    conductor = [
        (0, text(0x03, "Corpus Mix Changes")),
        (0, text(0x02, "CC0 1.0")),
        (0, time_signature(4, 4, 24)),
        (0, tempo(100)),
    ]
    guitar = [(0, text(0x03, "Guitar")), (0, program(0, 27))]
    guitar += [(0, controller(0, 7, 100)), (0, controller(0, 10, 64))]  # the start mix
    for beat in range(20):
        note(guitar, 0, beat * q, q, [64, 67, 71, 67][beat % 4], 90)
    guitar += [
        (0, controller(0, 10, 96)),  # after the first note, at the very start
        (q, controller(0, 7, 80)),  # second beat
        (measure, controller(0, 10, 20)),
        (measure + 2 * q, controller(0, 7, 50)),  # two at one place: the last
        (measure + 2 * q, controller(0, 7, 80)),  # repeats the volume in force
        (2 * measure, program(0, 29)),
        (3 * measure, program(0, 29)),  # the program in force
        (3 * measure + q, controller(0, 7, 80)),  # the volume in force
        (4 * measure + 3 * q, controller(0, 10, 0)),
    ]
    kit = [(0, text(0x03, "Drums"))]
    for beat in range(0, 20, 2):
        note(kit, 9, beat * q, q // 4, 36, 100)
    kit += [
        (measure, program(9, 25)),  # a kit plays no other program
        (2 * measure, program(9, 0)),  # the kit's own
    ]
    return smf(1, q, [track(conductor), track(guitar), track(kit)])


def played_drums() -> bytes:
    """A rock beat of four measures played at 124 without a click, starting 50 ms
    late, in a file that says 120: hands and feet off by up to 8 ms."""
    q = 480
    jitter = Jitter(124)
    lines = [
        (42, 84, "x.x.x.x.x.x.x.x. x.x.x.x.x.x.x... x.x.x.x.x.x.x.x. x.x.x.x........."),
        (46, 92, "................ ..............x. ................ ................"),
        (49, 118, "x............... ................ x............... ................"),
        (38, 112, "....x.......x... ....x.......x... ....x.......x... ....x...x.xx...."),
        (45, 108, "................ ................ ................ ............x.x."),
        (36, 106, "x.....x.x....... x.....x.x.x..... x.....x.x....... x.....x........."),
    ]
    drums = [(0, text(0x03, "Corpus Played Drums")), (0, tempo(120))]
    for key, velocity, line in lines:
        for step, mark in enumerate(line.replace(" ", "")):
            if mark == "x":
                start = round(48 + step * q / 4 * 120 / 124) + jitter.next(-8, 8)
                note(drums, 9, start, q // 8, key, velocity + jitter.next(-6, 6))
    return smf(0, q, [track(drums)])


FILES = {
    "played-piano.mid": played_piano,
    "played-drums.mid": played_drums,
    "drums.mid": drums,
    "band-format0.mid": band_format0,
    "karaoke.kar": karaoke,
    "guitar-strings.mid": guitar_strings,
    "bass-strings-format0.mid": bass_strings_format0,
    "guitar-strings-named.mid": guitar_strings_named,
    "mix-changes.mid": mix_changes,
}


def main() -> None:
    for name, make in FILES.items():
        (HERE / name).write_bytes(make())
        print(f"wrote {name}")


if __name__ == "__main__":
    main()
