# 0472. Resolve score sounds against an authorised local library

- Status: Proposed
- Date: 2026-12-20

## Context

Several editions of Guitar Pro can describe the same sound with different
identifiers. The MIDI program alone cannot distinguish two clean guitars
or tell us which kit a drummer played. A score can change the guitar and
its effects together, even within a bar.

## Decision

Extend [ADR-0471](0471-local-sample-banks.md) with an opt-in mode for
the player and offline renderer. The permission boundary of ADR-0467
still applies. With matching off, importing a song opens no sample files.
With it on, use only files found by the library scan. Treat score strings
as lookup keys. Never open a path supplied in a patch, set or song.

Keep up to eight program, patch and sound label triples on an instrument.
Save them in the optional native `gpSounds` array. Put the initial sound
first, respecting automation at the start. Read older instrument references
and GP5 instrument numbers when available. Resolve an installed bank or
set by identifier, then try names and known aliases. An old numeric slot
alone does not identify a current set. Use its MIDI instrument, the track
description or the channel program as hints. String count and slap marks
help select a suitable instrument for a generic guitar or bass. Keep the
previous bank for unmatched parts and missing kit pieces.

The audio file backend reads bounded set descriptions privately with yyjson.
Prepare one copy of each requested instrument, pickup and playing style per
load. Limit a load to 32 distinct choices; their decoded samples count in
the 2 GiB that all the sampled instruments share (ADR-0481). The
256 MiB per instrument limit applies while preparing additional layers too. Keep the main attack when an optional layer cannot fit. A reload
can temporarily coexist with the bank still in use.

Use the existing rig timeline to select the recording at note onset.
An attack and a preset index share one byte in the note and playback
events. The voice that started the key receives releases and pitch changes.
Use the written picking direction, alternate unmarked attacks and keep
simultaneous notes together. Use dedicated finger, slap, pop and harmonic
samples when present. Fall back to the ordinary attack with the native
touch and dynamics when a sample is absent. Drum sets map pieces and strokes
to percussion keys, with separate choke behaviour for hi-hats.

## Consequences

The score remains editable and playable when moved. No sample data,
installation path or vendor runtime is required in the document. Local
choices can vary between installations. Name matches and MIDI substitutions
are estimates. A recorded technique, amp model or timing curve can differ
from the original performance. Comparing levels, timbre and transients
against reference exports remains a separate listening and measurement task.
