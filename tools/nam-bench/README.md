# nam-bench

What a Neural Amp Modeler capture costs, measured before Ghostnote plays one
(roadmap, Milestone 9). A standalone program: it is not part of Ghostnote's
build, its gate or its packages, and nothing in `src/` uses it. The results
and what they mean for Ghostnote are in `docs/performance.md`, "Amp captures".

## What it measures

For each `.nam` file given:

- the file's size; the time to load it (parse and build) and to prepare it
  (`Reset(48000, 512)`, which prewarms), minimum and median of `--loads` runs;
- the processor time of one second of 48 kHz audio at block sizes 64, 128,
  256 and 512, as a percentage of one core, minimum and median of
  `--repetitions` seconds, on one thread pinned to one core of the fastest
  efficiency class (`--cpu min` for the most efficient one, `--cpu any` to
  let Windows place it) at high priority;
- the same around a 44.1 kHz song: resampled to 48 kHz, through the model and
  back, 128-sample blocks, with r8brain-free-src's 24-bit resampler; and the
  two resamplers alone.

`nam_bench_heap` is the same program linked to the debug C runtime, whose
allocation hook sees every `malloc` and `new` (Eigen calls `malloc`
directly). It adds the bytes a prepared model holds and counts allocations
and frees while the model plays; its times are not the ones to quote.

## Build and run (Windows, MSVC)

CMake downloads the pinned sources on the first configure.

```
"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64
cmake -S tools/nam-bench -B build/nam-bench -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/nam-bench
py tools/nam-bench/make_models.py build/nam-bench/models
build\nam-bench\nam_bench.exe build/nam-bench/models/nano.nam build/nam-bench/models/standard.nam
build\nam-bench\nam_bench_heap.exe --repetitions 3 build/nam-bench/models/a2.nam
```

Options: `--repetitions N` (60), `--loads N` (10), `--blocks 64,128,256,512`,
`--cpu max|min|any`, `--slim 0..1` (picks a size of a slimmable or packed
model, as a player's size control would; A2 files hold A2-Lite up to 0.5 and
A2-Full above), `--no-resample`. `-DNAM_BENCH_AVX2=ON` builds with
`/arch:AVX2`; Ghostnote's own build does not use it.

Output is tab-separated: a `file` row per model (bytes, load and prepare
times in ms, bytes held or -1), then one row per block size (minimum and
median percentage of a core, allocations while timed or -1).

## The models

`make_models.py` writes one file per architecture with random weights, from
the trainer's published configurations (see its docstring): Nano, Feather,
Lite and Standard (the "A1" WaveNets of trainer v0.12.3), A2-Lite and A2-Full
(trainer v0.13.0), and `a2.nam`, both in one packed file as the trainer now
exports an A2 capture. Processor and memory cost depend on the architecture,
not on what the weights learnt; the files do not sound like an amp. They are
written compactly, so they are smaller than the same weights written indented.

NeuralAmpModelerCore also ships example models (`example_models/` in its
source, downloaded under `build/.../_deps/nam_core-src`): `wavenet_a1_standard.nam`
(a Standard) and `A2.nam` (a packed A2-Lite and A2-Full); they can be passed
to the program the same way. The captures that come with Ghostnote are in `src/core/assets/captures/` (ADR-0521).

## Pinned sources and their licences

None of them ships with Ghostnote; their licences allow this use.

| Source | Version | Licence |
|---|---|---|
| [NeuralAmpModelerCore](https://github.com/sdatkinson/NeuralAmpModelerCore) | commit `d3189ed` (2026-11-10, after v0.6.0) | MIT |
| [Eigen](https://gitlab.com/libeigen/eigen) | commit `bc3b398` (NeuralAmpModelerCore's submodule) | MPL-2.0 |
| nlohmann/json | vendored in NeuralAmpModelerCore (`Dependencies/nlohmann`) | MIT |
| [r8brain-free-src](https://github.com/avaneev/r8brain-free-src) | `version-6.5` | MIT |

The archives are checked against SHA-256 hashes in `CMakeLists.txt`.
