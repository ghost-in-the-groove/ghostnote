# Ghostnote

[![ci](https://github.com/ghost-in-the-groove/ghostnote/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ghost-in-the-groove/ghostnote/actions/workflows/ci.yml?query=branch%3Amain)
[![package](https://github.com/ghost-in-the-groove/ghostnote/actions/workflows/package.yml/badge.svg?branch=main)](https://github.com/ghost-in-the-groove/ghostnote/actions/workflows/package.yml?query=branch%3Amain)
[![Licence: AGPL v3 or later](https://img.shields.io/badge/licence-AGPL--3.0--or--later-blue)](LICENSE)

A free and open-source guitar tablature editor, score editor and (later) some
music studio capabilities for Windows, macOS and Linux.

> [!WARNING]
> **In development: not ready to be used yet.** Nothing has been released, and
> what is here changes from one day to the next. Try it if you are curious, but
> do not rely on it for your music yet.

Where it is: Ghostnote opens Guitar Pro, MusicXML, MIDI and its own files, shows
them as notation, tablature or both, page by page, and plays them with a mixer;
songs can be edited (tracks, measures, signatures, tuning, notes, effects and
dynamics), with keyboard entry in the app in progress. It has a tuner. See
[docs/roadmap.md](docs/roadmap.md).

## Highlights (planned for 1.0)

- Tablature and standard notation, always in sync, for guitar, bass and other
  fretted instruments in any tuning; piano and single-staff instruments.
- Opens Guitar Pro 3-8 files; imports and exports MusicXML and MIDI.
- Realistic guitar articulations: bends, slides, legato, palm mute, harmonics.
- Practice tools: metronome, A-B loop, speed trainer, tuner.

## Trying it

Each night `main` is packaged for Windows (an MSI installer and a ZIP
archive), macOS (a disk image for Intel Macs, which Apple Silicon runs through
Rosetta 2) and Linux (an AppImage and a tarball), kept as artifacts of the
`package` workflow's latest run on GitHub Actions. They are unsigned alpha
builds: install or unpack them and run `ghostnote`, or the command-line
`ghostnote-cli` next to it (on macOS, inside `ghostnote.app/Contents/MacOS`).
Versions will be published as GitHub releases ([CHANGELOG.md](CHANGELOG.md),
[docs/releasing.md](docs/releasing.md)); none has been yet.

At start, and from Help ▸ Check for updates…, Ghostnote asks GitHub whether a newer
version is out (while none is released, whether `main` has changes the build
lacks) and tells you; it sends nothing about you and installs nothing. Turn it
off with Help ▸ Check for updates at start.

## Building

Requirements: CMake 3.28+, Ninja, a C++23 compiler (MSVC 2022, GCC 13+, Clang 17+),
Qt 6.12, vcpkg, Python 3.11+. Full setup: [docs/development.md](docs/development.md).

```sh
python scripts/ghostnote.py doctor   # checks the toolchain
python scripts/ghostnote.py check    # builds and runs every test
python scripts/ghostnote.py app      # launches the app (or: app -- song.gp)
```

## Contributing

Read [CONTRIBUTING.md](CONTRIBUTING.md): commands, module boundaries, conventions
and the definition of done. Report a bug or an idea in an
[issue](https://github.com/ghost-in-the-groove/ghostnote/issues/new/choose); a
security problem privately, as [SECURITY.md](SECURITY.md) says.

## Licence

Ghostnote is licensed under the [GNU AGPL v3 or later](LICENSE). Third-party
components and their licences: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
