# 0195. A speed trainer that changes the speed at each pass of the loop

- Status: Accepted (amended by ADR-0404: the handover is one `TrainerSession`)
- Date: 2026-11-29

## Context

Players work a hard passage up to tempo by looping it slowly and raising the
speed a little every pass or every few passes, and some warm down by lowering
it. Guitar Pro, Songsterr and the dedicated slow-downers offer such a trainer;
players ask for it by name, and for one that can also slow down.

Ghostnote's speed scales the tempo when the song is sequenced (ADR-0024): another
speed is another `Sequence`, prepared for the player off the control thread
(ADR-0112) and published, after which the app seeks to the same place in the
music (`audio::carriedPosition`). Done when the loop goes back to A, that path
would land a few tens of milliseconds into the new pass and cut its first
notes, the moment the player hears most: the pass must start in the new song.

## Decision

- **The schedule is pure.** `audio::SpeedTrainer {from, to, step, every}`, in
  whole percents, and `trainerSpeed(trainer, pass)`: `from` for the first
  `every` passes, then a step of `step` towards `to` every `every` passes, and
  `to` once there; `to` below `from` slows down. `trainerLength()` is the
  first pass at `to`. Whole percents match the speed the app shows and keep
  the steps exact.
- **The next pass's song is handed over ahead.** As soon as a pass starts, the
  song of the next one, when it plays at another speed, is sequenced and
  prepared, its loop carried to the same place in the music, and handed to the
  player with `Player::publishAtLoop(song, from, to)`. The audio thread takes
  it the moment playback goes back to A: the block rendering the pass's end is
  cut there and mixed from the old song, the rest from the new one, from its
  A. Going back to A already silences what sounds, so the change adds no break.
  `loopPasses()` counts the passes; `atLoop()` tells the control thread once
  that the song was taken (its duration is then the player's), and
  `dropAtLoop()` takes back one not taken yet. `publish()` drops it too, so an
  edit or another speed chosen meanwhile wins.
- **Late is next pass.** A song that is not ready when the pass ends, or that
  arrives while the last song let go of is not yet freed, is taken at the next
  pass: the trainer is never ahead of its schedule, at worst a pass behind.
- `ghostnote-cli trainer FILE --loop FROM TO --speeds FROM TO --step S --every N
  [--passes N]` drives a player block by block with no device, handing over
  each pass's song as the app does, and reports what each pass played.
- **In the app** the trainer belongs to the transport, as the loop does
  (`AudioController::trainer` and its settings, in the speed popup and the
  Sound menu). Turned on while the loop plays, or with B marked while it is
  on, the pass under way is its first, at its first speed; changing it while
  it plays starts it over. The next pass's song is made from the song the
  document plays (`sequenceSong()`) once the player has the document's
  sequence, so a speed or an edit on its way is waited for. Once the player
  takes it, the transport, the loop and the document follow
  (`ScoreDocument::takeSequence`: the speed and the sequence become the
  pass's, with nothing sequenced again). An edit, a new loop or another
  trainer drops a pass not taken yet. Off, or with the loop ended, the speed
  stays where it is.
- **Marking B goes back to A**, as reaching B does. By the time the mark
  arrives the audio thread is already past B, and a loop that playback starts
  after runs on to the end: the first pass would have been lost, the
  trainer's first among them.

## Consequences

- The player gains a second slot for a song beside `publish()`'s, with the
  same rule for freeing songs (one let go of at a time, freed by `tidy()` on
  the control thread); nothing on the audio thread allocates or waits.
- A fader moved while a song waits for the loop reaches it too.
- The trainer's settings are not kept between sessions yet, as the speed is
  not (ADR-0024).
- A loop shorter than the time it takes to sequence and prepare the song
  (tens of milliseconds for the largest songs) changes speed a pass late;
  the trainer reads the pass count from the player, so it never drifts.
- The tests compare the new pass with a player that loaded the new song and
  played from its A, sample for sample, and `ghostnote-cli trainer` shows each
  pass lasting its loop's length at its speed.
