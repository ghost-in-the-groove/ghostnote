# 0521. Captures that come with Ghostnote

- Status: Accepted
- Date: 2026-12-30

## Context

The rig plays captures of amplifiers and pedals (ADR-0212), and its window had
a page called Ghostnote Captures with four faceplates and no sound behind them:
each asked for a file. When captures were first looked for, none was found
under a licence that lets a program ship them. Some now are.

## Decisions

1. **34 captures and 13 measured cabinets ship.** 26 captures of guitar
   amplifiers, three for bass and five of pedals, all MIT; twelve guitar
   cabinets under CC0 and a bass one under MIT. `THIRD_PARTY_NOTICES.md` has
   the authors, the notices and what was captured; `sources.json` beside the
   files has where each came from and its SHA-256. A licence is read for the
   file, not for its repository: one capture that was going to be here sat in
   an MIT repository that marks that file CC BY-NC-ND, and is left out. What
   may not be sold or changed (NC, ND) cannot go with AGPL-3.0. Captures from
   TONE3000's site may not be passed on, whatever their page says; the ones
   here are from the company's own repository.
2. **Named for what they do.** The app says "British Lead", never the maker's
   name, which is a trademark; only the notices say what was captured. The
   words about each come from playing a phrase through it at three levels and
   measuring how much louder it got. One of a small American combo compresses
   as much as a crunch, so it is not called clean.
3. **A capture is a file beside the programs, and a cabinet stays inside
   them.** The captures are 10.1 MiB (4.4 MiB deflated). As the byte arrays the
   cabinets are (ADR-0436) they would be a source file of 50 MB, compiled again
   in every build and held in the app and in the CLI. They go in `captures/`
   beside the executables, in the build tree and in the packages, as the CLI's
   fonts do. `core::setBuiltinCaptureFolder()` says where, once, at the start.
   A capture is read when a block plays it, checked against its hash, and
   freed when no song holds it. The measured cabinets add 385 KiB to the
   programs.
4. **A song names them as it does a cabinet**: `"builtin": "<name>"` beside the
   hash, and no archive entry. The names of captures and cabinets do not
   repeat, and what reads songs asks one question for both (`builtinFile()`,
   `builtinNameOf()`). A capture whose file is not there is a missing file
   (ADR-0447): the block keeps it, the sound goes past it, and it plays again
   once the file is back.
5. **Chosen in the catalogue.** The captures page lists them; the four
   faceplates for a file of the player's own come after them. An amplifier's
   takes the place of the rig's amplifier, in one step: after it, the guitar
   would go through two. The macros and snapshots that moved the old one's knobs
   let go of it. A pedal's goes before the amplifier. `block-file ...
   builtin:<name>` puts one in a block and `effects` lists them.
6. **The cabinets are cut.** Six of them held a second of the room's noise at
   about -30 dB of the whole after the first 200 ms. They are cut there, with a
   fade of 10 ms, which is how long their author's other pack is.

## Consequences

A released file never changes, as a song knows it by its hash: a better capture
gets a new name. A program run away from its `captures` folder lists the
captures and says it cannot find them. The built-in rigs still play Ghostnote's
own amplifier, which costs less.
