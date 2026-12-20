# 0471. Play an explicitly selected local GP instrument

- Status: Proposed
- Date: 2026-12-20

## Context

A library scan can find an installed instrument without knowing its format.
Users who have rights to use their banks locally want to hear them through
the sampler, rigs and export path they already use for SFZ. The terms review
in [ADR-0467](0467-rse-playback-parity.md) found no general permission to
reuse vendor samples. This decision describes file support. The user must
have the necessary rights for the selected content. No material from a
vendor installation belongs in tests, downloads, songs or packages.

## Decision

Keep discovery independent of loading. Only an explicit local selection,
its remembered preference or a command-line instrument argument can open a
bank. Never resolve a path from a score or a reference in the map against
the machine. The exact file must be a regular file. Reject network paths
with a UNC prefix, symbolic links at the file, unrecognised versions and
unsupported recordings. No activation handling, decryption or conversion
to a second library. Remember paths only with the usual sound settings.

Read a version 1 AMARCHIVE directory and its Samples.xml in the audio file
backend. Use pugixml privately there, reusing the dependency already in
the project. No XML or codec types cross its public boundary. The index
must contain ordered, distinct, non-overlapping members inside the file.
Limit a file to 512 MiB, the directory to 1 MiB and 4,096 entries, the
map to 2 MiB, eight levels of nodes and 4,096 sample entries. Require
simple member names. Decode only the selected takes through libsndfile's
read-only virtual I/O, one member at a time (8 MiB each, at most 30 seconds).
Allow mono and stereo Vorbis and average the channels as for SFZ. Limit
decoded mono samples to 256 MiB per instrument. Close the archive before
handing the immutable bank to the player. A failure keeps the old selection.

Use nearest recorded pitch and velocity, string numbers from the tuning
in reverse order, and a pitch-only fallback for unfretted notes or absent
strings. Prefer picked downstrokes for guitars and finger attacks for
basses, then the bridge pickup where available. Treat gain as dB and
repitch as cents. These are playback estimates. The same decoded recording
serves every region that names it. A hit without pitch plays as a single
one-shot across the keyboard. Existing percussion tracks retain their kit.

## Consequences

The player's callback reads prepared samples. It never opens an archive.
Playback and offline rendering use the existing instrument and rig paths.
Base replaces the sound font for pitched tracks, with guitar and bass
layers above it. A library of individual hits does not describe a drum kit.
Set JSON, multi-microphone blending, further articulations and automatic
per-track choice from a score are separate work. The sound of a fitted
preset depends on its source instrument.

Tests build a tiny archive with an independently generated Ogg tone. For
local verification use the CLI to list candidates, inspect an instrument
and measure a rendering without an output file. Keep only aggregate figures.
