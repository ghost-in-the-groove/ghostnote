# 0390. The app's QML module is a library the executable and the tests link

- Status: Accepted
- Date: 2026-12-09

## Context

The app's QML module, `Ghostnote.App`, was built on the executable itself
(`qt_add_qml_module(ghostnote ...)`): its C++ types (`ScoreDocument`, the
transport, the lanes' items, the controllers) and its QML files belonged to
`ghostnote`, which no other target can link. When the app tests started to
build the document and the transport (ADR-0126), they compiled those sources a
second time, from a list in `tests/CMakeLists.txt` of what the tests reach:
17 sources of the app, `score_document.cpp` among them, and their moc output.
Each edit to one of them was two compiles in every build tree, and each new
source the document reaches was a second change in that list: 17 commits
changed it, 6 of them between 2026-12-07 and 2026-12-09.

Candidate 89 of the eighth pass of `docs/architecture-review.md`.

## Decision

- **`ghostnote_app_qml`** is a static library built with
  `qt_add_qml_module`: the module `Ghostnote.App`, its QML files and the C++
  sources that were the executable's, with the fonts scores are painted with.
  Qt makes its static plugin, `ghostnote_app_qmlplugin`.
- **The executable** is `main.cpp`, the translations, the controls style, the
  window's icon and the platform files. It links the library and the plugin,
  and imports the plugin (`Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)`), which
  links the module's type registration in.
- **The app tests** link the library. They name their own test files only, no
  source of the app, and take the fonts from the library instead of a copy of
  their own.
- Translations still read the strings of the library's sources and QML
  (`SOURCE_TARGETS`), and are still compiled into the executable.

## Consequences

- Each source of the app is compiled once per build tree; a new source is one
  line, in the module's list.
- The tests link the module's compiled QML and its type registration code
  without registering it: a test that wants the module in a QML engine would
  import the plugin as the executable does.
- Qt's deployment skips a static QML plugin, so installing deploys the same
  Qt modules as before, found by scanning the app's QML files.
- The clean build times before and after are in the pull request that made
  this change.
