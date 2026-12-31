# The cabinets that come with Ghostnote (ADR-0436): assets/cabinets/*.wav,
# written into one source file as byte arrays.
file(GLOB GHOSTNOTE_CABINET_WAVS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/cabinets/*.wav")
list(SORT GHOSTNOTE_CABINET_WAVS)
set(GHOSTNOTE_CABINET_DATA "${CMAKE_CURRENT_BINARY_DIR}/builtin_cabinet_data.cpp")
set(_cabinet_source "// Written by CMake from assets/cabinets/*.wav; do not edit.\n")
string(APPEND _cabinet_source "#include <cstddef>\n#include <cstdint>\n#include <string_view>\n")
string(APPEND _cabinet_source "namespace ghostnote::core::detail {\n")
string(APPEND _cabinet_source "struct EmbeddedCabinet { std::string_view name; const std::uint8_t* data; std::size_t size; };\n")
set(_cabinet_table "")
set(_cabinet_index 0)
foreach(_wav IN LISTS GHOSTNOTE_CABINET_WAVS)
  get_filename_component(_name "${_wav}" NAME_WE)
  file(READ "${_wav}" _hex HEX)
  string(LENGTH "${_hex}" _hex_length)
  math(EXPR _size "${_hex_length} / 2")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
  string(APPEND _cabinet_source "static const std::uint8_t kCabinet${_cabinet_index}[] = {${_bytes}};\n")
  string(APPEND _cabinet_table "    {\"${_name}\", kCabinet${_cabinet_index}, ${_size}},\n")
  math(EXPR _cabinet_index "${_cabinet_index} + 1")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_wav}")
endforeach()
string(APPEND _cabinet_source "extern const EmbeddedCabinet kEmbeddedCabinets[] = {\n${_cabinet_table}};\n")
string(APPEND _cabinet_source "extern const std::size_t kEmbeddedCabinetCount = ${_cabinet_index};\n}\n")
file(WRITE "${GHOSTNOTE_CABINET_DATA}.tmp" "${_cabinet_source}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different
  "${GHOSTNOTE_CABINET_DATA}.tmp" "${GHOSTNOTE_CABINET_DATA}")

# The captures that come with it (ADR-0521): files beside the programs, as the
# fonts are, for ten megabytes of them would make a source file of fifty.
file(GLOB GHOSTNOTE_CAPTURES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/captures/*.nam")
file(COPY ${GHOSTNOTE_CAPTURES} DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/captures")
install(FILES ${GHOSTNOTE_CAPTURES} DESTINATION "${GHOSTNOTE_INSTALL_TOOLS_DIR}/captures")

# ghostnote_core: the musical model. Pure C++23 - no Qt, no JUCE (see README.md).
add_library(ghostnote_core STATIC
  src/chord_browser.cpp
  src/chord_builder.cpp
  src/chord_description.cpp
  src/chord_filters.cpp
  src/chord_fingering.cpp
  src/chord_identify.cpp
  src/chord_insert.cpp
  src/chord_instrument.cpp
  src/chord_library.cpp
  src/rig_library.cpp
  src/preset_file.cpp
  src/chord_name.cpp
  src/chord_rank.cpp
  src/chord_reverse.cpp
  src/chord_search.cpp
  src/chord_write.cpp
  src/asset.cpp
  src/builtin_cabinets.cpp
  src/builtin_captures.cpp
  src/builtin_rigs.cpp
  ${GHOSTNOTE_CABINET_DATA}
  src/beat_parts.cpp
  src/clipboard.cpp
  src/colour.cpp
  src/commands.cpp
  src/compressor_curve.cpp
  src/delay_repeats.cpp
  src/saturation_curve.cpp
  src/document.cpp
  src/duration.cpp
  src/edit_places.cpp
  src/edit_session.cpp
  src/effect_address.cpp
  src/effect_defaults.cpp
  src/effect_macros.cpp
  src/heard_effects.cpp
  src/effects.cpp
  src/duration_split.cpp
  src/entry.cpp
  src/eq_design.cpp
  src/eq_response.cpp
  src/fraction.cpp
  src/fret_placement.cpp
  src/fret_shape.cpp
  src/fretting.cpp
  src/instrument.cpp
  src/percussion.cpp
  src/percussion_edit.cpp
  src/lost_ties.cpp
  src/lyric_sheet.cpp
  src/lyrics.cpp
  src/syllables.cpp
  src/measure.cpp
  src/measure_batch.cpp
  src/note_edits.cpp
  src/mix_changes.cpp
  src/mix_parameter_facts.cpp
  src/mix_effects.cpp
  src/parallel.cpp
  src/parameter_scale.cpp
  src/parameter_text.cpp
  src/performance.cpp
  src/personal_templates.cpp
  src/personal_tuning.cpp
  src/piano_roll.cpp
  src/performer.cpp
  src/playing_style.cpp
  src/pitch.cpp
  src/pitch_line.cpp
  src/retune.cpp
  src/rig.cpp
  src/section_passage.cpp
  src/signature.cpp
  src/song.cpp
  src/song_changes.cpp
  src/string_choice.cpp
  src/song_extend.cpp
  src/song_outline.cpp
  src/song_template.cpp
  src/song_templates.cpp
  src/song_with_rig.cpp
  src/song_without_effects.cpp
  src/tempo.cpp
  src/tempo_changes.cpp
  src/tempo_edit.cpp
  src/tempo_map.cpp
  src/tie_chain.cpp
  src/transpose.cpp
  src/tuning.cpp
  src/validation.cpp
  src/version.cpp
  src/voice_gap_fill.cpp
  src/well_formed.cpp)
add_library(ghostnote::core ALIAS ghostnote_core)

target_include_directories(ghostnote_core PUBLIC include)
target_compile_definitions(ghostnote_core PRIVATE GHOSTNOTE_VERSION_STRING="${PROJECT_VERSION}")
ghostnote_target_warnings(ghostnote_core)
