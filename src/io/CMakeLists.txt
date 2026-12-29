# ghostnote_io: file formats. The native .ghost format (ADR-0006), MusicXML import and
# export (ADR-0007, ADR-0008), MIDI import and export (ADR-0009), Guitar Pro
# import (ADR-0010) and text tablature import (ADR-0209). No Qt, no JUCE (see
# README.md).
find_package(miniz CONFIG REQUIRED)
find_package(pugixml CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(yyjson CONFIG REQUIRED)

# Ghostnote's own presets (ADR-0457): assets/presets/<kind>.<id>.ghostpreset and
# chain.<id>.ghostpreset, preset files of the native format written into one source
# file as byte arrays, read once by builtinPresets().
file(GLOB GHOSTNOTE_PRESET_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/presets/*.ghostpreset")
list(SORT GHOSTNOTE_PRESET_FILES)
set(GHOSTNOTE_PRESET_DATA "${CMAKE_CURRENT_BINARY_DIR}/builtin_preset_data.cpp")
set(_preset_source "// Written by CMake from assets/presets/*.ghostpreset; do not edit.\n")
string(APPEND _preset_source "#include <cstddef>\n#include <cstdint>\n#include <string_view>\n")
string(APPEND _preset_source "namespace ghostnote::io::detail {\n")
string(APPEND _preset_source "struct EmbeddedPreset { std::string_view stem; const std::uint8_t* data; std::size_t size; };\n")
set(_preset_table "")
set(_preset_index 0)
foreach(_preset IN LISTS GHOSTNOTE_PRESET_FILES)
  get_filename_component(_name "${_preset}" NAME)
  string(REGEX REPLACE "\\.ghostpreset$" "" _stem "${_name}")
  file(READ "${_preset}" _hex HEX)
  string(LENGTH "${_hex}" _hex_length)
  math(EXPR _size "${_hex_length} / 2")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
  string(APPEND _preset_source "static const std::uint8_t kPreset${_preset_index}[] = {${_bytes}};\n")
  string(APPEND _preset_table "    {\"${_stem}\", kPreset${_preset_index}, ${_size}},\n")
  math(EXPR _preset_index "${_preset_index} + 1")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_preset}")
endforeach()
string(APPEND _preset_source "extern const EmbeddedPreset kEmbeddedPresets[] = {\n${_preset_table}};\n")
string(APPEND _preset_source "extern const std::size_t kEmbeddedPresetCount = ${_preset_index};\n}\n")
file(WRITE "${GHOSTNOTE_PRESET_DATA}.tmp" "${_preset_source}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different
  "${GHOSTNOTE_PRESET_DATA}.tmp" "${GHOSTNOTE_PRESET_DATA}")

add_library(ghostnote_io STATIC
  src/archive.cpp
  src/chord_library_io.cpp
  src/compression.cpp
  src/rig_library_io.cpp
  src/musicxml.cpp
  src/musicxml_parts.cpp
  src/musicxml_export.cpp
  src/guitar_pro.cpp
  src/guitar_pro_binary.cpp
  src/gp_recording.cpp
  src/gp_rig.cpp
  src/gpx_container.cpp
  src/import_finish.cpp
  src/midi_beat.cpp
  src/midi_export.cpp
  src/midi_import.cpp
  src/smf.cpp
  src/native_format.cpp
  src/open.cpp
  src/personal_library_store.cpp
  src/personal_tuning_io.cpp
  src/preset_library.cpp
  src/song_template_io.cpp
  src/text_tab.cpp
  ${GHOSTNOTE_PRESET_DATA})
add_library(ghostnote::io ALIAS ghostnote_io)

target_include_directories(ghostnote_io PUBLIC include)
target_link_libraries(ghostnote_io
  PUBLIC ghostnote::core
  PRIVATE ghostnote::files miniz::miniz pugixml::pugixml yyjson::yyjson Threads::Threads)
ghostnote_target_warnings(ghostnote_io)
