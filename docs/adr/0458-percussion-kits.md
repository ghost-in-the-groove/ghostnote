# 0458. Keep the written stroke and the source kit with each percussion part

- Status: Proposed
- Date: 2026-12-19

## Context

A Guitar Pro file may describe more instruments than the score actually
uses. An open and a half-open hi-hat can share output key 46. Some kits
give the same number different meanings. Splitting a track at import would
change the arrangement, routing and effects without knowing what the writer
intended.

## Decision

Keep the input track intact. A note keeps its pitch and two small optional
identifiers. The stroke selects a catalogue entry when pitch alone is
ambiguous. The one-based source number addresses the track's instrument
set. Zero means absent in both cases. Read up to 255 named sources, keep
their element, technique, output key and staff line, and warn on overflow.
Older songs need no additional fields.

The instrument shares its optional kit across snapshots. Names from the file
are data. Only the local catalogue provides translated labels. Source
assignments change the affected notes, including grace notes, and the map
together in a single undo step. The previous output pitch remains available
for MIDI interchange. Core's stroke table (ADR-0470) says the staff position and
head; they do not depend on the sample bank.

The editor counts written strokes across every voice and staff, keeping
shared measure handles while the pane is open. It revisits changed measures
when their handles change. Playback lights come from a short window of the
sorted sequence. The player hands stroke identities to the kit sound.
The built-in bank and SoundFont handle group levels within each track.
An independent eight-voice drum preview takes the most recent request when
the transport is stopped.

Extraction is explicit. Move one family across all measures into a copy
beside its source, retaining durations, timing and dynamics. Keep texts,
lyrics and chord symbols on the source. Keep a group's levels only on the
part that plays it. A grace note without a remaining main beat cancels the
operation before anything changes.

## Consequences

The source track can become silent when the last family moves. Each track
now processes its own effects. Shared nonlinear processing may sound
different after extraction. Undo restores the original arrangement and mix.
SoundFont playback depends on the bank's samples. Standard MIDI export
still shares the percussion channel and cannot reproduce the kit mixer.
