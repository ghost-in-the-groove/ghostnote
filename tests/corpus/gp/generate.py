# SPDX-License-Identifier: CC0-1.0
"""Writes the Guitar Pro 6-8 files (.gpx, .gp) of the test corpus, the same on every run.

    python tests/corpus/gp/generate.py

A .gp file is a zip archive whose Content/score.gpif holds the score as XML; a
.gpx file keeps an older form of the same XML in a compressed file system.
Every element here is written out by hand, following the structure of files
saved by Guitar Pro; nothing is copied from Guitar Pro or its files.
"""

from __future__ import annotations

import pathlib
import zipfile
from xml.sax.saxutils import escape

HERE = pathlib.Path(__file__).resolve().parent
STEPS = {0: ("C", ""), 1: ("C", "#"), 2: ("D", ""), 3: ("D", "#"), 4: ("E", ""), 5: ("F", ""),
         6: ("F", "#"), 7: ("G", ""), 8: ("G", "#"), 9: ("A", ""), 10: ("A", "#"), 11: ("B", "")}


def cdata(text: str) -> str:
    return f"<![CDATA[{text}]]>"


def sung(*verses: str) -> str:
    """The syllables of a beat, as Guitar Pro writes the five lines of lyrics."""
    lines = list(verses) + [""] * (5 - len(verses))
    return "<Lyrics>" + "".join(f"<Line>{cdata(v)}</Line>" for v in lines) + "</Lyrics>"


def pitch_xml(midi: int, spelled: tuple[str, str] | None = None) -> str:
    step, accidental = spelled or STEPS[midi % 12]
    # GPIF octaves count from MIDI 0, so middle C (MIDI 60) is C5.
    return (f"<Pitch><Step>{step}</Step><Accidental>{accidental}</Accidental>"
            f"<Octave>{midi // 12}</Octave></Pitch>")


def diagrams(items) -> str:
    """A DiagramCollection: (id, name, base fret, {string from the lowest: fret})."""
    xml = []
    for item_id, name, base, frets in items:
        cells = "".join(f'<Fret string="{s}" fret="{f}"/>' for s, f in sorted(frets.items()))
        xml.append(f'<Item id="{item_id}" name="{escape(name)}">'
                   f'<Diagram stringCount="6" fretCount="5" baseFret="{base}" '
                   f'barsStates="1 1 1 1 1">{cells}'
                   '<Property name="ShowName" type="bool" value="true" />'
                   '<Property name="ShowDiagram" type="bool" value="true" />'
                   f'</Diagram><Chord><KeyNote step="{name[0]}" accidental="Natural"/></Chord>'
                   "</Item>")
    return prop("DiagramCollection", "<Items>" + "".join(xml) + "</Items>")


def chord(item_id: int) -> str:
    return f"<Chord>{cdata(str(item_id))}</Chord>"


def prop(name: str, body: str = "<Enable />") -> str:
    return f'<Property name="{name}">{body}</Property>'


class Note:
    def __init__(self, *, string=None, fret=None, midi=None, concert=None, articulation=None,
                 props=(), elements=(), tie=None):
        self.string, self.fret, self.midi = string, fret, midi
        self.concert, self.articulation = concert, articulation
        self.props, self.elements, self.tie = list(props), list(elements), tie

    def xml(self, note_id: int) -> str:
        parts = [f'<Note id="{note_id}">']
        if self.tie:
            origin, destination = self.tie
            parts.append(f'<Tie origin="{str(origin).lower()}" '
                         f'destination="{str(destination).lower()}" />')
        parts += self.elements
        if self.articulation is not None:
            parts.append(f"<InstrumentArticulation>{self.articulation}</InstrumentArticulation>")
        props = list(self.props)
        if self.concert is not None:
            props.append(prop("ConcertPitch", pitch_xml(*self.concert)))
        if self.fret is not None:
            props.append(prop("Fret", f"<Fret>{self.fret}</Fret>"))
        if self.midi is not None:
            props.append(prop("Midi", f"<Number>{self.midi}</Number>"))
        if self.string is not None:
            props.append(prop("String", f"<String>{self.string}</String>"))
        if props:
            parts.append("<Properties>" + "".join(props) + "</Properties>")
        parts.append("</Note>")
        return "".join(parts)


class Beat:
    def __init__(self, value, notes=(), *, dots=0, tuplet=None, dynamic="MF", elements=(),
                 props=()):
        self.rhythm = (value, dots, tuplet)
        self.notes, self.dynamic = list(notes), dynamic
        self.elements, self.props = list(elements), list(props)


def channel_strip(volume: float, pan: float, automations=()) -> str:
    """The mixer of a track: parameter 11 is the pan and 12 the volume, both from
    0 to 1; automations are (type, bar, position, value)."""
    parameters = [0.5] * 16
    parameters[11], parameters[12] = pan, volume
    automation = "".join(
        f"<Automation><Type>{kind}</Type><Linear>false</Linear><Bar>{bar}</Bar>"
        f"<Position>{position}</Position><Visible>true</Visible><Value>{value}</Value>"
        "</Automation>" for kind, bar, position, value in automations)
    return (f'<RSE><ChannelStrip version="E56"><Parameters>'
            f'{" ".join(str(p) for p in parameters)}</Parameters>'
            f"<Automations>{automation}</Automations></ChannelStrip></RSE>")


class Track:
    def __init__(self, name, *, set_type, set_name, program, staves, transpose=(0, 0),
                 articulations=(), lyrics="", volume=0.795, pan=0.5, state="Default",
                 automations=(), sounds=(), sound_changes=(), colour=(200, 100, 100),
                 chain=(), sound_chains=None):
        self.name, self.set_type, self.set_name = name, set_type, set_name
        self.colour = colour
        self.program, self.staves, self.transpose = program, staves, transpose
        self.articulations, self.lyrics = list(articulations), lyrics
        self.volume, self.pan, self.state = volume, pan, state
        self.automations = list(automations)
        # More sounds after the instrument set's, as (name, program), and the
        # Sound automations that choose one, as (bar, position, sound name).
        self.sounds, self.sound_changes = list(sounds), list(sound_changes)
        # The first sound's effect chain, as (effect id, values, bypassed).
        self.chain = list(chain)
        # The chains of the other sounds, by name.
        self.sound_chains = dict(sound_chains or {})

    def xml(self, track_id: int) -> str:
        elements = "".join(
            f"<Element><Name>{escape(name)}</Name><Type>{escape(name)}</Type><Articulations>"
            f"<Articulation><Name>{escape(name)}</Name><StaffLine>0</StaffLine>"
            f"<OutputMidiNumber>{key}</OutputMidiNumber></Articulation></Articulations></Element>"
            for name, key in (self.articulations or [("Pitched", 0)]))
        staves = []
        for staff in self.staves:
            props = []
            if staff.get("tuning"):
                props.append(prop("CapoFret", f"<Fret>{staff.get('capo', 0)}</Fret>"))
                props.append(prop("FretCount", "<Number>24</Number>"))
                pitches = " ".join(str(p) for p in staff["tuning"])
                props.append(prop("Tuning", f"<Pitches>{pitches}</Pitches><Flat></Flat>"
                                            f"<Instrument>Guitar</Instrument><Label>{cdata('')}"
                                            f"</Label><LabelVisible>true</LabelVisible>"))
            if staff.get("diagrams"):
                props.append(diagrams(staff["diagrams"]))
            staves.append("<Staff><Properties>" + "".join(props) + "</Properties></Staff>")
        chromatic, octave = self.transpose
        def rse_of(chain) -> str:
            effects = "".join(
                f'<Effect id="{effect}">{"<ByPass />" if bypassed else ""}'
                f'<Parameters>{" ".join(str(v) for v in values)}</Parameters></Effect>'
                for effect, values, bypassed in chain)
            return (f"<RSE><SoundbankPatch>Corpus</SoundbankPatch><EffectChain>{effects}"
                    "</EffectChain></RSE>") if chain else ""

        sounds = "".join(
            f"<Sound><Name>{cdata(name)}</Name><Label>{cdata(name)}</Label><Path>Corpus</Path>"
            f"<Role>Factory</Role><MIDI><LSB>0</LSB><MSB>0</MSB><Program>{program}</Program>"
            f"</MIDI>{rse_of(self.chain if number == 0 else self.sound_chains.get(name, ()))}"
            "</Sound>"
            for number, (name, program) in enumerate(
                [(self.set_name, self.program)] + self.sounds))
        changes = "".join(
            f"<Automation><Type>Sound</Type><Linear>false</Linear><Bar>{bar}</Bar>"
            f"<Position>{position}</Position><Visible>true</Visible>"
            f"<Value>{cdata('Corpus;' + name + ';Factory')}</Value></Automation>"
            for bar, position, name in self.sound_changes)
        if changes:
            changes = f"<Automations>{changes}</Automations>"
        lyrics = (f'<Lyrics dispatched="true"><Line><Text>{cdata(self.lyrics)}</Text>'
                  f"<Offset>0</Offset></Line></Lyrics>")
        return (f'<Track id="{track_id}"><Name>{cdata(self.name)}</Name>'
                f"<ShortName>{cdata(self.name[:5])}</ShortName>"
                f"<Color>{' '.join(str(c) for c in self.colour)}</Color>"
                f"<InstrumentSet><Name>{escape(self.set_name)}</Name>"
                f"<Type>{self.set_type}</Type><LineCount>5</LineCount>"
                f"<Elements>{elements}</Elements></InstrumentSet>"
                f"<Transpose><Chromatic>{chromatic}</Chromatic><Octave>{octave}</Octave>"
                f"</Transpose>{channel_strip(self.volume, self.pan, self.automations)}"
                f"<PlaybackState>{self.state}</PlaybackState>"
                f"<Sounds>{sounds}</Sounds>{lyrics}<Staves>{''.join(staves)}</Staves>"
                f"{changes}</Track>")


GP8_HEADER = ("<GPVersion>8.0.2</GPVersion><GPRevision>13002</GPRevision>"
              "<Encoding><EncodingDescription>GP8</EncodingDescription></Encoding>")


def score(*, info, tempos, tracks, master_bars, header=GP8_HEADER) -> str:
    """master_bars: dicts with time, key (fifths, mode), extra XML and one bar per
    staff of every track: (clef, [voice beats...]) or (clef, [voice beats...],
    simile mark)."""
    rhythms: dict = {}
    bars, voices, beats, notes = [], [], [], []

    def rhythm_id(rhythm) -> int:
        if rhythm not in rhythms:
            rhythms[rhythm] = len(rhythms)
        return rhythms[rhythm]

    master_xml = []
    for master in master_bars:
        bar_ids = []
        for clef, bar_voices, *simile in master["bars"]:
            voice_ids = []
            for voice in bar_voices:
                beat_ids = []
                for beat in voice:
                    note_ids = []
                    for note in beat.notes:
                        notes.append(note.xml(len(notes)))
                        note_ids.append(len(notes) - 1)
                    parts = [f'<Beat id="{len(beats)}">', f"<Dynamic>{beat.dynamic}</Dynamic>"]
                    parts += beat.elements
                    parts.append(f'<Rhythm ref="{rhythm_id(beat.rhythm)}" />')
                    if note_ids:
                        parts.append("<Notes>" + " ".join(map(str, note_ids)) + "</Notes>")
                    if beat.props:
                        parts.append("<Properties>" + "".join(beat.props) + "</Properties>")
                    parts.append("</Beat>")
                    beats.append("".join(parts))
                    beat_ids.append(len(beats) - 1)
                voices.append(f'<Voice id="{len(voices)}"><Beats>'
                              + " ".join(map(str, beat_ids)) + "</Beats></Voice>")
                voice_ids.append(len(voices) - 1)
            voice_ids += [-1] * (4 - len(voice_ids))
            mark = f"<SimileMark>{simile[0]}</SimileMark>" if simile else ""
            bars.append(f'<Bar id="{len(bars)}"><Clef>{clef}</Clef>{mark}<Voices>'
                        + " ".join(map(str, voice_ids)) + "</Voices></Bar>")
            bar_ids.append(len(bars) - 1)
        fifths, mode = master.get("key", (0, "Major"))
        master_xml.append(
            f"<MasterBar><Key><AccidentalCount>{fifths}</AccidentalCount><Mode>{mode}</Mode>"
            f"<TransposeAs>Sharps</TransposeAs></Key><Time>{master.get('time', '4/4')}</Time>"
            + master.get("extra", "") + "<Bars>" + " ".join(map(str, bar_ids)) + "</Bars>"
            + "</MasterBar>")

    rhythm_xml = []
    for (value, dots, tuplet), index in rhythms.items():
        parts = [f'<Rhythm id="{index}"><NoteValue>{value}</NoteValue>']
        if dots:
            parts.append(f'<AugmentationDot count="{dots}" />')
        if tuplet:
            parts.append(f'<PrimaryTuplet num="{tuplet[0]}" den="{tuplet[1]}" />')
        parts.append("</Rhythm>")
        rhythm_xml.append("".join(parts))

    info_xml = "".join(f"<{tag}>{cdata(info.get(tag, ''))}</{tag}>"
                       for tag in ("Title", "SubTitle", "Artist", "Album", "Words", "Music",
                                   "WordsAndMusic", "Copyright", "Tabber", "Instructions",
                                   "Notices"))
    tempo_xml = "".join(
        f"<Automation><Type>Tempo</Type><Linear>{str(linear).lower()}</Linear><Bar>{bar}</Bar>"
        f"<Position>{position}</Position><Visible>true</Visible><Value>{value}</Value>"
        f"</Automation>" for bar, position, value, linear in tempos)
    track_ids = " ".join(str(i) for i in range(len(tracks)))
    return ('<?xml version="1.0" encoding="utf-8"?>\n<GPIF>' + header +
            f"<Score>{info_xml}<MultiVoice>0</MultiVoice></Score>"
            f"<MasterTrack><Tracks>{track_ids}</Tracks><Automations>{tempo_xml}</Automations>"
            "</MasterTrack>"
            "<Tracks>" + "".join(t.xml(i) for i, t in enumerate(tracks)) + "</Tracks>"
            "<MasterBars>" + "".join(master_xml) + "</MasterBars>"
            "<Bars>" + "".join(bars) + "</Bars>"
            "<Voices>" + "".join(voices) + "</Voices>"
            "<Beats>" + "".join(beats) + "</Beats>"
            "<Notes>" + "".join(notes) + "</Notes>"
            "<Rhythms>" + "".join(rhythm_xml) + "</Rhythms>"
            "</GPIF>\n")


def part_configuration(flags: list[int]) -> bytes:
    """Guitar Pro's PartConfiguration with one score view, the full score: the
    number of views, then for each view a byte (multi-measure rests), its number
    of tracks and a byte per track (1 standard notation, 2 tablature), then the
    view on screen; numbers are big-endian."""
    def number(value: int) -> bytes:
        return value.to_bytes(4, "big")
    return number(1) + bytes([0]) + number(len(flags)) + bytes(flags) + number(0)


def gp_file(gpif: str, parts: bytes | None = None) -> bytes:
    import io
    buffer = io.BytesIO()
    entries: list[tuple[str, str | bytes]] = [("VERSION", "7.0"), ("meta.json", "{\n}\n"),
                                              ("Content/score.gpif", gpif)]
    if parts is not None:
        entries.append(("Content/PartConfiguration", parts))
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, data in entries:
            entry = zipfile.ZipInfo(name, date_time=(2026, 11, 23, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, data)
    return buffer.getvalue()


# ---- guitar-techniques.gp --------------------------------------------------------

DROP_D = [38, 45, 50, 55, 59, 64]  # lowest string first
CAPO = 2


def fretted(string: int, fret: int, **kwargs) -> Note:
    """string counts from 0, the lowest; the MIDI number includes the capo."""
    return Note(string=string, fret=fret, midi=DROP_D[string] + CAPO + fret, **kwargs)


CRESCENDO, DIMINUENDO = "<Hairpin>Crescendo</Hairpin>", "<Hairpin>Decrescendo</Hairpin>"


def guitar_techniques() -> str:
    # Chord symbols (ADR-0080): a power chord on the open low strings, an A
    # shape from the 2nd fret, and one no beat names.
    chords = [(0, "D5", 0, {0: 0, 1: 0, 2: 0}),
              (1, "A", 1, {1: 0, 2: 2, 3: 2, 4: 2, 5: 0}),
              (2, "Bm", 1, {1: 2, 2: 4, 3: 4, 4: 3, 5: 2})]
    guitar = Track("Lead Guitar", set_type="electricGuitar", set_name="Electric Guitar",
                   program=27, transpose=(0, -1),
                   staves=[{"tuning": DROP_D, "capo": CAPO, "diagrams": chords}])
    bend = (prop("Bended") + prop("BendOriginValue", "<Float>0</Float>")
            + prop("BendOriginOffset", "<Float>0</Float>")
            + prop("BendDestinationValue", "<Float>100</Float>")
            + prop("BendDestinationOffset", "<Float>60</Float>"))
    bar1 = [[
        Beat("Quarter", [fretted(0, 0, props=[prop("PalmMuted")])], elements=[chord(0)]),
        Beat("Eighth", [fretted(1, 0, props=[prop("HopoOrigin")])], tuplet=(3, 2)),
        Beat("Eighth", [fretted(1, 2, props=[prop("HopoDestination")])], tuplet=(3, 2)),
        Beat("Eighth", [fretted(2, 0)], tuplet=(3, 2)),
        # A crescendo over the last two beats leads to the forte of bar 2.
        Beat("Quarter", [fretted(3, 2, props=[bend], elements=["<Vibrato>Slight</Vibrato>"])],
             elements=[CRESCENDO]),
        Beat("Quarter", [fretted(4, 12, props=[prop("HarmonicType", "<HType>Natural</HType>"),
                                               prop("HarmonicFret", "<HFret>12</HFret>")],
                                 elements=["<LetRing />"])], elements=[CRESCENDO]),
    ]]
    bar2 = [[
        Beat("Half", [fretted(5, 3, tie=(True, False))], dynamic="F", elements=[chord(1)]),
        Beat("Quarter", [fretted(5, 3, tie=(False, True))], dynamic="F"),
        # A chord the collection does not hold.
        Beat("Quarter", [fretted(0, 0, props=[prop("Muted")], elements=["<Accent>8</Accent>"])],
             dynamic="FF", elements=[chord(7)]),
    ]]
    bar3 = [[
        Beat("Eighth", [fretted(2, 7)], elements=["<GraceNotes>BeforeBeat</GraceNotes>"]),
        Beat("Quarter", [fretted(2, 5, props=[prop("Slide", "<Flags>1</Flags>")],
                                 elements=["<Accent>1</Accent>"])], dots=1,
             props=[prop("PickStroke", "<Direction>Down</Direction>")],
             elements=[DIMINUENDO, chord(0)]),
        Beat("Eighth", [fretted(2, 7)], elements=[DIMINUENDO]),
        Beat("Quarter", [], dynamic="MF"),
    ]]
    return score(
        info={"Title": "Corpus Guitar Techniques", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "100 2", False), (1, 0.5, "80 2", False)],
        tracks=[guitar],
                # |: 1 |1.2. 2 :|3. 3 |, played three times
        master_bars=[
            {"time": "4/4", "key": (1, "Major"), "bars": [("G2", bar1)],
             "extra": '<Repeat start="true" end="false" count="0" />'},
            {"time": "4/4", "key": (1, "Major"), "bars": [("G2", bar2)],
             "extra": '<Repeat start="false" end="true" count="3" />'
                      "<AlternateEndings>1 2</AlternateEndings>"},
            {"time": "3/4", "key": (1, "Major"), "bars": [("G2", bar3)],
             "extra": "<AlternateEndings>3</AlternateEndings>"},
        ])


# ---- band.gp ---------------------------------------------------------------------

# Guitar Pro gives every staff a tuning, a piano's or a clarinet's too; its part
# configuration shows those tracks without tablature.
GUITAR = [40, 45, 50, 55, 59, 64]
FIVE_STRING_BASS = [23, 28, 33, 38, 43]
BAND_PARTS = [3, 1, 1, 1]  # bass: notation and tablature; the others: notation


def band() -> str:
    # The mixer: the bass a little left, the drums louder, and the clarinet
    # starting quieter (an automation at the start) and getting louder later.
    bass = Track("Bass", set_type="electricBass", set_name="Electric Bass", program=33,
                 transpose=(0, -1), staves=[{"tuning": [28, 33, 38, 43]}], volume=0.7, pan=0.3,
                 colour=(40, 120, 200))
    piano = Track("Piano", set_type="grandPiano", set_name="Grand Piano", program=0,
                  colour=(230, 160, 40),
                  staves=[{"tuning": GUITAR, "diagrams": [(0, "F", 0, {0: 1, 1: 3, 2: 3, 3: 2,
                                                                      4: 1, 5: 1})]},
                          {"tuning": FIVE_STRING_BASS}])
    drums = Track("Drums", set_type="drumKit", set_name="Drums", program=0,
                  staves=[{}], articulations=[("snare", 38), ("hiHat", 42), ("kickDrum", 36)],
                  volume=0.9, colour=(200, 60, 60))
    clarinet = Track("Clarinet", set_type="clarinet", set_name="Clarinet in Bb", program=71,
                     transpose=(-2, 0), staves=[{"tuning": GUITAR}], lyrics="Sing a-long", pan=0.75,
                     colour=(80, 170, 90),
                     automations=[("DSPParam_12", 0, 0, 0.6), ("DSPParam_12", 1, 0.5, 0.8)])

    def bass_note(string, fret):
        return Note(string=string, fret=fret, midi=[28, 33, 38, 43][string] + fret)

    def flat(midi):  # spelled with a flat in F major
        names = {10: ("B", "b"), 3: ("E", "b")}
        return (midi, names.get(midi % 12))

    bars = []
    for measure in range(2):
        bass_bar = [[Beat("Half", [bass_note(0, 1)]), Beat("Half", [bass_note(1, 3)])]]
        # The first chord is rolled: upwards in measure 1, downwards in measure 2.
        roll = "Up" if measure == 0 else "Down"
        right = [
            # A guitar chord shown over the piano in measure 1 (ADR-0080).
            [Beat("Quarter", [Note(midi=65), Note(midi=69), Note(midi=72)],
                  elements=[f"<Arpeggio>{roll}</Arpeggio>"] + ([chord(0)] if measure == 0
                                                               else [])),
             Beat("Quarter", [Note(concert=flat(70))]),
             Beat("Half", [Note(midi=69)])],
            [Beat("Whole", [Note(midi=77)])],  # a second voice
        ]
        left = [[Beat("Whole", [Note(midi=41), Note(midi=48)])]]
        kit = [[Beat("Eighth", [Note(articulation=1)] + ([Note(articulation=2)] if i % 4 == 0
                                                          else [Note(articulation=0)] if i % 4 == 2
                                                          else []))
                for i in range(8)]]
        if measure == 0:
            # Guitar Pro dispatches the track's lyrics to its beats (ADR-0084).
            horn = [[Beat("Quarter", [Note(concert=flat(70))], elements=[sung("Sing")]),
                     Beat("Quarter", [Note(concert=(72, None))], elements=[sung("a-")]),
                     Beat("Half", [Note(concert=flat(75))], elements=[sung("long")])]]
        else:
            horn = [[Beat("Half", [Note(concert=(77, None))])]]  # filled with rests on import
        bars.append({"time": "4/4", "key": (-1, "Major"),
                     "bars": [("F4", bass_bar), ("G2", right), ("F4", left), ("Neutral", kit),
                              ("G2", horn)]})
    return score(
        info={"Title": "Corpus Band", "WordsAndMusic": "Ghost in the Groove",
              "Copyright": "CC0 1.0"},
        tempos=[(0, 0, "90 2", False), (1, 0, "60 3", True)],
        tracks=[bass, piano, drums, clarinet],
        master_bars=bars)


# ---- duet.gpx (Guitar Pro 6) -----------------------------------------------------

SECTOR = 0x1000


class Gp6Track:
    """A Guitar Pro 6 track: no instrument set and no staves; the General MIDI
    table says whether it is a drum kit, and the tuning and capo sit on the track."""

    def __init__(self, name, *, program, channel, percussion=False, tuning=None, capo=0,
                 flat=False, volume=0.795, pan=0.5, state="Default", chords=()):
        self.name, self.program, self.channel = name, program, channel
        self.percussion, self.tuning, self.capo, self.flat = percussion, tuning, capo, flat
        self.volume, self.pan, self.state = volume, pan, state
        self.chords = list(chords)

    def xml(self, track_id: int) -> str:
        table = "Percussion" if self.percussion else "Instrument"
        props = []
        if self.tuning:
            props.append(prop("CapoFret", f"<Fret>{self.capo}</Fret>"))
            props.append(prop("FretCount", "<Number>21</Number>"))
            props.append(prop("Tuning", "<Pitches>" + " ".join(map(str, self.tuning))
                              + "</Pitches>"))
            if self.flat:
                props.append(prop("TuningFlat"))
        if self.chords:
            props.append(diagrams(self.chords))
        properties = "<Properties>" + "".join(props) + "</Properties>" if props else ""
        return (f'<Track id="{track_id}"><Name>{cdata(self.name)}</Name>'
                f"<ShortName>{cdata(self.name[:5])}</ShortName><Color>80 160 220</Color>"
                f'<GeneralMidi table="{table}"><Program>{self.program}</Program><Port>0</Port>'
                f"<PrimaryChannel>{self.channel}</PrimaryChannel>"
                f"<SecondaryChannel>{self.channel}</SecondaryChannel>"
                "<ForeOneChannelPerString>false</ForeOneChannelPerString></GeneralMidi>"
                f"{channel_strip(self.volume, self.pan)}"
                f"<PlaybackState>{self.state}</PlaybackState>{properties}</Track>")


class BitWriter:
    """Bits from the most significant down, byte after byte."""

    def __init__(self) -> None:
        self.data = bytearray()
        self.used = 8

    def bit(self, value: int) -> None:
        if self.used == 8:
            self.data.append(0)
            self.used = 0
        if value:
            self.data[-1] |= 0x80 >> self.used
        self.used += 1

    def bits(self, value: int, count: int) -> None:  # the most significant bit first
        for i in reversed(range(count)):
            self.bit((value >> i) & 1)

    def bits_reversed(self, value: int, count: int) -> None:  # the least significant first
        for i in range(count):
            self.bit((value >> i) & 1)


def bcfs(files: list[tuple[str, bytes]]) -> bytes:
    """A Guitar Pro 6 file system: 4096-byte sectors, the first one unused. Each
    file is an entry sector (type 2, the name, the size, the sectors that hold
    it) followed by its data sectors."""
    sectors = [bytes(SECTOR)]
    for name, data in files:
        count = max(1, -(-len(data) // SECTOR))
        entry = bytearray(SECTOR)
        entry[0:4] = (2).to_bytes(4, "little")
        encoded = name.encode("ascii")
        entry[0x04:0x04 + len(encoded)] = encoded
        entry[0x8C:0x90] = len(data).to_bytes(4, "little")
        first = len(sectors) + 1
        for i in range(count):
            entry[0x94 + 4 * i:0x98 + 4 * i] = (first + i).to_bytes(4, "little")
        sectors.append(bytes(entry))
        for i in range(count):
            chunk = data[i * SECTOR:(i + 1) * SECTOR]
            sectors.append(chunk + bytes(SECTOR - len(chunk)))
    return b"BCFS" + b"".join(sectors)


def bcfz(data: bytes) -> bytes:
    """Compresses `data` into the chunks Guitar Pro 6 unpacks: a 0 bit and up to
    three literal bytes, or a 1 bit, a word size and an offset and length of that
    many bits that copy earlier bytes (never more than the offset)."""
    window = (1 << 12) - 1
    out = BitWriter()
    starts: dict[bytes, list[int]] = {}
    literals = bytearray()

    def flush() -> None:
        for at in range(0, len(literals), 3):
            chunk = literals[at:at + 3]
            out.bit(0)
            out.bits_reversed(len(chunk), 2)
            for byte in chunk:
                out.bits(byte, 8)
        literals.clear()

    i = 0
    while i < len(data):
        best_length = best_offset = 0
        key = data[i:i + 3]
        for start in reversed(starts.get(key, [])[-32:]):
            offset = i - start
            if offset > window:
                break
            limit = min(offset, window, len(data) - i)
            length = 0
            while length < limit and data[start + length] == data[i + length]:
                length += 1
            if length > best_length:
                best_length, best_offset = length, offset
        starts.setdefault(key, []).append(i)
        if best_length >= 4:
            flush()
            word = max(best_offset.bit_length(), best_length.bit_length())
            out.bit(1)
            out.bits(word, 4)
            out.bits_reversed(best_offset, word)
            out.bits_reversed(best_length, word)
            i += best_length
        else:
            literals.append(data[i])
            i += 1
    flush()
    return b"BCFZ" + len(data).to_bytes(4, "little") + bytes(out.data)


EB_STANDARD = [39, 44, 49, 54, 58, 63]  # lowest string first
DUET_CAPO = 2


def duet() -> bytes:
    # The mixer: the guitar quieter and to the left, the drums muted.
    # Guitar Pro 6 keeps the chord diagrams on the track (ADR-0080).
    guitar = Gp6Track("Rhythm Guitar", program=25, channel=0, tuning=EB_STANDARD,
                      capo=DUET_CAPO, flat=True, volume=0.7, pan=0.25,
                      chords=[(4, "Eb", 0, {0: 0, 1: 2, 2: 2, 3: 1, 4: 0, 5: 0})])
    drums = Gp6Track("Drums", program=0, channel=9, percussion=True, state="Mute")

    def note(string, fret, **kwargs):
        return Note(string=string, fret=fret, midi=EB_STANDARD[string] + DUET_CAPO + fret,
                    **kwargs)

    kick, snare, hat, crash = (Note(midi=key) for key in (36, 38, 42, 49))
    element_only = Note(props=[prop("Element", "<Element>1</Element>"),
                               prop("Variation", "<Variation>0</Variation>")])
    bar1 = [[Beat("Quarter", [note(0, 0), note(1, 2), note(2, 2)], elements=[chord(4)]),
             Beat("Quarter", [note(3, 0)]),
             Beat("Half", [note(4, 1, elements=["<LetRing />"])])]]
    bar2 = [[Beat("Whole", [note(5, 0)])]]
    kit1 = [[Beat("Quarter", [kick, hat]), Beat("Quarter", [hat]),
             Beat("Quarter", [snare, hat]), Beat("Quarter", [hat])]]
    kit2 = [[Beat("Half", [crash, kick]), Beat("Half", [element_only])]]
    gpif = score(
        info={"Title": "Corpus Duet", "Artist": "Ghost in the Groove", "Copyright": "CC0 1.0"},
        tempos=[(0, 0, "132", False)],
        tracks=[guitar, drums],
        master_bars=[
            {"time": "4/4", "key": (-3, "Major"), "bars": [("G2", bar1), ("Neutral", kit1)]},
            {"time": "4/4", "key": (-3, "Major"), "bars": [("G2", bar2), ("Neutral", kit2)]},
        ],
        header="<GPRevision>0</GPRevision>")
    misc = b'<?xml version="1.0" encoding="utf-8"?>\n<Misc></Misc>\n'
    parts = bytes([0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 0])  # neutral part settings
    return bcfz(bcfs([("misc.xml", misc), ("score.gpif", gpif.encode("utf-8")),
                      ("PartConfiguration", parts)]))


# ---- pitched-v6.gpx ---------------------------------------------------------------

def pitched_v6() -> bytes:
    """Guitar Pro 6 notes of an instrument without strings, a flute: each names
    its pitch class (Tone, 0 to 11 from C) and octave (Octave, counted from MIDI
    0) with the accidental it is written with, and no MIDI number or concert
    pitch. C major: C, E flat, F sharp, A. F major: B flat written as natural to
    the key, C flat, B sharp, and a G with no accidental."""
    flute = Gp6Track("Flute", program=73, channel=0)

    def note(tone: int, octave: int, accidental: str | None = "Natural") -> Note:
        elements = [f"<Accidental>{accidental}</Accidental>"] if accidental else []
        return Note(props=[prop("Tone", f"<Step>{tone}</Step>"),
                           prop("Octave", f"<Number>{octave}</Number>")], elements=elements)

    bar1 = [[Beat("Quarter", [note(0, 6)]), Beat("Quarter", [note(3, 6, "Flat")]),
             Beat("Quarter", [note(6, 6, "Sharp")]), Beat("Quarter", [note(9, 5)])]]
    bar2 = [[Beat("Quarter", [note(10, 5)]), Beat("Quarter", [note(11, 5, "Flat")]),
             Beat("Quarter", [note(0, 6, "Sharp")]), Beat("Quarter", [note(7, 5, None)])]]
    gpif = score(
        info={"Title": "Corpus Pitched 6", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0"},
        tempos=[(0, 0, "90", False)], tracks=[flute],
        master_bars=[{"time": "4/4", "bars": [("G2", bar1)]},
                     {"time": "4/4", "key": (-1, "Major"), "bars": [("G2", bar2)]}],
        header="<GPRevision>0</GPRevision>")
    misc = b'<?xml version="1.0" encoding="utf-8"?>\n<Misc></Misc>\n'
    parts = bytes([0, 0, 0, 1, 0, 0, 0, 0])  # neutral part settings
    return bcfz(bcfs([("misc.xml", misc), ("score.gpif", gpif.encode("utf-8")),
                      ("PartConfiguration", parts)]))


# ---- double-coda.gp ---------------------------------------------------------------

def double_coda() -> str:
    """1 | 2 segno | 3 segno segno | 4 da coda, da double coda | 5 D.S.S. al Double
    Coda | 6 coda | 7 double coda: played 1 2 3 4 5 3 4 7."""
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Electric Guitar", program=27,
                   staves=[{"tuning": GUITAR}])
    directions = ["", "<Target>Segno</Target>", "<Target>SegnoSegno</Target>",
                  "<Jump>DaCoda</Jump><Jump>DaDoubleCoda</Jump>",
                  "<Jump>DaSegnoSegnoAlDoubleCoda</Jump>", "<Target>Coda</Target>",
                  "<Target>DoubleCoda</Target>"]
    # Sections: one with a letter and a text, one with a letter alone.
    sections = {0: ("A", "Intro"), 5: ("B", "")}
    master_bars = []
    for measure, direction in enumerate(directions):
        bar = [[Beat("Whole", [Note(string=5, fret=measure, midi=GUITAR[5] + measure)])]]
        extra = f"<Directions>{direction}</Directions>" if direction else ""
        if measure + 1 in sections:
            extra += "<DoubleBar />"  # closing the section before the next one
        if measure in sections:
            letter, text = sections[measure]
            extra += (f"<Section><Letter>{cdata(letter)}</Letter>"
                      f"<Text>{cdata(text)}</Text></Section>")
        master_bars.append({"time": "4/4", "bars": [("G2", bar)], "extra": extra})
    return score(
        info={"Title": "Corpus Navigation", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "120 2", False)], tracks=[guitar], master_bars=master_bars)


# ---- fermatas.gp ------------------------------------------------------------------

def fermata(kind: str, offset: str, length: float = 0.5) -> str:
    """A Guitar Pro 7-8 master bar's <Fermata>: Short, Medium or Long, at an
    offset in quarter notes written as a fraction."""
    return (f"<Fermata><Type>{kind}</Type><Offset>{offset}</Offset>"
            f"<Length>{length}</Length></Fermata>")


def fermatas() -> str:
    """Fermatas on the master bar (ADR-0276), over a guitar in quarters and a
    bass in eighths. Bar 1: short at the start, medium half-way through the
    first quarter (where only the bass starts a beat), long on the last
    quarter. Bar 2, a guitar in halves and a bass whole note: short at the
    start and medium on the second quarter, where no beat starts, and a long
    one past the end of the bar."""
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Electric Guitar", program=27,
                   transpose=(0, -1), staves=[{"tuning": GUITAR}])
    bass_tuning = [28, 33, 38, 43]
    bass = Track("Bass", set_type="electricBass", set_name="Electric Bass", program=33,
                 transpose=(0, -1), staves=[{"tuning": bass_tuning}])

    def string(tuning: list[int], index: int, fret: int) -> Note:
        return Note(string=index, fret=fret, midi=tuning[index] + fret)

    guitar1 = [[Beat("Quarter", [string(GUITAR, 3, fret)]) for fret in (0, 2, 4, 5)]]
    bass1 = [[Beat("Eighth", [string(bass_tuning, 1, fret)])
              for fret in (0, 0, 2, 2, 4, 4, 5, 5)]]
    guitar2 = [[Beat("Half", [string(GUITAR, 3, 2)]), Beat("Half", [string(GUITAR, 3, 0)])]]
    bass2 = [[Beat("Whole", [string(bass_tuning, 1, 0)])]]

    def held(*items: str) -> str:
        return "<Fermatas>" + "".join(items) + "</Fermatas>"

    return score(
        info={"Title": "Corpus Fermatas", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "90 2", False)], tracks=[guitar, bass],
        master_bars=[
            {"time": "4/4", "bars": [("G2", guitar1), ("F4", bass1)],
             "extra": held(fermata("Short", "0/1"), fermata("Medium", "1/2"),
                           fermata("Long", "3/1", 1))},
            {"time": "4/4", "bars": [("G2", guitar2), ("F4", bass2)],
             "extra": held(fermata("Short", "0/1", 0), fermata("Medium", "1/1"),
                           fermata("Long", "9/2"))},
        ])


# ---- slurs.gp ---------------------------------------------------------------------

def slurs() -> str:
    """Slurs as Guitar Pro 7-8 write them, a beat's <Legato>: origin on the
    beats a slur leaves, destination on those it reaches. Bar 1: a slur over
    three quarters, then one not slurred. Bar 2: two halves slurred."""
    flute = Track("Flute", set_type="flute", set_name="Flute", program=73,
                  staves=[{}])

    def legato(origin: bool, destination: bool) -> str:
        return (f'<Legato origin="{str(origin).lower()}" '
                f'destination="{str(destination).lower()}" />')

    def note(midi: int) -> Note:
        return Note(midi=midi)

    bar1 = [[Beat("Quarter", [note(72)], elements=[legato(True, False)]),
             Beat("Quarter", [note(74)], elements=[legato(True, True)]),
             Beat("Quarter", [note(76)], elements=[legato(False, True)]),
             Beat("Quarter", [note(77)])]]
    bar2 = [[Beat("Half", [note(79)], elements=[legato(True, False)]),
             Beat("Half", [note(77)], elements=[legato(False, True)])]]
    return score(
        info={"Title": "Corpus Slurs", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "80 2", False)], tracks=[flute],
        master_bars=[{"time": "4/4", "bars": [("G2", bar)]} for bar in (bar1, bar2)])


# ---- harmonic-case.gp ------------------------------------------------------------

def harmonic_case() -> str:
    """Harmonic kinds in whatever case, as programs other than Guitar Pro write
    them: natural, ARTIFICIAL, pinch and tap, then semi, a feedback harmonic
    the model has no kind for, a kind no program writes, and a plain note."""
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Electric Guitar", program=27,
                   transpose=(0, -1), staves=[{"tuning": GUITAR}])

    def harmonic(string: int, fret: int, kind: str, at: float) -> Note:
        return Note(string=string, fret=fret, midi=GUITAR[string] + fret,
                    props=[prop("HarmonicType", f"<HType>{kind}</HType>"),
                           prop("HarmonicFret", f"<HFret>{at}</HFret>")])

    bar1 = [[Beat("Quarter", [harmonic(5, 12, "natural", 12)]),
             Beat("Quarter", [harmonic(4, 5, "ARTIFICIAL", 17)]),
             Beat("Quarter", [harmonic(3, 7, "pinch", 19)]),
             Beat("Quarter", [harmonic(2, 2, "tap", 14)])]]
    bar2 = [[Beat("Quarter", [harmonic(5, 3, "semi", 15)]),
             Beat("Quarter", [harmonic(4, 7, "Feedback", 12)]),
             Beat("Quarter", [harmonic(3, 5, "squeal", 12)]),
             Beat("Quarter", [Note(string=2, fret=4, midi=GUITAR[2] + 4)])]]
    return score(
        info={"Title": "Corpus Harmonic Case", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "100 2", False)], tracks=[guitar],
        master_bars=[{"time": "4/4", "bars": [("G2", bar)]} for bar in (bar1, bar2)])


# ---- rasgueado.gp -----------------------------------------------------------------

def rasgueado() -> str:
    """A rasgueado, which the model has no place for (ADR-0277): a chord strummed
    finger by finger, then the same chord plain."""
    guitar = Track("Guitar", set_type="classicalGuitar", set_name="Nylon Guitar",
                   program=24, transpose=(0, -1), staves=[{"tuning": GUITAR}])
    chord = [(1, 3), (2, 2), (3, 0), (4, 1)]

    def notes() -> list[Note]:
        return [Note(string=s, fret=f, midi=GUITAR[s] + f) for s, f in chord]

    bar = [[Beat("Half", notes(), props=[prop("Rasgueado", "<Rasgueado>ii_1</Rasgueado>")]),
            Beat("Half", notes())]]
    return score(
        info={"Title": "Corpus Rasgueado", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "90 2", False)], tracks=[guitar],
        master_bars=[{"time": "4/4", "bars": [("G2", bar)]}])


# ---- wah.gp -----------------------------------------------------------------------

def wah() -> str:
    """The wah pedal put open and closed (ADR-0429): a note with the pedal open, one
    with it closed, a rest that opens it again, a note with no mark; then a bar with
    a word the model does not know, which leaves the pedal where it was."""
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Electric Guitar",
                   program=27, transpose=(0, -1), staves=[{"tuning": GUITAR}])

    def one(string: int, fret: int) -> list[Note]:
        return [Note(string=string, fret=fret, midi=GUITAR[string] + fret)]

    bar1 = [[Beat("Quarter", one(3, 7), elements=["<Wah>Open</Wah>"]),
             Beat("Quarter", one(3, 7), elements=["<Wah>Closed</Wah>"]),
             Beat("Quarter", elements=["<Wah>Open</Wah>"]),
             Beat("Quarter", one(3, 9))]]
    bar2 = [[Beat("Quarter", one(2, 5), elements=["<Wah>Halfway</Wah>"]),
             Beat("Quarter", one(2, 5)),
             Beat("Half", one(2, 7))]]
    return score(
        info={"Title": "Corpus Wah", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "100 2", False)], tracks=[guitar],
        master_bars=[{"time": "4/4", "bars": [("G2", bar)]} for bar in (bar1, bar2)])


# ---- simile.gp --------------------------------------------------------------------

def simile() -> str:
    """Measure repeats (ADR-0102): 1 | % | 3 | 4 | %% (two measures) | 7, played
    1 1 3 4 3 4 7. Guitar Pro keeps a whole rest in a bar with a simile mark."""
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Electric Guitar", program=27,
                   transpose=(0, -1), staves=[{"tuning": GUITAR}])

    def riff(*frets):
        return [[Beat("Quarter", [Note(string=1, fret=f, midi=GUITAR[1] + f)]) for f in frets]]

    rest = [[Beat("Whole")]]
    bars = [("G2", riff(3, 5, 3, 5)), ("G2", rest, "Simple"), ("G2", riff(7, 5, 3, 5)),
            ("G2", riff(2, 3, 5, 7)), ("G2", rest, "FirstOfDouble"),
            ("G2", rest, "SecondOfDouble"),
            ("G2", [[Beat("Whole", [Note(string=1, fret=3, midi=GUITAR[1] + 3)])]])]
    return score(
        info={"Title": "Corpus Simile", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "120 2", False)], tracks=[guitar],
        master_bars=[{"time": "4/4", "bars": [bar]} for bar in bars])


# ---- sound-change.gp ---------------------------------------------------------------

def sound_change() -> str:
    """A track's sound changing (ADR-0208): the guitar starts clean, turns to
    the overdriven sound halfway through measure 2 and back to the clean one
    halfway through measure 3, after an automation naming no sound of the
    track; the drums' automation in measure 2 changes a kit."""
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Clean Guitar", program=27,
                   transpose=(0, -1), staves=[{"tuning": GUITAR}],
                   sounds=[("Overdriven Guitar", 29)],
                   sound_changes=[(0, 0, "Clean Guitar"), (1, 0.5, "Overdriven Guitar"),
                                  (2, 0, "Missing Guitar"), (2, 0.5, "Clean Guitar")])
    drums = Track("Drums", set_type="drumKit", set_name="Drums", program=0, staves=[{}],
                  articulations=[("snare", 38)], sounds=[("Brushes", 40)],
                  sound_changes=[(1, 0, "Brushes")])
    riff = [[Beat("Quarter", [Note(string=1, fret=f, midi=GUITAR[1] + f)]) for f in (3, 5, 7, 5)]]
    kit = [[Beat("Half", [Note(articulation=0)]), Beat("Half", [Note(articulation=0)])]]
    return score(
        info={"Title": "Corpus Sound Change", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "120 2", False)], tracks=[guitar, drums],
        master_bars=[{"time": "4/4", "bars": [("G2", riff), ("Neutral", kit)]}
                     for _ in range(3)])


# ---- rig-chain.gp -----------------------------------------------------------------

def rig_chain() -> str:
    """A guitar whose sound holds an effect chain (ADR-0433): a drive pedal, an amp
    (its cabinet follows), a graphic equaliser with a band moved, a bypassed wah, a
    chorus, a reverb, the input's volume and pan, and a pedal with no counterpart; a
    bass whose chain is only the input's volume and pan and a flat equaliser, which
    gets no rig; and a guitar of clean amp and a seven-band pedal equaliser moved."""
    riff = [[Beat("Quarter", [Note(string=1, fret=f, midi=GUITAR[1] + f)]) for f in (3, 5, 7, 5)]]
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Overdriven Guitar", program=29,
                   transpose=(0, -1), staves=[{"tuning": GUITAR}],
                   chain=[("I01_VolumeAndPan", [0.76, 0.5], False),
                          ("E03_OverdriveScreamer", [0.85, 0, 0.67], False),
                          ("A10_StackClassic", [0.45, 0, 0, 0.63, 0.37, 0.39, 0.39, 0.71], False),
                          ("M08_GraphicEQ10Band",
                           [0, 0, 0.5, 0.5, 0.5, 0.5, 0.5, 0.75, 0.5, 0.5, 0.5, 0.5, 0.5], False),
                          ("E12_WahCry", [0.5, 0.5], True),
                          ("M13_ModulationDigitalChorus", [0.28, 0.5, 0.5, 0.64], False),
                          ("E99_PitchOctaver", [0.5, 0.5], False),
                          ("M04_StudioReverbRoomAmbience", [1, 0.3, 0.4, 0.5, 0.2], False)])
    bass = Track("Bass", set_type="electricGuitar", set_name="Clean Bass", program=33,
                 staves=[{"tuning": GUITAR}],
                 chain=[("I01_VolumeAndPan", [0.76, 0.5], False),
                        ("E30_EqGEq", [0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.685714], False),
                        ("M06_DynamicAnalogDynamic", [0, 0, 0.8, 0, 0.4, 0.6, 0.5, 0.5], True)])
    clean = Track("Clean", set_type="electricGuitar", set_name="Clean Guitar", program=27,
                  staves=[{"tuning": GUITAR}],
                  chain=[("A02_ComboAmericanClean", [0.73, 0.54, 0.58, 0.29, 0, 0, 0], False),
                         ("E30_EqGEq", [0.5, 0.5, 0.5, 0.5, 0.5, 0.9, 0.5, 0.3], False),
                         ("E31_EqBEq", [0.65, 0.6, 0.6, 0.67, 0.33, 0.61, 0.7, 0.63], False),
                         ("E23_TremoloOpto", [0.64285, 0.13329], False)])
    studio = Track("Studio", set_type="electricGuitar", set_name="Studio Guitar", program=27,
                   staves=[{"tuning": GUITAR}],
                   chain=[("M08_GraphicEQ10Band",
                           [0, 0, 0.5, 0.5, 0.5, 0.5, 0.5, 0.75, 0.5, 0.5, 0.5, 0.5, 0.5], False),
                          ("M07_DynamicClassicDynamic", [0.38571, 0.2238, 0.54761], False),
                          ("M04_StudioReverbRoomAmbience", [1, 0.3, 0.4, 0.5, 0.2], False)])
    drive = [("E03_OverdriveScreamer", [0.85, 0, 0.67], False)]
    switch = Track("Switch", set_type="electricGuitar", set_name="Clean Guitar", program=27,
                   staves=[{"tuning": GUITAR}],
                   chain=[("A02_ComboAmericanClean", [0.73, 0.54, 0.58, 0.29, 0, 0, 0], False)],
                   sounds=[("Crunch Guitar", 29), ("Plain Guitar", 27)],
                   sound_chains={"Crunch Guitar": drive + [
                       ("A10_StackClassic", [0.45, 0, 0, 0.63, 0.37, 0.39, 0.39, 0.71], False)]},
                   sound_changes=[(0, 0, "Clean Guitar"), (1, 0, "Crunch Guitar"),
                                  (2, 0.5, "Plain Guitar"), (3, 0, "Crunch Guitar"),
                                  (3, 0.5, "Crunch Guitar")])
    names = [f"Sound {n}" for n in range(1, 11)]
    many = Track("Many", set_type="electricGuitar", set_name="Sound 0", program=27,
                 staves=[{"tuning": GUITAR}], chain=drive,
                 sounds=[(name, 27) for name in names],
                 sound_chains={name: drive for name in names},
                 sound_changes=[(bar, position, name) for name, (bar, position) in
                                zip(names, [(b, p) for b in range(4) for p in (0, 0.25, 0.5, 0.75)])])
    plain = Track("Plain", set_type="electricGuitar", set_name="Plain Guitar", program=27,
                  staves=[{"tuning": GUITAR}])
    return score(
        info={"Title": "Corpus Rig Chain", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "120 2", False)], tracks=[guitar, bass, clean, studio, plain, switch, many],
        master_bars=[{"time": "4/4", "bars": [("G2", riff)] * 7} for _ in range(4)])


# ---- reported-losses.gp ------------------------------------------------------------

def reported_losses() -> str:
    """What other editors' importers are reported to lose: bends one after the
    other on the same string, each its own; harmonics with vibrato; tenuto and
    portato marks; text with accents."""
    guitar = Track("Guitarra rítmica", set_type="electricGuitar", set_name="Electric Guitar",
                   program=27, transpose=(0, -1), staves=[{"tuning": GUITAR}])

    def fretted(string: int, fret: int, **kwargs) -> Note:  # in standard tuning, no capo
        return Note(string=string, fret=fret, midi=GUITAR[string] + fret, **kwargs)

    def bent(origin, destination, middle=None):
        props = [prop("Bended"), prop("BendOriginValue", f"<Float>{origin}</Float>"),
                 prop("BendOriginOffset", "<Float>0</Float>")]
        if middle is not None:
            props += [prop("BendMiddleValue", f"<Float>{middle}</Float>"),
                      prop("BendMiddleOffset1", "<Float>30</Float>"),
                      prop("BendMiddleOffset2", "<Float>60</Float>")]
        props += [prop("BendDestinationValue", f"<Float>{destination}</Float>"),
                  prop("BendDestinationOffset", "<Float>100</Float>")]
        return fretted(3, 7, props=props)

    # A full bend twice, a bend and release, a pre-bend: four notes, four bends.
    bar1 = [[Beat("Quarter", [bent(0, 100)]), Beat("Quarter", [bent(0, 100)]),
             Beat("Quarter", [bent(0, 0, middle=100)]), Beat("Quarter", [bent(100, 100)])]]
    # A natural harmonic with slight vibrato, an artificial one with wide.
    bar2 = [[Beat("Half", [fretted(5, 12, props=[prop("HarmonicType", "<HType>Natural</HType>"),
                                                 prop("HarmonicFret", "<HFret>12</HFret>")],
                                   elements=["<Vibrato>Slight</Vibrato>"])]),
             Beat("Half", [fretted(4, 5, props=[prop("HarmonicType", "<HType>Artificial</HType>"),
                                                prop("HarmonicFret", "<HFret>12</HFret>")],
                                   elements=["<Vibrato>Wide</Vibrato>"])])]]
    # Tenuto (16), portato (tenuto and staccato, 17), an accent with a tenuto
    # (8 and 16), a plain note.
    bar3 = [[Beat("Quarter", [fretted(2, 5, elements=["<Accent>16</Accent>"])]),
             Beat("Quarter", [fretted(2, 7, elements=["<Accent>17</Accent>"])]),
             Beat("Quarter", [fretted(3, 5, elements=["<Accent>24</Accent>"])]),
             Beat("Quarter", [fretted(3, 7)])]]
    return score(
        info={"Title": "Corpus Pérdidas", "SubTitle": "Canción del ñandú",
              "Artist": "Ghost in the Groove", "Album": "Été", "Copyright": "CC0 1.0",
              "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "90 2", False)],
        tracks=[guitar],
        master_bars=[
            {"time": "4/4", "key": (0, "Major"), "bars": [("G2", bar1)],
             "extra": (f"<Section><Letter>{cdata('A')}</Letter>"
                       f"<Text>{cdata('Introducción')}</Text></Section>")},
            {"time": "4/4", "key": (0, "Major"), "bars": [("G2", bar2)]},
            {"time": "4/4", "key": (0, "Major"), "bars": [("G2", bar3)]},
        ])


# ---- whammy-bar.gp, whammy-bar-v6.gpx ------------------------------------------------

def whammy(origin: float, middle: float, destination: float,
           offsets: tuple[float, float, float, float] = (0, 50, 50, 100)) -> str:
    """A Guitar Pro 7-8 <Whammy>: values in hundredths of a tone (-100 a whole
    tone down), offsets in percent of the beat; every attribute written."""
    first, middle1, middle2, last = offsets
    return (f'<Whammy originValue="{origin:.6f}" middleValue="{middle:.6f}" '
            f'destinationValue="{destination:.6f}" originOffset="{first:.6f}" '
            f'middleOffset1="{middle1:.6f}" middleOffset2="{middle2:.6f}" '
            f'destinationOffset="{last:.6f}" />')


def bar_vibrato(strength: str) -> str:
    """Vibrato played with the whammy bar over a whole beat."""
    return prop("VibratoWTremBar", f"<Strength>{strength}</Strength>")


def whammy_bar() -> str:
    """Guitar Pro 7-8 whammy bar (ADR-0060) as a beat's <Whammy>: a dip, a dive,
    a pre-dive released and a raise held; then vibrato with the bar over a chord,
    over a note that has a vibrato of its own, and a beat without."""
    guitar = Track("Guitar", set_type="electricGuitar", set_name="Electric Guitar", program=27,
                   transpose=(0, -1), staves=[{"tuning": GUITAR}])

    def note(string: int, fret: int, **kwargs) -> Note:
        return Note(string=string, fret=fret, midi=GUITAR[string] + fret, **kwargs)

    bar1 = [[Beat("Quarter", [note(3, 7)], elements=[whammy(0, -100, 0)]),
             Beat("Quarter", [note(3, 7)], elements=[whammy(0, -250, -500, (0, 35, 35, 100))]),
             Beat("Quarter", [note(3, 7)], elements=[whammy(-100, -100, 0)]),
             Beat("Quarter", [note(3, 7)], elements=[whammy(0, 50, 0, (0, 30, 60, 100))])]]
    bar2 = [[Beat("Half", [note(2, 9), note(3, 9)], props=[bar_vibrato("Wide")]),
             Beat("Quarter", [note(4, 10, elements=["<Vibrato>Wide</Vibrato>"])],
                  props=[bar_vibrato("Slight")]),
             Beat("Quarter", [note(4, 12)])]]
    return score(
        info={"Title": "Corpus Whammy Bar", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "100 2", False)], tracks=[guitar],
        master_bars=[{"time": "4/4", "bars": [("G2", bar)]} for bar in (bar1, bar2)])


def whammy_bar_v6() -> bytes:
    """Guitar Pro 6 whammy bar as a beat's properties, offsets left out where
    Guitar Pro leaves them at their defaults: a dip with no offsets, a pre-dive
    released with middle offsets but no middle value, and a dive and return
    with every offset; a bend with a middle value and no offsets; vibrato with
    the bar."""
    guitar = Gp6Track("Guitar", program=29, channel=0, tuning=GUITAR)

    def note(string: int, fret: int, **kwargs) -> Note:
        return Note(string=string, fret=fret, midi=GUITAR[string] + fret, **kwargs)

    def bar(**values: float) -> list[str]:
        names = {"origin": "OriginValue", "middle": "MiddleValue",
                 "destination": "DestinationValue", "origin_at": "OriginOffset",
                 "middle1": "MiddleOffset1", "middle2": "MiddleOffset2",
                 "destination_at": "DestinationOffset"}
        return [prop("WhammyBar")] + [prop("WhammyBar" + names[key], f"<Float>{value}</Float>")
                                      for key, value in values.items()]

    bend = [prop("Bended"), prop("BendOriginValue", "<Float>0</Float>"),
            prop("BendMiddleValue", "<Float>100</Float>"),
            prop("BendDestinationValue", "<Float>50</Float>")]
    bar1 = [[Beat("Quarter", [note(3, 7)], props=bar(origin=0, middle=-100, destination=0)),
             Beat("Quarter", [note(3, 7)],
                  props=bar(origin=-100, destination=0, middle1=25, middle2=25)),
             Beat("Quarter", [note(3, 7)],
                  props=bar(origin=-100, middle=-300, destination=0, middle1=25, middle2=51,
                            destination_at=75)),
             Beat("Quarter", [note(3, 7, props=bend)])]]
    bar2 = [[Beat("Whole", [note(4, 10)], props=[bar_vibrato("Wide")])]]
    gpif = score(
        info={"Title": "Corpus Whammy Bar 6", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0"},
        tempos=[(0, 0, "100", False)], tracks=[guitar],
        master_bars=[{"time": "4/4", "bars": [("G2", bar)]} for bar in (bar1, bar2)],
        header="<GPRevision>0</GPRevision>")
    misc = b'<?xml version="1.0" encoding="utf-8"?>\n<Misc></Misc>\n'
    parts = bytes([0, 0, 0, 1, 0, 0, 0, 0])  # neutral part settings
    return bcfz(bcfs([("misc.xml", misc), ("score.gpif", gpif.encode("utf-8")),
                      ("PartConfiguration", parts)]))


# ---- fingers.gp ----------------------------------------------------------------------

def fingers() -> str:
    """The fingers that play each note (ADR-0093): the fretting hand's in
    <LeftFingering>, the plucking hand's in <RightFingering>, each a letter from
    the thumb to the little finger (P, I, M, A, C); a chord fingered note by
    note, an open string plucked only, a note fretted with the thumb and a note
    with neither."""
    guitar = Track("Classical Guitar", set_type="classicalGuitar", set_name="Nylon Guitar",
                   program=24, transpose=(0, -1), staves=[{"tuning": GUITAR}])

    def fingered(string: int, fret: int, left: str = "", right: str = "") -> Note:
        elements = []
        if left:
            elements.append(f"<LeftFingering>{left}</LeftFingering>")
        if right:
            elements.append(f"<RightFingering>{right}</RightFingering>")
        return Note(string=string, fret=fret, midi=GUITAR[string] + fret, elements=elements)

    # Frets 1 to 4 on the A string, a finger each, plucked thumb to ring.
    bar1 = [[Beat("Quarter", [fingered(1, fret, left, right)])
             for fret, left, right in ((1, "I", "P"), (2, "M", "I"), (3, "A", "M"),
                                       (4, "C", "A"))]]
    # A C major chord, the open G plucked only; the low F sharp fretted with
    # the thumb over the neck; a note with no fingering.
    bar2 = [[Beat("Half", [fingered(1, 3, "A", "P"), fingered(2, 2, "M", "I"),
                           fingered(3, 0, right="M"), fingered(4, 1, "I", "A")]),
             Beat("Quarter", [fingered(0, 2, "P")]),
             Beat("Quarter", [fingered(5, 0)])]]
    return score(
        info={"Title": "Corpus Fingers", "Artist": "Ghost in the Groove",
              "Copyright": "CC0 1.0", "Tabber": "Ghostnote contributors"},
        tempos=[(0, 0, "80 2", False)], tracks=[guitar],
        master_bars=[{"time": "4/4", "bars": [("G2", bar)]} for bar in (bar1, bar2)])


FILES = {
    "guitar-techniques.gp": lambda: gp_file(guitar_techniques()),
    "fingers.gp": lambda: gp_file(fingers()),
    "whammy-bar.gp": lambda: gp_file(whammy_bar()),
    "whammy-bar-v6.gpx": whammy_bar_v6,
    "reported-losses.gp": lambda: gp_file(reported_losses()),
    "double-coda.gp": lambda: gp_file(double_coda()),
    "simile.gp": lambda: gp_file(simile()),
    "rasgueado.gp": lambda: gp_file(rasgueado()),
    "wah-beats.gp": lambda: gp_file(wah()),
    "fermatas.gp": lambda: gp_file(fermatas()),
    "slurs.gp": lambda: gp_file(slurs()),
    "harmonic-case.gp": lambda: gp_file(harmonic_case()),
    "sound-change.gp": lambda: gp_file(sound_change()),
    "rig-chain.gp": lambda: gp_file(rig_chain()),
        "band.gp": lambda: gp_file(band(), part_configuration(BAND_PARTS)),
    "duet.gpx": duet,
    "pitched-v6.gpx": pitched_v6,
}


def main() -> None:
    for name, make in FILES.items():
        (HERE / name).write_bytes(make())
        print(f"wrote {name}")


if __name__ == "__main__":
    main()
