# ghostnote_notation: the notation engine (ADR-0011). It reads SMuFL font metadata
# and lays out standard notation and tablature into a display list (ADR-0012). No Qt, no JUCE
# (see README.md).
find_package(yyjson CONFIG REQUIRED)
find_package(Threads REQUIRED) # systems are laid out on several threads

add_library(ghostnote_notation STATIC
  src/score_notes.cpp
  src/caret.cpp
  src/cursor.cpp
  src/display_geometry.cpp
  src/display_list.cpp
  src/font_outlines.cpp
  src/gap_clearance.cpp
  src/layout_common.cpp
  src/layout_issues.cpp
  src/layout_marks.cpp
  src/measure_context.cpp
  src/measure_numbers.cpp
  src/page_layout.cpp
  src/pdf.cpp
  src/score_style.cpp
  src/smufl.cpp
  src/staff_size.cpp
  src/standard_staff.cpp
  src/svg.cpp
  src/symbol.cpp
  src/symbol_colours.cpp
  src/symbol_note.cpp
  src/symbol_drawings.cpp
  src/symbol_handles.cpp
  src/system_layout.cpp
  src/tab_staff.cpp
  src/technique_rows.cpp
  src/tried_marks.cpp)
add_library(ghostnote::notation ALIAS ghostnote_notation)

target_include_directories(ghostnote_notation PUBLIC include)
target_link_libraries(ghostnote_notation
  PUBLIC ghostnote::core
  PRIVATE ghostnote::files yyjson::yyjson Threads::Threads)
ghostnote_target_warnings(ghostnote_notation)
