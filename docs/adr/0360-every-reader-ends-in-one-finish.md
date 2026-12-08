# 0360. Every reader ends in one finish

- Status: Accepted
- Date: 2026-12-08

## Context

Six readers turn files into songs: Guitar Pro 6-8 (GPIF) and 3-5 (binary),
MIDI, MusicXML, text tablature and the native `.ghost` format. Each wrote its
own end:

- `validateImportedSong()` (ADR-0007's warnings aside, the check that any
  imported song saves to `.ghost` and opens again) was called by hand in 6
  places.
- What the parsing threw was turned into a `FormatError` in 7 places, by 3
  rules: three exception types (Guitar Pro, MIDI), every `std::exception`,
  `std::bad_alloc` included (MusicXML, text tablature), or `std::overflow_error`
  alone (native). The prefixes were "Guitar Pro:", "MIDI:", "unsupported
  content:", "text tablature:" or none.
- MIDI and Guitar Pro named the path in "cannot open ..." with
  `std::filesystem::path::string()`, which uses the ANSI code page on
  Windows. A name with letters outside it threw `std::system_error` out of the
  reader (a test saw it), and other names came out garbled. The other readers
  said "cannot open the file", and the CLI's `openSong()` named the file
  itself.
- A `std::invalid_argument` or `std::out_of_range` from the model escaped the
  native reader whenever its own guards missed one, and the fuzz harnesses
  catch only `FormatError` and `std::runtime_error`.

## Decision

- `detail::finishImport(format, parse)` (`src/io/src/import_finish.hpp`)
  ends every import. It runs the parse, holds the song it gives to the
  invariants once, and turns what was thrown into the import's error. An
  error the parse returns is kept as it is. Every public entry goes through
  it exactly once:
  - Guitar Pro: `importGuitarPro`, `importGpif`;
  - MIDI: `importMidi`;
  - MusicXML: `importMusicXml`, `importMusicXmlBytes`, `importMusicXmlFile`;
  - text tablature: `importTextTab`;
  - the native format: the reading of `song.json` behind `openNative`,
    `readNative` and `readSongJson`.
- One rule, `caughtFormatError(format)`, turns an exception into an error:
  - a `FormatError` is kept as it is;
  - any other `std::exception` becomes `"<format>: <what>"`;
  - `std::bad_alloc`, and anything that is not a `std::exception`, is
    thrown again. Running out of memory is not the file's fault: the caller
    decides what it means, and the app reports it as a failed open.

  The GPIF reader keeps the damage of each staff apart by the same rule.
- The formats are named as the invariants already named them: "Guitar Pro",
  "MIDI", "MusicXML", "Text tablature" and "Ghostnote".
- A reader names no path. Every reader says "cannot open the file", and the
  caller names the file: the CLI puts its argument in front, and the app shows
  the document's name.
- The native reader throws `FormatError`, located by its JSON path, instead of
  an error type of its own.

## Consequences

- A new reader writes only its parse. The rule is tested once, through
  `finishImport` (`tests/io/test_import_finish.cpp`), and by a table of every
  reader over a file it cannot open.
- Some messages change:
  - MusicXML "unsupported content: X" becomes "MusicXML: X";
  - text tablature "text tablature: X" becomes "Text tablature: X";
  - a native overflow becomes "Ghostnote: X";
  - MIDI and Guitar Pro say "cannot open the file".
- MusicXML and text tablature no longer turn `std::bad_alloc` into a
  `FormatError`. Guitar Pro, MIDI and the native format now turn every
  standard exception but that one into one.
- An import still validates its song once, so it costs what it did.
- Left for later (`docs/architecture-review.md`, sixth pass):
  - the formats' extensions, names and readers declared once (candidate 39);
  - one rule for text that is not UTF-8, whose place is this finish
    (candidate 44).
