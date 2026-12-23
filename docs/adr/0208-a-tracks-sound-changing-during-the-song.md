# 0208. A track's sound changing during the song

- Status: Accepted
- Date: 2026-11-29

## Context

A track's General MIDI program can be changed (ADR-0206), but only for the
whole song. Players switch sounds within a track all the time: a clean
guitar for the verse and an overdriven one for the chorus, a nylon intro
before the steel strings come in. Guitar Pro keeps such a switch in its mix
table, beside the volume, pan and tempo changes; MIDI files send a program
change on the track's channel; MusicXML writes a `<midi-instrument>` in a
`<sound>`. Ghostnote's importers drop them: an import sweep over 246 public Guitar
Pro files found them in 9 of them, each warned as "instrument changes dropped".

Volume and pan already change during the song (ADR-0191): a list of changes
on the track, at a measure and an offset, that moves with its measures, is
undone as one step, saved, sequenced as points in seconds and played.

## Decision

- A program change is a mix change of a third parameter,
  `MixParameter::Program`: from its place on, the track plays General MIDI
  program `value` (a whole number from 0 to 127). It is never gradual, and a
  drum track takes none, as it plays the kit (ADR-0206). Before the first one
  the instrument's program holds. It is stored, moved, edited and undone with
  the volume and pan changes, as Guitar Pro's mix table holds them together.
- The native format writes it under a key of its own, `programChanges`, so
  that a Ghostnote that does not know it opens the song without it.
- The sequence gives its points (`mixPoints(track, MixParameter::Program)`), and
  playback turns them into `EventKind::Program` events at their times: after
  the releases there, before the attacks.
- A track with program changes plays a set of sounds, one for each program it
  uses, made from the bank like any track's. Notes struck after a change sound
  on its program's sound; a release, glide or legato goes to the sound that
  struck its key, and every sound renders, so the notes of the sound before
  ring on through the change. A seek or a loop selects the program in force
  where it lands. The set is stereo when any of its sounds is, and
  a mono one is then heard in the middle of the two channels (ADR-0207).
- The player keeps a track's sounds when the programs it plays are the same
  (ADR-0120).
- The score names the sound a change brings above the track's first staff:
  the program's General MIDI name ("Overdriven Guitar"), upright where a
  beat's text is in italics, starting at the column where the change is,
  which gets a column of its own between notes. It shares the rows of the
  beat texts and tuning changes (ADR-0081, ADR-0201), lower than a text on
  the same column, and is drawn once, over the standard notation when the
  system shows it, otherwise over the tablature. The display list's role for
  it is `sound`. Volume and pan changes are not drawn.
- In files, a program at the very start of the song is the instrument's (in
  MIDI, a channel's last program before its first note) and a later one is a
  sound change; one that keeps the program in force is none. MIDI export
  sends each as a program change before the notes struck with it, MusicXML
  export as a `<sound>` setting the part's MIDI instrument's program. A change
  at the very start can only be read back as the instrument's, so export says
  so. A drum track's are dropped with a warning.

## Consequences

- An overdriven chorus plays through the drive when an SFZ library plays the
  guitars (ADR-0203): the set holds one sound with the drive and one without.
- A track with program changes holds one sound per program; a SoundFont shares
  its samples among them (ADR-0146), so each costs a synthesizer, not a copy.
- The app sets a sound change at the caret's beat (Sound ▸ Sound from here)
  and takes it away; one that would repeat the sound in force is none.
- A sound change lays out again only the measure it is in and the one after,
  as an edit of the measure's notes does (ADR-0052).
