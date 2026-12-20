# 0460. An optional short name for each track

- Status: Accepted
- Date: 2026-12-19

## Context

The Tracks panel drops its mix readouts before it switches to shorter
labels. A musician can choose the abbreviation independently of the name on
the score. The lower panel and the Track inspector must agree after editing,
undo, reopening the song or moving a track.

## Decision

Store the chosen label in `Track` as UTF-8. The native track object carries
the optional string `shortName`. Missing or empty means automatic. Omit
empty strings when writing, so songs with no abbreviations keep their
existing representation. The interface derives a suggestion from the
current display name only when needed. The suggestion stays out of the file.

Use the same undoable rename command for either field. The short label
changes neither score layout nor playback. The edit step
`short-name <i> [name]` sets the label and clears it when the name is absent.

## Consequences

The abbreviation follows the track across windows and computers. Older
files open with automatic labels. Third-party exports continue to use the
full name. Meter, handle and pan appearance are window preferences shared
by all songs, independent of these two track properties.
