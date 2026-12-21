# 0470. A percussion stroke's facts, said once

- Status: Accepted
- Date: 2026-12-20

## Context

ADR-0458 gave a drum note a stroke id beside its output key, and core a row for
each stroke (`drumSound()`): name, group, output key, kit piece. What the row did
not say was where the stroke is written, with which head, and what it stops. Each
reader kept a table of its own:

- notation, a map from id to staff step, head and foot (45 ids);
- MusicXML export, a map from key to note name and head (19 keys) and a list of
  47 names, looked up by the key and not by the stroke;
- the built-in synth and the SoundFont adapter, each a hand-written list of
  what a hi-hat stops;
- the window, twelve kit piece names that were not the strokes' names.

They had already drifted. The cowbell tips (100, 101, 103) were drawn on the
middle line though their pieces sit in the second space with a diamond; the
click target of a note used the key where the drawing used the id; MusicXML wrote
a splash, a china or a conga on the default C5 and a rimshot or a half-open hat
without the diamond the score draws; the open hat was stopped by 92 and 46 in
one bank and by 42, 44 and 92 in the other.

## Decision

1. **One row per stroke in core.** `DrumSound` carries, besides its name, group,
   output and piece:
   - `step`: where it is written, in half staff spaces below the top line of a
     five-line staff (4 is the middle line), as notation counts them;
   - `head`: `DrumHead` (normal, x, diamond, circled x), a core enum. Notation
     draws the circled x as an x until the font has the glyph;
   - `foot`: played with a foot (stems down when hands and feet share a staff);
   - `cuts` and `silent`: the output key a hit stops while it rings, and whether
     the hit is only a choke and sounds nothing.

   The table is a `constexpr` array of rows in order of id, checked at compile
   time, with a compile-time index by id. A stroke is one row.
2. **A variant takes its piece's place** unless its row gives one of its own. This
   fixes the cowbell tips. One rule for an id with no row (`drumKnown()` says so):
   the middle line, a normal head, no foot, no cut, named "Unmapped".
3. **What a stroke stops is the row's.** The closed, pedal, half-open and open hat
   stop the output key of a ringing open or half-open hat (46), General MIDI's
   exclusive hi-hat class; the muted triangle stops the open one (81); the
   chokes (94 to 98) stop their piece's key and play nothing. Both the built-in
   synth and the SoundFont adapter read `cuts` and `silent`, so the banks
   agree. (The synth had not stopped the open hat for a closed or pedal hat; the
   SoundFont had not stopped it for a new open hat. Both now do.)
4. **Readers read the row.** Notation takes the step, head and foot of
   `drumSound(drumId(note))` for the drawing, the click target and the caret's
   lanes; its own drum map is gone. MusicXML export finds a note's display
   (step and octave from the row's step, notehead from its head) by the stroke
   id, and the name of a drum instrument from the row; MusicXML import of a
   drum note with neither key nor instrument reads its staff position and head
   back through `drumIdAt()`, the inverse of the same rows. io still does not
   use notation: it uses core.
5. **A kit piece is named as its stroke.** `drumPieces()` keeps the twelve keys of
   the caret lanes and takes their names from the rows ("Kick" for "Bass drum",
   "High crash" for "Crash cymbal", "Ride" for "Ride cymbal"). Their Spanish
   names are the strokes' in the window's translation context.
6. **A test walks every id.** Every id has a place, a head and a group, variants
   sit with their piece, every row's position reads back to a key through
   `drumIdAt()`, the cut classes are as above, and the app's Spanish file has
   every stroke and group name. A stroke added without one of these fails there.
7. **A stroke's lane is asked once.** `drumLane(note)` is the lane (1 is the
   top) of a note's stroke through `drumLaneKey()`, `drumLaneOf(key)` the lane of
   a lane key and `drumLaneKeyAt(lane)` the key of a lane, all in core. No caller
   searches `drumPieces()` for a pitch: the pitch is the key that sounds and no
   longer says the stroke (a rimshot sounds key 40, a half-open hat key 46).
   **A note with no lane** (a conga, a shaker: the kit has twelve lanes and many
   more strokes) has lane 0 and sorts after the lanes (`drumLaneOrder()` is the
   number of lanes). Drum entry already put such notes after the lanes; the
   piano roll put them in lane 1, the crash's. The roll is to do as entry does:
   a drum note with no lane is not made a crash, it keeps its row and goes after
   the lanes when a beat sorts its notes. The callers in the entry, the roll,
   the score document, the notes lane, the edit steps and the CLI move to these
   functions as the work that holds those files lands; the first slice that
   moved them is the notation's caret and the percussion pane.

8. **One recipe from a stroke to a note.** `drumNote(id)` is the note of a
   stroke: the key it sounds as the pitch and, when that key alone does not say
   the stroke (a rimshot sounds key 40, a shaker key 70), the id as the
   articulation. A reader that knows a General MIDI key calls
   `drumNoteOfKey(key)`: keys 27 to 87 that the table names are strokes of their
   own (key 82 is the shaker, so a shaker is one note whichever file it came
   from), and any other key, and every extended id from 91 up, is only the key
   it sounds; the extended ids are no universal MIDI assignments. A format with
   General MIDI keys only writes `drumExchangeKey(id)`: the stroke's own id when
   that is one of those keys, else the key it sounds, so a file that is read
   and written keeps its keys. "A key that names exactly one source implies it"
   (`impliedDrumSource()`) is core's too. MusicXML reads and writes through
   these. The MIDI importer and exporter and the Guitar Pro importer, which
   still build their notes by hand, and drum entry's own copy of the recipe,
   move to them as the work that holds those files lands, the exporter
   together with the importer so that no key is read as a stroke that is
   written as another. Guitar Pro 6's element table and its inline list of
   variations, which disagree about the two crashes (element 12 is the key 49
   in one and the stroke 57 in the other), become one table of strokes then.

9. **A writer says what it drops of a kit.** The MusicXML export names, for a
   drum track, a kit mixer (group levels), brushes, a source map and strokes it
   can only write as the key they sound (a rimshot as an electric snare). The
   writer conformance suite has a drum feature for each; the native file keeps
   them, and the MIDI export, which names none yet, has them among the known
   losses until the file that holds its warnings is free. The checks that a kit
   is well formed (levels in range, a source within the map, an articulation
   that is a known stroke) belong to `well_formed.cpp`, which another change
   holds; they follow it.

This amends ADR-0458's "the local notation map chooses the staff position and
head independently of the sample bank": the table is core's now, not
notation's. The independence of the sound bank stays: a bank sounds a stroke's
output key and never says where it is written.

## Consequences

- A new stroke adds one row; the tests say which names are still missing.
- MusicXML export writes a different instrument name for a drum (the stroke's
  name: "Kick", not "Bass Drum 1") and an unknown key on the middle line (B4)
  instead of C5. Nobody reads either back.
- The caret editor's lane label (`caret_editor.cpp`) still holds its own
  translation list of the twelve old piece names; "Kick", "High crash" and
  "Ride" show in English there until that file is free of other work.
- The built-in synth keeps its own table of timbres by output key (what a
  stroke sounds like); only what a stroke stops moved.
