# 0231. Measures read in a compact notation, written back by a step

- Status: Accepted
- Date: 2026-12-02

## Context

The chat's `read` tool is `ghostnote-cli read` in another wrapper
(`docs/chat-study.md`, section 5): it reads measures into a model's context,
where every byte is paid for, and the model changes them with the steps of
`ghostnote-cli edit`. The only reading of a song's measures was `dump --json`:
its whole model, about 400 bytes a measure and track of music, in names no
step takes. A model that read it would have to translate each note into
steps of another form, and could not read a range or some of the tracks.
Finding a note, a technique or an issue meant reading the whole song.

## Decision

1. **`ghostnote-cli read FILE [--measures FIRST LAST] [--tracks T...]`**
   prints lines that are edit steps: `tuning` for each fretted staff read,
   `tempo` when the range starts the song and its tempo is not 120 to the
   quarter, then measure by measure what its header holds — the time and key
   where they change, and at the first measure read unless they are 4/4 and
   C major; `feel`, `tempo-from`, `repeat`, `ending`, `sign`, `jump`,
   `barline`, `section`, and the `mix-change`s of the tracks read — and one
   `write` step for each staff. With `--json`, the lines in an array, with
   the range and the song's measure count.
2. **`write <track>[.<staff>] <m> [<measure>]`** replaces that staff's
   measure with the measure written, as one undo step (`Write measure`); it
   changes nothing when the measure is already that, and nothing written
   empties it. Run on a song with the same tracks and as many measures, the
   lines `read` prints give back the measures read: their headers, the
   tracks' mix changes and every staff's content.
   A tuning mark changes the effective tuning through the next mark. Following
   notes keep their pitches and find new positions in the same undo step, as
   when changing the tuning at the caret (ADR-0201). The first measure sets the
   staff's starting tuning. A tuning must match the staff's number of strings.
3. **A measure in the notation**: its clef, tuning and simile changes first
   (`clef=bass`, `tuning=D2,A2,D3,G3,B3,E4`, `simile=one`), then its voices
   separated by `|`. A voice is words in order:
   - a duration as the steps write it (`4`, `8.`, `8*3:2`, `breve`), which
     holds until the next one; each voice starts with one;
   - a dynamic (`ppp` to `fff`), which holds for the notes after it until
     the next one; each voice starts at `mf`;
   - a beat: its grace notes, its notes, its marks. A rest is `r`; notes
     sounding together are joined by `+`. A note is `string:fret` on a
     fretted staff, its pitch the one the fret sounds spelled in the key,
     with `=pitch` after it when it is spelled otherwise (`6:8=A#2`); a pitch
     (`C#4`, `Bb3`) elsewhere; a drum's key (`d38`) on a drum kit's track.
     Grace notes come before the beat in braces, their duration first:
     `{8,5:2}` before the beat, `{8,5:2,on}` on it.
   - A note's marks follow it after `/`: `t` tied, `h` hammer-on or
     pull-off, `b=bend:200` (or `release`, `pre-bend`, `pre-release`, or the
     curve's points, `b=0:0;60:200`), `sib` `sia` slides into it from below
     and above, `ss` `sl` `sod` `sou` slides out of it (shift, legato,
     downwards, upwards), `v` `vw` vibrato, `pm` palm mute, `x` dead note,
     `g` ghost note, `lr` let ring, `st` staccato, `sti` staccatissimo, `ten`
     tenuto, `ac` `mc` accent and marcato, an ornament by its step's name
     (`turn`), `tr=2` or `tr=2:16` a trill, `hm=natural:12` a harmonic
     (without the fret, where the `harmonic` step touches it: a natural one
     at the note's own fret, refused when it has no node, the others an
     octave above),
     `fi=1` to `fi=5` the finger that frets it, `pl=p` the one that plucks
     it, and a dynamic when the note's is not the one held.
   - A beat's marks follow it in brackets, separated by commas, named as
     their steps are: `[pick=down,strum=up,tremolo=16,whammy=dive:200,
     bass=slap,cresc,dim,fermata=long,slur,ottava=8va,pedal=down,
     breath=comma,chord="Am7":x02010,text="let ring",lyrics="Hel"-;"Oh"_,
     room=0.5]`. A chord's diagram is its frets from the lowest string, as
     guitarists write them, a dash between them when one has two digits,
     `@5` after them when the grid starts at another fret than they give.
     Lyrics are a syllable a verse, `-` after one that joins the next, `_`
     after one held over the notes after it.
   What it leaves out is what a new song has: the time 4/4, the key of
   C major, the tempo 120 to the quarter, the dynamic mf, an empty voice.
4. **The tempo steps write every change read**: `tempo <bpm> [beat <d>]`,
   `tempo-from <m> <bpm|none> [at <n/d>] [beat <d>] [gradual]`. A tempo
   new to the song that names no beat counts in the one in force before it; `read` names the
   beat only where a change counts in another.
5. **`ghostnote-cli find FILE`** filters in Ghostnote and prints the matches
   only, with how many there are: `--notes` (a pitch `E4`, a pitch in any
   octave `E`, a string and fret `6:3`, a drum's key `d38`), `--technique`
   (a mark by its name above, a dynamic, or `grace`), `--sections`,
   `--section NAME` (only its measures; alone, the section), `--issues`
   (validation's), with `--measures` and `--tracks` as `read` takes them. A
   beat is printed where the steps find it — the staff, the measure, the
   beat from 0 as the caret step counts it, `v2` for another voice — then
   in the notation: `0 0 4: 4 3:2/b=0:0;60:200/v[cresc]`.
6. **Malformed notation is a step written wrong** (ADR-0230): the write
   step's form, the word that is wrong, and the marks allowed where a mark
   is not known.
7. **Held by tests**: every measure of every corpus file is written and read
   back as it was; the lines `read` prints rebuild every corpus song's
   measure headers, mix changes and staves in a song emptied of them; and
   `tests/cli/read_budget.py` holds `read` to at most a third of what
   `dump --json` prints of the same measures (the song with only those
   measures: its tempo, tracks and staves with them, without the credits),
   for the whole song and for one measure, and runs each file's lines on it
   to see that nothing changes.

## Consequences

- On the corpus `read` prints 0.07 to 0.23 of `dump --json`'s bytes for
  songs of music, and 0.32 for the navigation test whose measures hold one
  whole note each, where a line's own words weigh most. A model reads the
  steps it writes.
- On the large song (20 tracks of 500 measures), in a release build,
  reading four measures of every track takes 0.65 ms (6.0 KB of text), of
  one track 30 us, and running the 80 lines back 0.37 ms, under the chat's
  5 ms for a read; the whole song takes 78 ms and is 724 KB, against 8.7 MB
  from `dump --json` (`bench -- "[read]"`, `docs/performance.md`).
- The notation is one more grammar to learn: a wrong word is answered with
  the right ones, and the help of `edit` by sections (the next box of the
  roadmap) gives it a section of its own.
- Tempos that are not whole beats per minute are rounded, as the tempo
  steps take them. The song's credits, its layout (breaks, spacing), its
  named loops and the tracks' names, instruments and mix are not measures:
  `read` leaves them to the song's summary and the steps that set them.
- A new field of a measure needs its word in the notation, or the round
  trip on the corpus fails.
