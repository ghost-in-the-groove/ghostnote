# 0459. The personal library: one set of rules for named entries and their files

- Status: Accepted
- Date: 2026-12-19

## Context

A player keeps four kinds of entries of their own beside the ones that come
with the program: tunings (IT-09), chords (CH-14), song templates (IT-12,
ADR-0439) and rigs (ADR-0441). Each was written on its own and decided the
same questions differently:

- names and ids: tunings and templates had identical copies of the same
  trimming, case folding, id and copy-name code, with ids `user:<slug>` and
  `personal-<slug>`; chords numbered their ids `user:N` and named copies
  "(copy)";
- errors: two enums with the same seven values and a string code;
- reading: tunings and chords read a file of any size, templates and rigs
  read with a limit; the version was `version` in two files and
  `formatVersion` in the other two;
- writing: tunings and chords flushed a stream and renamed it, without
  putting the data on the disk first; templates and rigs used io's atomic
  write, which does;
- failure: one bad tuning or chord made the whole file unreadable, and the
  app then saved its empty library over it (fixed first in the change before
  this one); a bad chord item was dropped without a word; templates
  classified a bad file but saved a new template with the same id over it;
  an unreadable rig index was rebuilt over the favourites and recent marks
  it held.

## Decision

**Core: `PersonalLibrary<Traits>`** (`core/personal_library.hpp`) holds the
personal entries of one kind and keeps their rules once:

- a name is trimmed and never empty; two personal entries never share a name,
  ASCII case ignored; where the traits say so, none takes a built-in's name
  or id (tunings and templates do; chords do not, since a player's own "C" is
  as common as the program's);
- ids are `personal-<slug>`, then `-2`, `-3`, ...: safe as file names, which
  template ids are;
- a copy is "<name> (Copy)", then "(Copy 2)", ...;
- built-ins are read-only: copied, never renamed, changed or removed;
- every entry coming in, saved or read from a file, passes the traits'
  `validate()`, the only place a library's own rules live;
- one error type, `PersonalLibraryError`, and one result,
  `PersonalLibraryResult<Entry>`.

Tunings, chords and templates keep their own classes (presets per family,
favourites and recall, extraction from a song) and delegate the rest.
`core/ascii.hpp` holds the ASCII case and white-space helpers the copies
used to repeat.

**Io: the store** (`io/personal_library_store.hpp`) reads and writes every
personal library file:

- the version is always `formatVersion`;
- a read is bounded by `kMaxPersonalLibraryBytes` (16 MiB);
- a write is io's atomic write: the text beside the file, put on the disk,
  then renamed over it;
- **the failure policy**: a file that is not the library's JSON is
  unreadable as a whole, and the library loads empty; an entry that cannot be
  taken is left out, the rest load, and each one left out is named
  ("Entry 3 ('Drop C'): ..."). In both cases the player is told and the file
  stays as it is until the next save, which first moves it to
  `<name>.unreadable` (`-2`, `-3`, ... never replacing an earlier one):
  what could not be read is never written over. Template files that could not
  be read and an unreadable rig index are kept aside the same way before a
  file takes their name.

**Rigs stay out of the core module.** A rig is a file of its own in a folder,
named after the rig; two rigs may share a name (the list tells them apart
with " (2)"); the built-in rigs are a separate catalogue; and the index is a
cache of the folder that is rebuilt from the files. None of the name and id
rules fit without changing what a rig library is. Rigs use the io store for
the index (bounded read, atomic write, kept aside when unreadable) and the
ASCII helpers.

## Consequences

- A fifth library of named entries is a traits struct and a JSON entry
  reader; its rules and failure policy come with it.
- The files change: `version` becomes `formatVersion` and chord ids become
  `personal-<slug>`. Nothing reads the old files (no backward compatibility
  yet).
- A personal chord may still share a built-in chord's name; a personal tuning
  or template may not.
- The headless commands can read a library file with the same code the app
  uses.
