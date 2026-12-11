# ghostnote_core: the musical model. Pure C++23 - no Qt, no JUCE (see README.md).
add_library(ghostnote_core STATIC
  src/chord_name.cpp
  src/asset.cpp
  src/clipboard.cpp
  src/colour.cpp
  src/commands.cpp
  src/document.cpp
  src/duration.cpp
  src/edit_session.cpp
  src/effect_defaults.cpp
  src/effect_macros.cpp
  src/effects.cpp
  src/duration_split.cpp
  src/entry.cpp
  src/eq_design.cpp
  src/eq_response.cpp
  src/fraction.cpp
  src/fret_placement.cpp
  src/fretting.cpp
  src/instrument.cpp
  src/lyrics.cpp
  src/measure.cpp
  src/note_edits.cpp
  src/mix_changes.cpp
  src/mix_effects.cpp
  src/parallel.cpp
  src/parameter_scale.cpp
  src/parameter_text.cpp
  src/performance.cpp
  src/piano_roll.cpp
  src/pitch.cpp
  src/pitch_line.cpp
  src/retune.cpp
  src/rig.cpp
  src/signature.cpp
  src/song.cpp
  src/tempo.cpp
  src/tempo_changes.cpp
  src/tempo_map.cpp
  src/tie_chain.cpp
  src/transpose.cpp
  src/tuning.cpp
  src/validation.cpp
  src/version.cpp
  src/well_formed.cpp)
add_library(ghostnote::core ALIAS ghostnote_core)

target_include_directories(ghostnote_core PUBLIC include)
target_compile_definitions(ghostnote_core PRIVATE GHOSTNOTE_VERSION_STRING="${PROJECT_VERSION}")
ghostnote_target_warnings(ghostnote_core)
