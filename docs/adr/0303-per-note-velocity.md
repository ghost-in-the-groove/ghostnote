# 0303. Per-note velocity offset and override

- Status: Accepted
- Date: 2026-12-08

## Context

In Ghostnote's score model (`NoteEffects`), a note's sounding MIDI velocity comes
from its written dynamic (`Dynamic::PPP`..`Dynamic::FFF`, [ADR-0045](0045-played-midi-velocities.md)),
hairpin ramps ([ADR-0078](0078-hairpins.md)), and accents, marcato, or ghosting
([ADR-0022](0022-articulations-in-playback.md)). That keeps notation and playback
unified ([ADR-0301](0301-velocity-from-the-score-in-the-dynamics-lane.md)), but
leaves no way to shade an individual note louder or softer than its score dynamic
or give a note an explicit MIDI velocity of its own (`docs/roadmap.md`, "A
velocity of its own per note").

## Decision

1. **Compact per-note representation in `NoteEffects` (`effects.hpp`)**:
   - Add `VelocityMode` (`Dynamic`, `Offset`, `Value`) registered in `EnumNames`
     and `NoteVelocity` (`mode`, `std::int8_t value = 0`) as `velocity{}` on
     `NoteEffects` (2 bytes payload).
   - `Dynamic` requires `value == 0` and inherits score dynamics, hairpins, and
     accents; `Offset` accepts `-127..127` added to the score-derived velocity;
     `Value` accepts `1..127` as an explicit MIDI velocity overriding score
     dynamics, hairpins, accents, and ghosting.
   - `song_invariants.cpp` checks `NoteEffects::velocity` on both beat notes
     and grace notes.
2. **Checked core editing (`entry.{hpp,cpp}`, `piano_roll.{hpp,cpp}`)**:
   - Add `setNoteVelocity(song, caret, velocity)` and
     `setRollNoteVelocity(song, ref, velocity)`, validating `NoteVelocity` ranges
     (throwing `std::invalid_argument` when invalid), updating the target note
     and any tied chain across beats and barlines, returning `command == nullptr`
     with zero measure copies when unchanged, and refusing `NothingAtCaret`
     when no note is addressed.
   - Preserve `NoteEffects::velocity` across `moveRollNote`, `resizeRollNote`,
     and `splitBeatAt` tied continuations.
3. **Audio sequencing (`sequence.hpp`, `sequence.cpp`)**:
   - Apply `NoteEffects::velocity` in `articulationOf()` for both regular notes
     and grace notes right after score dynamic, hairpin ramp, accent/marcato,
     and ghost calculation, clamping the final velocity to `1..127` (`clampVelocity`).
   - Add `core::NoteVelocity velocityOverride{}` to `audio::PlayedNote`
     (fitting inside existing padding so `sizeof(PlayedNote) <= 64` holds) so
     consumers such as the dynamics lane and CLI can distinguish score-derived
     notes from custom offsets and explicit values.
4. **Native `.ghost` format and CLI (`native_format.cpp`, `audio_commands.cpp`, `edit_steps.cpp`)**:
   - Write `"velocity": {"mode": "offset"|"value", "value": <int>}` inside note
     `"effects"` only when `velocity.isCustom()`, keeping existing `.ghost`
     files byte-for-byte identical and `formatVersion` at 1 ([ADR-0139](0139-a-song-from-a-newer-ghostnote-says-what-it-may-lose.md)).
     Validate `"velocity"` strictly on read for both beat notes and grace notes.
   - Extend `ghostnote-cli sequence --notes` to emit `"velocityMode"` and
     `"velocityValue"` in JSON and `(offset +N)` / `(value N)` in text only when
     custom, and add the `velocity <1..127|+n|-n|dynamic>` step to `ghostnote-cli edit`.

## Consequences

- Every note and grace note can keep its own relative offset or explicit MIDI
  velocity without changing written dynamics marks or breaking backward
  compatibility for songs that do not use it.
- Later UI work in the dynamics lane can bind stalk dragging and reset commands
  directly onto `setRollNoteVelocity()`, `setNoteVelocity()`, and
  `PlayedNote::velocityOverride`.
