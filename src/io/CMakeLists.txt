# ghostnote_io: file formats. The native .ghost format (ADR-0006), MusicXML import and
# export (ADR-0007, ADR-0008), MIDI import and export (ADR-0009), Guitar Pro
# import (ADR-0010) and text tablature import (ADR-0209). No Qt, no JUCE (see
# README.md).
find_package(miniz CONFIG REQUIRED)
find_package(pugixml CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(yyjson CONFIG REQUIRED)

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
  src/midi_export.cpp
  src/midi_import.cpp
  src/smf.cpp
  src/native_format.cpp
  src/open.cpp
  src/personal_library_store.cpp
  src/personal_tuning_io.cpp
  src/song_template_io.cpp
  src/text_tab.cpp)
add_library(ghostnote::io ALIAS ghostnote_io)

target_include_directories(ghostnote_io PUBLIC include)
target_link_libraries(ghostnote_io
  PUBLIC ghostnote::core
  PRIVATE ghostnote::files miniz::miniz pugixml::pugixml yyjson::yyjson Threads::Threads)
ghostnote_target_warnings(ghostnote_io)
