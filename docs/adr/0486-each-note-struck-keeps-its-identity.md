# 0486. Each note struck keeps an identity, so a unison on two strings is two notes

- Status: Accepted
- Date: 2026-12-23

## Context

A guitar plays one key on two strings at once: a unison, or the open string
against its fretted twin. Playback joined the two. The sequence released and
struck a key again when any note of its track took it, kept one count of the
notes sounding on it, and named a note by its key in every event after its
attack. So of two strings struck together only the first reached the sound; one
struck later ended the other; the bend, the hammer-on or the release of one
reached both. Every holder of notes after the sequence (the notes held while a
track is muted, a track with several programs, a rig's pitch layers, the
sampler, the synthesizer) had one place for each key and lost the second note
again.

Some sounds can only answer by key: a SoundFont's channel has one note of each,
as a piano has one string to strike and a drum kit one piece.

## Decision

**Each strike has a number of its own in its track, `NoteStrike::id`, from its
attack to its release, and every event and every sound names a note by its key
and that number.**

- **One strike, one number.** A tie and a joined note (ADR-0070) keep the
  number of the note they sound on; each stroke of a tremolo takes a new one. A
  bend or a release that comes late names a strike that is over and reaches
  nothing. Numbers are taken in turn, 16 bits, never 0 (a note known by its key alone, such as the metronome's)
  and never one still held, so going round after 65 535 strikes confuses none.
- **What the sequence joins.** Two notes are one strike when they are on the
  same string, or both on none, with the same key and start. A key struck again
  on its string is let go first. On another string it is another note. Notes on
  no string (keyboards, percussion, plain notation) share their keys as before,
  so their events do not change.
- **Strings.** That a string has one note at a time is kept by the sound, not by
  the sequence: `soundByString()` ends what a string was playing when it is
  struck on another key. In the sequence it would have changed the events of
  songs without a unison, and the notes sounds by key hold. A string is one of
  its staff's (`NoteStrike::staff`). Several sounds that share a track, such as
  its programs', tell each other whose string was taken
  (`TrackSound::takeString()`). Since 2026-12-30 it also ends, within 50 ms, what the
  string goes on with of the notes let go before: a library may let a string die for
  0.3 s and more. The noises of the finger that left it (`trigger=release`) stay.
- **Sounds by key.** `soundByKey()` is the one adapter that turns a track's
  notes back into keys, by the rule the sequence had: together is one note, struck
  again is let go and struck, and the last to end lets it go. SoundFonts, SFZ
  instruments of anything but strings, and the built-in timbres that are not
  plucked are made inside it, and none of them knows of identities.
- **One table.** `NoteTable`, 128 places ordered by key, holds the notes of
  whoever holds some: the sounds, the adapters, the layers of a rig and the notes
  followed while a track is muted. It is fixed in size: nothing on the audio
  thread allocates; a table is 3 to 6 KB for each track. A 129th note held on one track is past any instrument; the
  highest is then forgotten.
- **Sizes.** `NoteStrike` took the number and the staff in the 8 bytes it had,
  its key and velocity down to a byte each. `NoteEvent` stays at 32 bytes and
  the player's event at 24.
- **What is written.** `sequence --events` and `render-audio --events` say the
  `string` of the events of a track that sounds one key on two strings at once,
  where the key does not tell its notes apart, and stay byte for byte as they were
  for every other track. The number is not printed: it is playback's. The MIDI
  exports are written from the notes, not the events, and do not change: they
  give each note of a unison its own attack and release, and the export with a
  channel for each string (ADR-0443) tells its strings apart.

## Alternatives considered

- **The string in place of a number.** Enough for a unison, not for a string
  struck again: a late bend would reach the note that took its place.
- **A wider number in the event.** No reuse to think about, but 8 bytes more on
  each of the 320 000 events of the large song (2.5 MB) to tell apart strikes
  thousands of notes from each other.
- **A special case in each sound by key.** Four copies of one rule, and the next
  sound would forget it.

## Consequences

- A unison on two strings beats, bends and ends as its strings do, in playback
  and in the files rendered, with the built-in guitars and basses and with SFZ
  instruments of strings. It costs the voices of two notes, and is louder than
  the one note heard before.
- Letting every note go (a pause, a loop going round) empties the sampler's list
  of keys down. A key held over the end of a loop no longer counts as held in
  the next pass, and its release sample no longer plays after a pause that had
  already let it go.
- A sound by key heard again after a mute strikes a unison once, with the
  velocity of the note struck last rather than of the first.
- A new sound says in its bank which adapter it is made in. One made in neither
  must tell its notes apart itself.
