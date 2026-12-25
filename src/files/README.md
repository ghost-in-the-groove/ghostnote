# ghostnote_files

A file's name and its publication (ADR-0391), and where the recording an
imported score links to is: the recipes every module that reads or writes files
needs, written once below them.

May use: the standard library. Must not use: Qt, JUCE, FluidSynth, libsndfile
or the other modules. Every module but `core` may use it.

| Header | What it gives you |
|---|---|
| `file_name.hpp` | `utf8()`: a path as UTF-8 text, whatever the system's code page, for messages, JSON, settings and C libraries; `genericUtf8()` with '/' between folders; `pathFromUtf8()`: UTF-8 text as a path. None throws on a name it cannot convert: it puts U+FFFD there. Use them instead of `path.string()`, which `scripts/verify_architecture.py` refuses under `src/`. |
| `external_recording.hpp` | `findExternalRecordingFile()`: the recording an imported score links to by a path of another system: at the link, then by its name beside the score, but never in place of one in a folder a relative link names. The Guitar Pro import, `render-audio` of a `.gp` and the app find it with it (ADR-0385). |
| `publication.hpp` | `temporaryBeside()`: a name beside a target that no other thread or process uses at the same time; `renameOver()`: renames the written file over its target, tried again for two seconds while Windows refuses (a scanner, a player, another writer), and syncs the folder after on other systems. |
