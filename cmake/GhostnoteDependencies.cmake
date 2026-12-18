# Third-party dependencies.
#
# - vcpkg (manifest mode, vcpkg.json): CLI11, Catch2, miniz, pugixml, yyjson, and
#   FluidSynth through the overlay port in cmake/vcpkg-ports (ADR-0043).
# - FetchContent with a pinned, hashed archive: JUCE (audio only, ADR-0002),
#   Signalsmith Stretch and Signalsmith Linear (audio only, ADR-0382),
#   NeuralAmpModelerCore and r8brain-free-src (amp captures only, ADR-0410).
# - Pinned, hashed files: the Bravura music font and its SMuFL metadata (ADR-0011).
# - Qt is found from QT_ROOT_DIR (CMAKE_PREFIX_PATH in CMakePresets.json).
#
# Adding a dependency: check its licence against AGPL-3.0 first, record it in
# THIRD_PARTY_NOTICES.md and, if it is a design decision, in docs/adr/.

include(FetchContent)
include(${CMAKE_CURRENT_LIST_DIR}/GhostnoteFetchFile.cmake)

set(GHOSTNOTE_DOWNLOAD_CACHE "${PROJECT_SOURCE_DIR}/build/_downloads"
  CACHE PATH "Where third-party source archives are cached between build trees")

FetchContent_Declare(juce
  URL https://github.com/juce-framework/JUCE/archive/refs/tags/9.0.6.tar.gz
  URL_HASH SHA256=103e6c9d5f17f19bc7b5485a890573609d326513aad4db6b045181f4936ef424
  DOWNLOAD_DIR "${GHOSTNOTE_DOWNLOAD_CACHE}"
  DOWNLOAD_NAME juce-9.0.6.tar.gz
  SYSTEM
  EXCLUDE_FROM_ALL)
# JUCE asks for CMake 3.22, which leaves MSVC's debug information to it: it adds
# /Zi to its targets, against the format the project chooses (/Z7 for a compiler
# cache, which a shared .pdb defeats). The newer policy lets the project choose.
set(CMAKE_POLICY_DEFAULT_CMP0141 NEW)
FetchContent_MakeAvailable(juce)

# Signalsmith Stretch and Signalsmith Linear (MIT, ADR-0382): header-only
# pitch-preserving time stretching and FFT/STFT primitives. Pinned archives with
# SHA-256; SOURCE_SUBDIR skips upstream CMakeLists.txt so linear is never fetched
# unpinned and platform FFT backends stay disabled for deterministic RTSan behavior.
FetchContent_Declare(signalsmith_linear
  URL https://github.com/Signalsmith-Audio/linear/archive/refs/tags/0.6.4.tar.gz
  URL_HASH SHA256=2cb10d84b96c626255ab46c4aa4c80f64ae532be487063cff6a08903c1445a56
  DOWNLOAD_DIR "${GHOSTNOTE_DOWNLOAD_CACHE}"
  DOWNLOAD_NAME signalsmith-linear-0.6.4.tar.gz
  SOURCE_SUBDIR _ghostnote_header_only
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_Declare(signalsmith_stretch
  URL https://github.com/Signalsmith-Audio/signalsmith-stretch/archive/refs/tags/1.4.0.tar.gz
  URL_HASH SHA256=077235709ecf2a358545e3ca7bdf32859f70f5c9afb4493e078bd753c9aff284
  DOWNLOAD_DIR "${GHOSTNOTE_DOWNLOAD_CACHE}"
  DOWNLOAD_NAME signalsmith-stretch-1.4.0.tar.gz
  SOURCE_SUBDIR _ghostnote_header_only
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(signalsmith_linear signalsmith_stretch)
set(GHOSTNOTE_SIGNALSMITH_STRETCH_INCLUDE_DIRS
  "${signalsmith_stretch_SOURCE_DIR}/include"
  "${signalsmith_stretch_SOURCE_DIR}"
  "${signalsmith_linear_SOURCE_DIR}/include"
  "${signalsmith_linear_SOURCE_DIR}")

# NeuralAmpModelerCore (MIT) and r8brain-free-src (MIT): amp captures, built
# only into ghostnote_audio_nam (ADR-0212, ADR-0410 section 9), with vcpkg's
# Eigen and nlohmann-json. The same pinned sources as tools/nam-bench; their
# own build files are skipped, src/audio/CMakeLists.txt compiles what it needs.
FetchContent_Declare(nam_core
  URL https://github.com/sdatkinson/NeuralAmpModelerCore/archive/d3189ed482ded880c128bf312941266c4fa5ceec.tar.gz
  URL_HASH SHA256=6a77603c5b65db709fd8ece1b7b694cf0dc24049f4969d60a07a9278e9ffa915
  DOWNLOAD_DIR "${GHOSTNOTE_DOWNLOAD_CACHE}"
  DOWNLOAD_NAME nam-core-d3189ed4.tar.gz
  SOURCE_SUBDIR _ghostnote_sources_only
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_Declare(r8brain
  URL https://github.com/avaneev/r8brain-free-src/archive/refs/tags/version-6.5.tar.gz
  URL_HASH SHA256=09114b9e6dc6ccee3049534bbb94a7d40a8a07fdfe86e4edce03f76078cee45d
  DOWNLOAD_DIR "${GHOSTNOTE_DOWNLOAD_CACHE}"
  DOWNLOAD_NAME r8brain-free-src-6.5.tar.gz
  SOURCE_SUBDIR _ghostnote_sources_only
  SYSTEM
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(nam_core r8brain)

# Bravura (SMuFL music font, SIL OFL 1.1, ADR-0011): three files of a tagged
# release, each checked against its SHA-256, copied to bin/fonts/ next to the
# executables. GHOSTNOTE_FONT_DIR is where they end up.
set(GHOSTNOTE_BRAVURA_VERSION 1.482)
set(GHOSTNOTE_FONT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/fonts")
set(_bravura_url
  "https://raw.githubusercontent.com/steinbergmedia/bravura/bravura-${GHOSTNOTE_BRAVURA_VERSION}/redist")
set(_bravura_cache "${GHOSTNOTE_DOWNLOAD_CACHE}/bravura-${GHOSTNOTE_BRAVURA_VERSION}")
foreach(_entry IN ITEMS
    "Bravura.json|489fb4d734fc0b72a3cc601b50ebdf0bf8c57802ab9893e52ce030b86bf2ce11"
    "otf/Bravura.otf|cdf0f893ee1fdb64b7f6713d71ee0dcfc349c0ac01429a8e451b01a9e79f5f3b"
    "OFL.txt|c24929be7028026a65ee8894da1e3c36d2a4ccce0548d9ba8ba64509f46319ee")
  string(REPLACE "|" ";" _parts "${_entry}")
  list(GET _parts 0 _path)
  list(GET _parts 1 _hash)
  get_filename_component(_name "${_path}" NAME)
  set(_cached "${_bravura_cache}/${_name}")
  ghostnote_fetch_file("${_bravura_url}/${_path}" "${_cached}" ${_hash}
    "Bravura ${GHOSTNOTE_BRAVURA_VERSION}: ${_name}")
  file(COPY "${_cached}" DESTINATION "${GHOSTNOTE_FONT_DIR}")
endforeach()

include(${CMAKE_CURRENT_LIST_DIR}/ScoreStyles.cmake)

# Arimo (sans-serif text font, SIL OFL 1.1, ADR-0015): metric-compatible with
# Arial and Helvetica, the widths layout assumes for text. Two files of a pinned
# commit of the Google Fonts repository and their licence, each checked against
# its SHA-256, copied to bin/fonts/ under plain names.
set(_arimo_commit 903d46673260c1f4c7f7ef67f5190fb03eab5042)
set(_arimo_url "https://raw.githubusercontent.com/google/fonts/${_arimo_commit}/ofl/arimo")
set(_arimo_cache "${GHOSTNOTE_DOWNLOAD_CACHE}/arimo-${_arimo_commit}")
foreach(_entry IN ITEMS
    "Arimo%5Bwght%5D.ttf|Arimo.ttf|e43898b143ec826ac8cb4034816458a7047fbe0836558de2a1f8c6223ae3e0ca"
    "Arimo-Italic%5Bwght%5D.ttf|Arimo-Italic.ttf|a80fc54fd0233c1dfe298577c4d00f5ae81d5bb83510975e473c47e699b7f4ed"
    "OFL.txt|Arimo-OFL.txt|11cce536cd2f3864d767003af5dcd739e2e15818cf2279b6175edeadd3960992")
  string(REPLACE "|" ";" _parts "${_entry}")
  list(GET _parts 0 _path)
  list(GET _parts 1 _name)
  list(GET _parts 2 _hash)
  set(_cached "${_arimo_cache}/${_name}")
  ghostnote_fetch_file("${_arimo_url}/${_path}" "${_cached}" ${_hash} "Arimo: ${_name}")
  file(COPY "${_cached}" DESTINATION "${GHOSTNOTE_FONT_DIR}")
endforeach()
# Its bold (ADR-0133), from a pinned commit of the font's own repository:
# Google Fonts has Arimo only as a variable font, which QRawFont cannot set
# to a weight. Same licence as the files above.
set(_arimo_bold_commit 4a6255f269916ae7ad3fc2706b0935e7621396b8)
set(_cached "${GHOSTNOTE_DOWNLOAD_CACHE}/arimo-${_arimo_bold_commit}/Arimo-Bold.ttf")
ghostnote_fetch_file(
  "https://raw.githubusercontent.com/googlefonts/Arimo/${_arimo_bold_commit}/fonts/ttf/Arimo-Bold.ttf"
  "${_cached}" d7a8b187cf8444d4cfee102e8eae9e3043682fd5106d5d33ed677fe268a0e2ba
  "Arimo: Arimo-Bold.ttf")
file(COPY "${_cached}" DESTINATION "${GHOSTNOTE_FONT_DIR}")

find_package(CLI11 CONFIG REQUIRED)
# FluidSynth (LGPL-2.1, ADR-0043): SoundFont playback.
find_package(FluidSynth CONFIG REQUIRED)
# pffft (FFTPACK licence): the FFT behind the convolution (`ghostnote_audio`, ADR-0410).
find_package(pffft CONFIG REQUIRED)

if(GHOSTNOTE_BUILD_TESTS)
  find_package(Catch2 3 CONFIG REQUIRED)
endif()

if(GHOSTNOTE_BUILD_APP)
  find_package(Qt6 6.12 REQUIRED COMPONENTS Concurrent Network Quick QuickControls2 Svg LinguistTools)
endif()
