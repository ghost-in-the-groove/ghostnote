# Reader Fuzzers (SEC-14)

Coverage-guided libFuzzer harnesses for every file and audio reader in Ghostnote,
running after the parser/decoder resource budgets (`ImportBudget`, `SfzParseBudget`,
and `kMaxDecodedSamples`).

## Targets

| Target | Reader | Entry point | Seed corpus |
|---|---|---|---|
| `fuzz_gp3_5` | Guitar Pro 3-5 binary | `importGuitarPro()` | `corpus/fuzz_gp3_5/` |
| `fuzz_gpx` | Guitar Pro 6 (`.gpx` / `BCFZ` / `BCFS`) | `importGuitarPro()` | `corpus/fuzz_gpx/` |
| `fuzz_gp6_8` | Guitar Pro 6-8 (`.gp` zip & GPIF XML) | `importGuitarPro()`, `importGpif()` | `corpus/fuzz_gp6_8/` |
| `fuzz_musicxml` | MusicXML and `.mxl` archives | `importMusicXmlBytes()` | `corpus/fuzz_musicxml/` |
| `fuzz_midi` | Standard MIDI File / Karaoke | `importMidi()` | `corpus/fuzz_midi/` |
| `fuzz_text_tab` | Text tablature | `importTextTab()` | `corpus/fuzz_text_tab/` |
| `fuzz_ghost` | Native `.ghost` and `.ghostrig` zips and `song.json` | `readNative()`, `readRigFile()`, `readSongJson()` | `corpus/fuzz_ghost/` |
| `fuzz_sfz` | SFZ instrument text (in-memory includes) | `parseSfz()` | `corpus/fuzz_sfz/` |
| `fuzz_wav` | RIFF/WAVE audio decoder | `decodeWav()`, `wavInfo()` | `corpus/fuzz_wav/` |
| `fuzz_flac` | RFC 9639 FLAC audio decoder | `decodeFlac()` | `corpus/fuzz_flac/` |
| `fuzz_nam` | What a capture (`.nam`) says of itself | `describeCapture()` | `corpus/fuzz_nam/` |
| `fuzz_acp` | Recorded ACP messages | `AcpClient::receive()` | `corpus/fuzz_acp/` |
| `fuzz_mcp` | Recorded MCP requests | `McpServer::receive()` | `corpus/fuzz_mcp/` |

## Building and running

```bash
CC=clang-20 CXX=clang++-20 cmake --preset fuzz
cmake --build --preset fuzz --target ghostnote_fuzzers
python3 scripts/run_fuzzers.py --build build/fuzz --seconds 15
```

In regular builds (`dev`, `release`, `sanitize`, `rtsan`, `tsan`),
`ghostnote_fuzz_corpus_tests` (`ctest -R fuzz`) compiles the shared entry
points without `-fsanitize=fuzzer` and replays every file in `corpus/*/` and
`tests/corpus/` on Windows, macOS, and Linux.

## Seed provenance and crash regression cases

All seed files in `corpus/` are either copied from `tests/corpus/` or self-made
from public specifications under CC0 1.0 (no copyrighted files). Whenever a
fuzzer finds a crash, timeout, or sanitizer finding, fix the underlying bug and
keep the minimized reproducer in `corpus/<target>/` so CTest replays it on every
build.
