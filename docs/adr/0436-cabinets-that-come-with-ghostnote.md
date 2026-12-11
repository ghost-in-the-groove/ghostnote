# 0436. Cabinets that come with Ghostnote, and how a song names them

- Status: Accepted
- Date: 2026-12-11

## Context

Task 20 of the guitar rig's plan (ADR-0410, sections 14 and 15): a player with
no impulse responses of their own should still hear a cabinet, and the rig's
blocks should have presets. A song already carries the files its blocks play
(ADR-0414), each once, named by its hash. For a response that ships with the
program that is wasteful (about 11 kB in every song) and wrong in one way: the
song would pin a copy of the program's file for good.

## Decisions

1. **Designed, not measured.** `tools/make_cabinets.py` (CC0) builds seven
   mono 24-bit 48 kHz responses of 80 ms from filters: the speaker's resonance,
   the cabinet's low end, the cone's break-up and presence, the walls, the
   drivers' comb and the microphone's distance and offset. Its table of
   parameters is in the script and in `src/core/assets/cabinets/cabinets.json`.
   They are 1x12, 2x12 and 4x12, each closed and open, and a bass 4x10. They
   copy no measurement, so no one's licence applies; the files, the script and
   the manifest are CC0 (`THIRD_PARTY_NOTICES.md`). Docs and the cabinet
   descriptions say they are designed and not measurements of any speaker,
   cabinet or microphone.
2. **Built into the program.** The files are embedded in `ghostnote_core` at
   build time (CMake turns them into byte arrays), so every build, the app, the
   CLI and the packages have them with no path to find and nothing to install.
   About 80 kB in all. The list is `core::builtinCabinets()`.
3. **Named in a song, not carried.** An asset in a song's list that equals a
   built-in cabinet (same bytes and same name, author, licence and kind) is
   written as `"builtin": "<name>"` beside its hash and has no archive entry.
   Reading resolves the name and checks the hash: a name this version does not
   have, or a response that is not the one the song saw, switches the block off
   with a warning, as a missing file does. A player's own copy of the same bytes
   under another name is theirs and travels as before; a rig file follows the
   same rule.
4. **Chosen by name.** `block-file <track> <rig> <block> 1|2 builtin:<name>`
   puts one in a cabinet block, and `effects` lists them.
5. **Presets.** Each of the drives, the amp, the equaliser, the chorus, flanger,
   phaser, tremolo, rotary, wah, delay and reverb has two to five named presets
   through the `effect-preset` mechanism (ADR-0430), each setting only the
   parameters it names, applied as one undo step, its name translated.

## Not here

Rigs that come with Ghostnote, with macros for gain, tone, ambience and level,
wait for the macros of a rig.

## Consequences

Binary size grows by about 80 kB and a song that uses a built-in cabinet is 11 kB
smaller per cabinet. Changing a built-in file in a later version makes an older
song warn and bypass that block, so the files stay as they are once released.
