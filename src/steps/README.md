# Editing steps

`ghostnote::steps` runs the edit language against a core document (ADR-0218,
ADR-0452). Its public headers live under `ghostnote/steps/`. The library also
provides compact notation, names, the mapping of window commands to steps,
change summaries and reply pages. It links core and notation, with files and
io for steps that read assets. It has no dependency on the executable.

See [the command reference](../cli/README.md) for the grammar. The unit tests
remain in `tests/cli` alongside the command cases that exercise the same code.

Use `stepAccess()` before running untrusted steps. It reports the file a
step would read, whether it uses another song, whether it moves history and how
many measures it says to add.
Warnings accumulate in `StepState`. Only the command line prints them.
`readReply()`, `findReply()` and `changesReply()` return the compact text or
JSON for an in-memory song with the command line's page limits, and
`lyricsReply()` the rows of a staff's lyric sheet (ADR-0480).
