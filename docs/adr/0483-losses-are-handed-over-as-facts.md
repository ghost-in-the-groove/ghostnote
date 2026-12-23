# 0483. Losses are handed over as facts

- Status: Accepted
- Date: 2026-12-23

## Context

Readers and writers told what they could not keep as finished English
sentences. The window showed them as they came, so a player with the interface
in Spanish read "Lead: pitch bends dropped (measure 3)" there. The rig browser
translated the library's failures by looking at how each English message began,
which any change of wording broke unseen.

## Decision

- A loss is a value, `core::Loss`: the English phrase that names it, the values
  that go in its `{}`, the part, track or place it is of, where it first happened
  and how often. `core::toString()` words it in English for the command line,
  the tool server, the chat and JSON, as before.
- The phrases `ghostnote_io` can report are one table, `io::kLossPhrases`. A
  reader names one through `io::LossPhrase`, which does not compile for a phrase
  the table lacks.
- The app words the same facts with `lossText()`, which looks the phrase up among
  the interface's translations. `translations.cpp` lists every phrase for
  lupdate, and a test fails for one it lacks.
- The rig library's failures carry a kind (`io::RigLibraryProblem`) beside
  their message; the browser words the kind.

## Consequences

- A new phrase is written in two places, the table and the app's list; the
  compiler and a test say which is missing.
- No code tells losses or failures apart by an English sentence.
- Names in the file, identifiers of effects and parameters, and what the
  operating system says stay as they are.
