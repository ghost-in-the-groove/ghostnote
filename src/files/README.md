# ghostnote_files

A file's name and its publication (ADR-0391): the two recipes every module
that reads or writes files needs, written once below them.

May use: the standard library. Must not use: Qt, JUCE, FluidSynth, libsndfile
or the other modules. Every module but `core` may use it.

| Header | What it gives you |
|---|---|
| `file_name.hpp` | `utf8()`: a path as UTF-8 text, whatever the system's code page, for messages, JSON, settings and C libraries; `genericUtf8()` with '/' between folders; `pathFromUtf8()`: UTF-8 text as a path. None throws on a name it cannot convert: it puts U+FFFD there. Use them instead of `path.string()`, which `scripts/verify_architecture.py` refuses under `src/`. |
| `publication.hpp` | `temporaryBeside()`: a name beside a target that no other thread or process uses at the same time; `renameOver()`: renames the written file over its target, tried again for two seconds while Windows refuses (a scanner, a player, another writer), and syncs the folder after on other systems. |
