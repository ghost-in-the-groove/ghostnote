# Third-party notices

Every dependency must be compatible with Ghostnote's licence (AGPL-3.0-or-later)
and be listed here before it is merged.

## In use

| Component | Version | Licence | Used for | How it is obtained |
|---|---|---|---|---|
| [JUCE](https://juce.com) | 9.0.6 | AGPL-3.0 (dual-licensed with a commercial licence) | Audio devices and DSP (`ghostnote_audio_juce`) | FetchContent, pinned archive + SHA-256 |
| [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) | 1.4.0 | MIT | Pitch-preserving recording time-stretching and fine pitch shifting (`ghostnote_audio`, ADR-0382) | FetchContent, pinned archive + SHA-256 downloaded at configure time into `build/_downloads/` |
| [Signalsmith Linear](https://github.com/Signalsmith-Audio/linear) | 0.6.4 | MIT | Portable FFT and STFT primitives used by Signalsmith Stretch (`ghostnote_audio`, ADR-0382) | FetchContent, pinned archive + SHA-256 downloaded at configure time into `build/_downloads/` |
| [Qt](https://www.qt.io) | 6.12.1 | LGPL-3.0 | User interface | Prebuilt kit (`scripts/install_qt.py`), linked dynamically |
| [CLI11](https://github.com/CLIUtils/CLI11) | vcpkg baseline | BSD-3-Clause | `ghostnote-cli` argument parsing | vcpkg |
| [Catch2](https://github.com/catchorg/Catch2) | vcpkg baseline | BSL-1.0 | Tests only (not distributed) | vcpkg |
| [yyjson](https://github.com/ibireme/yyjson) | 0.13.0 | MIT | JSON in the native format (`ghostnote_io`) | vcpkg |
| [miniz](https://github.com/richgel999/miniz) | 3.1.2 | MIT | Zip container of the native format and `.mxl` (`ghostnote_io`) | vcpkg |
| [pugixml](https://github.com/zeux/pugixml) | 1.16 | MIT | XML parsing for MusicXML (`ghostnote_io`) | vcpkg |
| [Leland, Finale Maestro, Petaluma, MuseJazz and Finale Broadway](https://github.com/musescore/MuseScore/tree/v4.5.2/fonts) | MuseScore v4.5.2 | SIL OFL 1.1 | Alternative score fonts, SMuFL metadata and the three handwritten chord fonts (ADR-0455) | Pinned files with SHA-256, with each family’s copyright and licence in `fonts/<family>-OFL.txt` |
| [Bravura](https://github.com/steinbergmedia/bravura) | 1.482 | SIL OFL 1.1 | Music notation font and its SMuFL metadata (`ghostnote_notation`, ADR-0011) | Three pinned files + SHA-256, downloaded at configure time into `bin/fonts/` with the licence (`OFL.txt`) |
| [Arimo](https://github.com/googlefonts/arimo) | Google Fonts commit `903d466`; bold from the font's repository, commit `4a6255f` | SIL OFL 1.1 | Sans-serif text of scores in the app, metric-compatible with Arial and Helvetica (`ghostnote`, ADR-0015, ADR-0133) | Regular, italic and bold, pinned files + SHA-256, downloaded at configure time into `bin/fonts/` and embedded in the app, with the licence (`Arimo-OFL.txt`) |
| [Fraunces](https://github.com/undercasetype/Fraunces) | Google Fonts commit `4024282` | SIL OFL 1.1 (Copyright 2018 The Fraunces Project Authors) | The letters of the name in the Ghostnote logo (`qml/Logo.qml`, ADR-0227) | Outlines of its glyphs written into the logo as path data; the font itself is not in the repository or the packages |
| [FluidSynth](https://www.fluidsynth.org) | 2.6.2 | LGPL-2.1-or-later | SoundFont playback (`ghostnote_audio_fluid`, ADR-0043) | vcpkg, through the overlay port in `cmake/vcpkg-ports/fluidsynth` (based on vcpkg's port, MIT) that leaves out its audio drivers and patches it to share a SoundFont between threads (ADR-0146) |
| [libsndfile](https://github.com/libsndfile/libsndfile) | 1.2.2 | LGPL-2.1-or-later | Reading SF3 SoundFonts (through FluidSynth); exported audio encoded as FLAC, MP3 and Ogg Vorbis, and audio files decoded (`ghostnote_audio_sndfile`, ADR-0251) | vcpkg, with its external codecs and MPEG |
| [LAME](https://lame.sourceforge.io) | 3.100 | LGPL-2.0-or-later | MP3 encoding (through libsndfile, ADR-0251) | vcpkg (`mp3lame`) |
| [mpg123](https://www.mpg123.de) | 1.33.7 | LGPL-2.1-or-later | MP3 decoding (through libsndfile, ADR-0251); its player and synthesizer libraries are left out of the packages | vcpkg |
| [libogg](https://xiph.org/ogg/), [libvorbis](https://xiph.org/vorbis/) | 1.3.6, 1.3.7 | BSD-3-Clause | The compressed samples of SF3 SoundFonts and Ogg Vorbis audio files, encoded and decoded (through libsndfile) | vcpkg |
| [libFLAC](https://xiph.org/flac/), [Opus](https://opus-codec.org) | 1.5.0, 1.6.1 | BSD-3-Clause | Linked by libsndfile, which encodes and decodes FLAC audio files with libFLAC (ADR-0251); libFLAC also encodes the FLAC test files (ADR-0067) | vcpkg |
| [PFFFT](https://github.com/marton78/pffft) (the maintained fork of Julien Pommier's) | 1.3.2 | FFTPACK licence (BSD-like; notice below) | The FFT behind the convolution (`ghostnote_audio`, behind `detail::Fft`; ADR-0410) | vcpkg, through the overlay port in `cmake/vcpkg-ports/pffft` (based on vcpkg's port, MIT), which builds its single-precision transforms only; linked statically |
| [NeuralAmpModelerCore](https://github.com/sdatkinson/NeuralAmpModelerCore) | commit `d3189ed` | MIT | Playing captures of amps and pedals in a rig's capture blocks (`ghostnote_audio_nam`, ADR-0212, ADR-0410) | FetchContent, pinned archive + SHA-256 downloaded at configure time into `build/_downloads/` |
| [r8brain-free-src](https://github.com/avaneev/r8brain-free-src) | 6.5 | MIT | Resampling around a capture for songs not at 48 kHz (`ghostnote_audio_nam`) | FetchContent, pinned archive + SHA-256; only `r8bbase.cpp` is compiled, without its bundled PFFFT |
| [Eigen](https://eigen.tuxfamily.org) | 5.0.1 | MPL-2.0 | The matrix maths of NeuralAmpModelerCore (`ghostnote_audio_nam`); its headers are used unmodified, and their source is Eigen's own | vcpkg (`eigen3`) |
| [JSON for Modern C++](https://github.com/nlohmann/json) | 3.12.0 | MIT | Reading capture files for NeuralAmpModelerCore (`ghostnote_audio_nam`) | vcpkg (`nlohmann-json`) |
| [gcem](https://github.com/kthohr/gcem) | 1.18.0 | Apache-2.0 | Compile-time maths inside FluidSynth | vcpkg |
| [FreePats FSBS Electric Guitar Clean](https://freepats.zenvoid.org/ElectricGuitar/clean-electric-guitar.html) | 2026-08-07, small bridge set | CC0 1.0 (FreePats) | The guitar SFZ instrument the packages come with (ADR-0072) | Downloaded by `ghostnote.py package` from the library's repository at a pinned commit, pinned SHA-256 for every file, and installed with its licence (`LICENSE.txt`) next to it, the instrument renamed `FreePats Clean Guitar.sfz`; not in the repository |
| [MuseScore General](https://ftp.osuosl.org/pub/musescore/soundfont/MuseScore_General/) | 0.2 | MIT (FluidR3 by Frank Wen, FluidR3Mono by Michael Cowgill, adapted by S. Christian Collins) | The SoundFont the packages come with and the app plays through by default (ADR-0069) | Downloaded by `ghostnote.py package` from MuseScore's mirror, pinned SHA-256, and installed with its licence (`MuseScore_General_License.md`) next to it; not in the repository |

The half-band filters of the saturation's oversampling (ADR-0344) take their
coefficients from the elliptic design of Laurent de Soras's
[HIIR](http://ldesoras.free.fr/prod.html) (WTFPL), written anew in Ghostnote
from its formulas; no HIIR code is copied or linked.

PFFFT's licence asks that its notice travel with the binaries:

> Copyright (c) 2020 Dario Mambro (dario.mambro@gmail.com)
> Copyright (c) 2019 Hayati Ayguen (h_ayguen@web.de)
> Copyright (c) 2013 Julien Pommier (pommier@modartt.com)
>
> Copyright (c) 2004 the University Corporation for Atmospheric Research
> ("UCAR"). All rights reserved. Developed by NCAR's Computational and
> Information Systems Laboratory, UCAR, www.cisl.ucar.edu.
>
> Redistribution and use of the Software in source and binary forms, with or
> without modification, is permitted provided that the following conditions
> are met:
>
> - Neither the names of NCAR's Computational and Information Systems
>   Laboratory, the University Corporation for Atmospheric Research, nor the
>   names of its sponsors or contributors may be used to endorse or promote
>   products derived from this Software without specific prior written
>   permission.
> - Redistributions of source code must retain the above copyright notices,
>   this list of conditions, and the disclaimer below.
> - Redistributions in binary form must reproduce the above copyright notice,
>   this list of conditions, and the disclaimer below in the documentation
>   and/or other materials provided with the distribution.
>
> THIS SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING, BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> CONTRIBUTORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, INDIRECT,
> INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES OR OTHER LIABILITY,
> WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR
> IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS WITH THE
> SOFTWARE.

Seven of the cabinets that come with Ghostnote (those of `src/core/assets/cabinets/cabinets.json`,
ADR-0436) are impulse responses designed by `tools/make_cabinets.py` from filters: not measurements of any speaker,
cabinet or microphone, and copied from no one. The script, the files and their manifest are
CC0-1.0, and the parameters of each are in the script and the manifest.

The captures and the measured cabinets that come with Ghostnote (ADR-0521) are other people's
work. Each file's source, commit, path and SHA-256 are in `sources.json` beside it, in
`src/core/assets/captures/` and `src/core/assets/cabinets/`. The captures are unchanged; the
cabinets are cut to their first 200 ms (the bass one, 400 ms) with the last 10 ms faded out. The
names of amplifiers, pedals and speakers below are their makers' trademarks: they say what was
captured, and none of those makers has anything to do with Ghostnote.

**Captures and the cabinet `bass-cab` from [tone-3000/nam-wasm](https://github.com/tone-3000/nam-wasm)**
(commit `2e5c6e23`), MIT, Copyright (c) 2026 TONE3000:

| File | What was captured |
|---|---|
| `chorus-combo` | Roland JC-120 |
| `american-combo` | Fender Deluxe Reverb |
| `chime-combo` | Vox AC10 |
| `boutique-drive` | Dumble Overdrive Special |
| `british-lead` | Marshall JCM800 |
| `modern-high-gain`, by @pippress | EVH 5153, boosted |
| `bass-valve-head` | Ampeg V-2 |

**Captures by Lum from [guitarlum/VoLum](https://github.com/guitarlum/VoLum)** (commit
`fa43547c`), MIT, Copyright (c) 2024-2026 Steffen Dangmann and VoLum contributors, portions
copyright (c) 2022-2025 Steven Atkinson and contributors:

| File | What was captured |
|---|---|
| `boutique-amp-1`, `-2` | Sebago Texas Flood |
| `vintage-crunch-1` to `-5` | Orange OD120, 1975 |
| `british-stack-1` to `-6` | Marshall JMP 2203, 1976 |
| `lead-stack-1` to `-3` | Soldano SLO100 |
| `modern-metal-1` to `-4` | Diezel Herbert Mk1 |
| `pedal-clear-drive` | a Minotaur Klon-style overdrive |
| `pedal-vintage-fuzz` | JHS Bender |

**Captures by Matt Hartman from [hartmamt/riffsmith](https://github.com/hartmamt/riffsmith)**
(commit `228b801c`), MIT, Copyright (c) 2026 Matt Hartman: `bass-rig-clean` and
`bass-rig-driven`, his own bass rig with its cabinet.

**Captures by Thad Brown from [tcbtcb/nam-captures](https://github.com/tcbtcb/nam-captures)**
(commit `79a836e1`), MIT, Copyright (c) 2026 Thad Brown: `pedal-british-drive-1` to `-3`, a
Wampler Pantheon.

The MIT licence, which covers all of the above:

> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

**Cabinets by Bastian Karschewski, [Jester Dyne Productions](https://jester-dyne-productions.com)**,
dedicated to the public domain under CC0 1.0, which asks for no credit; it is given all the same:

- `studio-4x12-a` to `-f`: the BG412S pack, Freesound sounds
  [616702](https://freesound.org/s/616702/), [616705](https://freesound.org/s/616705/),
  [616704](https://freesound.org/s/616704/), [616703](https://freesound.org/s/616703/),
  [618896](https://freesound.org/s/618896/) and [618897](https://freesound.org/s/618897/): a
  modified Behringer BG412S with Celestion Vintage 30 and Eminence DV-77 speakers.
- `british-4x12-a` to `-f`: the Emerald Pack (2022): a Marshall 1960AX of 1998 with Celestion
  Greenbacks.

FluidSynth, libsndfile, LAME and mpg123 are LGPL: Windows builds load them as DLLs, other
builds link them statically, and Ghostnote's complete source (AGPL) lets anyone
relink it with a modified version, as section 6 of LGPL-2.0 and LGPL-2.1 asks.

## Planned (licence checked, not yet integrated)

| Component | Licence | Planned use |
|---|---|---|
| Steinberg VST3 SDK | MIT | Plugin hosting (after 1.0) |
