# ghostnote-cli: headless entry point for tests, scripts and power users (ADR-0003).
# Every user-visible capability should be reachable from here with --json output.

# The steps of `ghostnote-cli edit`, parsed and run against a document, in a library
# of their own so that tests run them without the executable; with them, the
# names the command line takes and the nearest of them to a word (ADR-0230), and
# the compact notation that read prints and the write step reads (ADR-0231), and
# what a run of steps changed (ADR-0232), and the app's commands each step
# does (ADR-0233), and a reply cut into pages (ADR-0234), and the values read
# from words, the same for a step and a command's options.
add_library(ghostnote_cli_steps STATIC src/edit_steps.cpp src/names.cpp src/compact_notation.cpp
  src/song_changes.cpp src/app_commands.cpp src/reply_pages.cpp src/values.cpp)
target_include_directories(ghostnote_cli_steps PUBLIC src)
target_link_libraries(ghostnote_cli_steps PUBLIC ghostnote::core ghostnote::notation PRIVATE ghostnote::io ghostnote::files)
ghostnote_target_warnings(ghostnote_cli_steps)

# The --json output's writer (escaping, commas, numbers), tested on its own.
add_library(ghostnote_cli_json STATIC src/json_writer.cpp)
target_include_directories(ghostnote_cli_json PUBLIC src)
ghostnote_target_warnings(ghostnote_cli_json)

add_executable(ghostnote-cli
  src/main.cpp
  src/common.cpp
  src/audio_commands.cpp
  src/chat_replay.cpp
  src/chord_commands.cpp
  src/chord_filter_commands.cpp
  src/chord_fingering_commands.cpp
  src/chord_search_commands.cpp
  src/edit_commands.cpp
  src/effect_commands.cpp
  src/meter_commands.cpp
  src/mcp_commands.cpp
  src/file_commands.cpp
  src/font_commands.cpp
  src/pedal_commands.cpp
  src/play_report.cpp
  src/read_commands.cpp
  src/render_commands.cpp
  src/rig_library_commands.cpp
  src/song_report.cpp
  src/theory_commands.cpp
  src/update_commands.cpp)

target_link_libraries(ghostnote-cli PRIVATE
  ghostnote_cli_json
  ghostnote_cli_steps
  ghostnote::core
  ghostnote::files
  ghostnote::io
  ghostnote::notation
  ghostnote::audio
  ghostnote::audio_juce
  ghostnote::audio_fluid
  ghostnote::audio_nam
  ghostnote::audio_sndfile
  ghostnote::chat
  ghostnote::update
  CLI11::CLI11)
ghostnote_target_warnings(ghostnote-cli)
if(WIN32)
  # UTF-8 arguments and paths (see the manifest).
  target_sources(ghostnote-cli PRIVATE ghostnote-cli.manifest)
endif()

install(TARGETS ghostnote-cli RUNTIME DESTINATION "${GHOSTNOTE_INSTALL_TOOLS_DIR}")
if(WIN32)
  # The DLLs of the libraries it links (vcpkg builds them as DLLs on Windows).
  install(FILES $<TARGET_RUNTIME_DLLS:ghostnote-cli> DESTINATION "${GHOSTNOTE_INSTALL_TOOLS_DIR}")
endif()
