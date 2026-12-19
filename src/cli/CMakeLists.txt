# ghostnote-cli: headless entry point for tests, scripts and power users (ADR-0003).
# Every user-visible capability should be reachable from here with --json output.

# Command reporting headers shared by the CLI and its tests.
add_library(ghostnote_cli_json INTERFACE)
target_include_directories(ghostnote_cli_json INTERFACE src)
target_link_libraries(ghostnote_cli_json INTERFACE ghostnote::steps)

add_executable(ghostnote-cli
  src/main.cpp
  src/common.cpp
  src/audio_commands.cpp
  src/chat_replay.cpp
  src/loop_replay.cpp
  src/chord_commands.cpp
  src/chord_filter_commands.cpp
  src/chord_fingering_commands.cpp
  src/chord_search_commands.cpp
  src/edit_commands.cpp
  src/effect_commands.cpp
  src/meter_commands.cpp
  src/mcp_commands.cpp
  src/mcp_relay.cpp
  src/file_commands.cpp
  src/font_commands.cpp
  src/pedal_commands.cpp
  src/play_report.cpp
  src/preset_commands.cpp
  src/read_commands.cpp
  src/render_commands.cpp
  src/rig_library_commands.cpp
  src/song_report.cpp
  src/theory_commands.cpp
  src/update_commands.cpp)

target_link_libraries(ghostnote-cli PRIVATE
  ghostnote_cli_json
  ghostnote::steps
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
