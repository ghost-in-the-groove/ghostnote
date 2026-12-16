# 0447. A missing file stays in its block, and files are described without playing them

- Status: Accepted
- Date: 2026-12-16
- Changes: [ADR-0414](0414-files-a-rig-carries.md), what
  reading does with a file that does not hold

## Context

A rig's block plays files: a capture, or a cabinet's one or two impulse
responses. ADR-0414 had the reader drop a file whose bytes it could not read,
switch its block off and warn. Saving then lost for good which file it was,
who made it and under which licence, and the player's own switch with it. And
what a capture says of itself (the amp, who captured it, the sizes it plays)
could only be had by preparing it to play.
[ADR-0441](0441-the-guitar-rig-in-the-window.md) (section 7) asks for both
before the window shows them.

## Decision

### A file without its bytes

A `core::Asset` may be **missing** (`missing()`): its hash and its
description with no bytes (`Asset::withoutBytes()`). It stands in its block's
place as any other file, so every edit, copy, undo, save and export of a rig
keeps it. Two assets are equal only when both or neither are missing, so a
file found again is a change of the song.

In a song a file is here or missing **everywhere**: the commands that bring
files in (`setRigBlockFile`, `loadRig`, `replaceRig`) give the bytes to every
block that misses them, and a missing file that comes in takes the bytes the
song has, in the same undo step. `findRigFile()` is the same on purpose: a
file goes into every block that misses its hash. A block keeps its own words
about the file; only those it lacks come from the file found. A file of
another hash is never taken for the missing one: `setRigBlockFile` puts it in
a block because someone chose to. `missingFiles()` lists the places.

### What it does to the sound

- A block none of whose files is here **is as if it were switched off**: the
  sound goes past it unchanged, none of its level, blend or input gain is
  applied, and it adds no latency and costs nothing. Its switch keeps the
  value the player gave it.
- A cabinet that misses **one of its two** responses plays the other alone, as
  a cabinet of that one file: each response is levelled by itself, so the
  level is the cabinet's and not half of it, and the blend has nothing to do.
- `playedFiles()` and `playsAFile()` say this for everyone. What identifies
  the sound of a block (the engine's keys, the costs' keys) is the hashes of
  the files played, so a file found is heard.

### The format

- A missing file is listed in `"assets"` as any other and has no entry in the
  archive. Nothing else marks it: a file put back under its name in the
  archive is found by opening the song.
- A file is missing when its entry is not there, cannot be inflated, is over
  8 MiB or does not match its hash. Bytes that are not the file's are not
  carried on. The warning names the block, the file and the reason.
- A built-in cabinet (ADR-0436) is found by its hash too, so one renamed, or
  a song whose list is lost, still has it.
- **Nothing wrong in the list keeps a song from opening.** The list describes;
  the blocks name the files and the archive holds them. Listed twice: the
  first counts. A hash that is not one, or an entry that is no object: left
  out. A text over 1000 bytes: cut between characters. A type that is not
  one: the usual one of its kind. A kind not known: its block's. Each with a
  warning, the first eight one by one and the rest counted. A file not listed
  is looked for under its kind's usual type and kept without its words.
- **The block says what kind its file is**, not the list, which names one kind
  for bytes that two kinds of block may play.
- A hash in a block that is not one stays an error: it names nothing.

A song read and saved is the same bytes at the second save.

### Files described

`audio::describeCapture()` reads what a capture's file says of itself, and
whether it has one size or two, with a SAX reader that keeps the words and
passes over the weights: nothing is prepared. `audio::wavInfo()` reads a
response's rate, channels, bits and frames from its headers, by the code that
decodes it. They are read when asked for and never kept in the song: the bytes
are what is true.

These files come from anyone. A capture may nest 64 levels, its version is at
most 32 characters (the library matches it with a recursive expression), and
its texts are cut to 1000 bytes. The nesting and the version are checked
before a capture is prepared too. No exception leaves either reader, and both
are fuzzed.

### `ghostnote-cli`

`edit` has `file-find <path>`; any file the song does not miss is refused with
those it does. `rigs` says which files are missing, and with `--json`
describes each: `"capture"`, `"response"`, or why it is `"unreadable"`.

## Consequences

- Whatever takes an asset's bytes asks `missing()` first, or goes through
  `playedFiles()`. `bytes()` of a missing file is empty.
- A file is hashed once when a song is opened: `Asset::ofHash()` checks and
  makes it in one pass, where reading hashed it twice.
- A song template still leaves files out and switches their blocks off
  ([ADR-0439](0439-song-template-model.md)): it carries no private file, not
  even its name.
