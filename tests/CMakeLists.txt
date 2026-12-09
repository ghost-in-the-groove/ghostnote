# Tests. One Catch2 executable per module plus end-to-end CTest cases that drive
# ghostnote-cli and the app headlessly (ADR-0003). Test names are prefixed with the
# module ("core.", "io.", "notation.", "audio.", "cli.", "app.") so `ctest -R <module>` selects them.

include(Catch)

# ghostnote_add_unit_tests(<module> [SOURCES <files...>] LIBRARIES <targets...>)
# Without SOURCES, the tests are the module folder's test_*.cpp files, found
# again when one is added or removed (ADR-0260).
function(ghostnote_add_unit_tests module)
  cmake_parse_arguments(ARG "" "" "SOURCES;LIBRARIES" ${ARGN})
  if(NOT ARG_SOURCES)
    file(GLOB ARG_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${module}/test_*.cpp")
  endif()
  set(target ghostnote_${module}_tests)
  add_executable(${target} ${ARG_SOURCES} "${PROJECT_SOURCE_DIR}/tests/no_error_dialogs.cpp")
  target_link_libraries(${target} PRIVATE ${ARG_LIBRARIES} Catch2::Catch2WithMain)
  ghostnote_target_warnings(${target})
  catch_discover_tests(${target}
    TEST_PREFIX "${module}."
    DISCOVERY_MODE PRE_TEST)
endfunction()

ghostnote_add_unit_tests(core LIBRARIES ghostnote::core)
target_compile_definitions(ghostnote_core_tests PRIVATE GHOSTNOTE_EXPECTED_VERSION="${PROJECT_VERSION}")
target_include_directories(ghostnote_core_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/core/src")

# Skip global operator new/delete fault injection under ThreadSanitizer and
# RealtimeSanitizer: check_measure_faults overrides global allocator symbols that
# conflict with Clang's TSan runtime (kept enabled for dev, release, sanitize).
if(NOT GHOSTNOTE_SANITIZE MATCHES "(^|,)(thread|realtime)(,|$)")
  add_executable(ghostnote_check_measure_faults core/check_measure_faults.cpp)
  target_link_libraries(ghostnote_check_measure_faults PRIVATE ghostnote::core)
  ghostnote_target_warnings(ghostnote_check_measure_faults)
  add_test(NAME core.measure_edits_are_atomic COMMAND ghostnote_check_measure_faults)
endif()

ghostnote_add_unit_tests(audio
  SOURCES audio/test_audio_export.cpp audio/test_block_timer.cpp audio/test_offline_renderer.cpp
          audio/test_player.cpp audio/test_sequence.cpp
          audio/test_synth.cpp audio/test_tone_generator.cpp
          audio/test_wav_reader.cpp audio/test_wav_writer.cpp audio/test_pitch_detector.cpp
          audio/test_tuner.cpp audio/test_sound_bank.cpp audio/test_sound_font.cpp
          audio/test_sfz.cpp audio/test_sfz_bank.cpp audio/test_drive.cpp
          audio/test_flac_reader.cpp audio/test_speed_trainer.cpp audio/test_pedal.cpp
          audio/test_program_changes.cpp audio/test_audio_files.cpp
          audio/test_loudness.cpp audio/test_export_choices.cpp
          audio/test_export_matches_playback.cpp audio/test_realtime_audio.cpp
          audio/test_recording_playback.cpp audio/test_recording_player.cpp
          audio/test_recording_stream.cpp audio/test_file_names.cpp
          audio/test_recording_stretch.cpp audio/test_recording_sync.cpp
          audio/test_track_engine.cpp audio/test_effect_chain.cpp audio/test_effect_changes.cpp
          audio/test_equalizer.cpp audio/test_compressor.cpp audio/test_reverb.cpp audio/test_delay.cpp audio/test_limiter.cpp
          audio/test_oversampler.cpp
          audio/test_saturation_core.cpp audio/test_saturation.cpp audio/test_transient_shaper.cpp
          audio/test_utility.cpp audio/test_meters.cpp audio/test_effect_conformance.cpp
  LIBRARIES ghostnote::audio ghostnote::audio_fluid ghostnote::audio_sndfile)
# The track engine is tested through its own interface (track_engine.hpp).
target_include_directories(ghostnote_audio_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/audio/src"
  "${PROJECT_SOURCE_DIR}/src/audio/backend_juce/src")

# The FLAC decoder against libFLAC, which encodes the test files through
# libsndfile (ADR-0067); it leaves a440.flac for the CLI tests.
find_package(SndFile CONFIG REQUIRED)
add_executable(ghostnote_check_flac audio/check_flac.cpp)
target_link_libraries(ghostnote_check_flac PRIVATE ghostnote::audio SndFile::sndfile)
ghostnote_target_warnings(ghostnote_check_flac)
add_test(NAME audio.flac_against_libflac
  COMMAND ghostnote_check_flac "${CMAKE_CURRENT_BINARY_DIR}/flac")
set_tests_properties(audio.flac_against_libflac PROPERTIES
  FIXTURES_SETUP flac_files
  PASS_REGULAR_EXPRESSION "flac check: ok")

find_package(miniz CONFIG REQUIRED) # the .mxl tests build archives
find_package(pugixml CONFIG REQUIRED) # the MusicXML import test counts its trees
# Writes the test SoundFont for the ghostnote-cli tests that play one (ADR-0043).
add_executable(ghostnote_make_test_soundfont audio/make_test_soundfont.cpp)
ghostnote_target_warnings(ghostnote_make_test_soundfont)
# Writes the test SFZ instrument for the ghostnote-cli tests that play one (ADR-0066).
add_executable(ghostnote_make_test_sfz audio/make_test_sfz.cpp)
target_link_libraries(ghostnote_make_test_sfz PRIVATE ghostnote::audio SndFile::sndfile)
ghostnote_target_warnings(ghostnote_make_test_sfz)

ghostnote_add_unit_tests(io LIBRARIES ghostnote::io ghostnote::audio miniz::miniz pugixml::pugixml)
target_compile_definitions(ghostnote_io_tests PRIVATE GHOSTNOTE_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/corpus")
# The MusicXML marks test walks the tables both directions share (musicxml_shared.hpp).
target_include_directories(ghostnote_io_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/io/src")

ghostnote_add_unit_tests(notation LIBRARIES ghostnote::notation ghostnote::io)
# The incremental layout is checked against a full one on the corpus files.
target_compile_definitions(ghostnote_notation_tests PRIVATE GHOSTNOTE_FONT_DIR="${GHOSTNOTE_FONT_DIR}"
  GHOSTNOTE_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/corpus")

# The steps of `ghostnote-cli edit` against a song, without the executable; the
# compact notation read back on the corpus files (ADR-0231).
ghostnote_add_unit_tests(cli LIBRARIES ghostnote_cli_steps ghostnote_cli_json ghostnote::io ghostnote::audio)
target_sources(ghostnote_cli_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/cli/src/play_report.cpp")
# lock-breaks lays the song out with the music font.
target_compile_definitions(ghostnote_cli_tests PRIVATE GHOSTNOTE_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/corpus"
  GHOSTNOTE_FONT_DIR="${GHOSTNOTE_FONT_DIR}")

# Whether a newer Ghostnote is out, from GitHub's answers (ADR-0192).
ghostnote_add_unit_tests(update LIBRARIES ghostnote::update)
ghostnote_add_unit_tests(files LIBRARIES ghostnote::files)
target_compile_definitions(ghostnote_update_tests PRIVATE GHOSTNOTE_EXPECTED_VERSION="${PROJECT_VERSION}")

add_subdirectory(cli)
add_subdirectory(fuzz)

# Benchmarks: built on demand (`python scripts/ghostnote.py bench`, release preset),
# never part of CTest or the gate.
add_executable(ghostnote_benchmarks EXCLUDE_FROM_ALL bench/bench_audio.cpp bench/bench_cli.cpp
  bench/bench_core.cpp bench/bench_io.cpp bench/bench_meters.cpp bench/bench_notation.cpp)
# libsndfile encodes the sampler's and the FLAC decoder's input, as in the tests;
# FluidSynth plays the SoundFont rows.
target_link_libraries(ghostnote_benchmarks PRIVATE ghostnote::audio ghostnote::audio_fluid ghostnote::core ghostnote::io
  ghostnote::notation ghostnote_cli_steps SndFile::sndfile Catch2::Catch2WithMain)
target_compile_definitions(ghostnote_benchmarks PRIVATE GHOSTNOTE_FONT_DIR="${GHOSTNOTE_FONT_DIR}")
ghostnote_target_warnings(ghostnote_benchmarks)

# Ghostnote's oversampling against JUCE's (ADR-0344), built on demand by
# `ghostnote.py bench`: the one benchmark that sees JUCE, its source kept in
# src/audio/backend_juce (ADR-0002), JUCE's modules compiled into it.
add_executable(ghostnote_juce_benchmarks EXCLUDE_FROM_ALL
  "${PROJECT_SOURCE_DIR}/src/audio/backend_juce/bench/bench_oversampling.cpp")
target_include_directories(ghostnote_juce_benchmarks PRIVATE "${PROJECT_SOURCE_DIR}/src/audio/src"
  "${CMAKE_CURRENT_SOURCE_DIR}/audio")
target_link_libraries(ghostnote_juce_benchmarks PRIVATE ghostnote::audio juce::juce_dsp
  juce::juce_recommended_config_flags Catch2::Catch2WithMain)
target_compile_definitions(ghostnote_juce_benchmarks PRIVATE
  JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
  JUCE_STANDALONE_APPLICATION=1
  JUCE_USE_CURL=0
  JUCE_WEB_BROWSER=0
  JUCE_MODAL_LOOPS_PERMITTED=0
  JUCE_DISABLE_JUCE_VERSION_PRINTING=1)
target_compile_options(ghostnote_juce_benchmarks PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/bigobj>)
ghostnote_source_warnings("${PROJECT_SOURCE_DIR}/src/audio/backend_juce/bench/bench_oversampling.cpp")

if(TARGET ghostnote)
  # The app's painting, on the offscreen platform (main.cpp sets it).
  add_executable(ghostnote_app_tests no_error_dialogs.cpp app/main.cpp app/test_command_search.cpp app/test_score_painter.cpp
    app/test_track_list.cpp
    app/test_when_done.cpp app/test_app_icon.cpp app/test_included_sound.cpp
    app/test_recent_scores.cpp app/test_recovery_store.cpp app/test_job_lane.cpp
    app/test_window_state.cpp app/test_updates.cpp app/bench_score_painter.cpp
    app/test_key_names.cpp app/test_key_map.cpp app/test_general_midi.cpp app/test_spread.cpp
    app/test_layout_memories.cpp app/test_lower_panel.cpp app/test_page_bands.cpp
    app/test_start_times.cpp app/test_command_line.cpp app/test_text_readings.cpp
    app/test_song_states.cpp app/test_output_device_session.cpp app/test_themes.cpp app/test_qml_security.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/qml_network.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/key_names.hpp")
  target_link_libraries(ghostnote_app_tests PRIVATE ghostnote_app_view ghostnote_app_icon ghostnote::io
    Qt6::Concurrent Qt6::Network Catch2::Catch2)
  # The document and the transport, compiled again for the tests: their QML
  # types belong to the app's QML module, which a test cannot link. The
  # transport plays through a device of the tests' own (ADR-0126).
  target_sources(ghostnote_app_tests PRIVATE app/test_audio_controller.cpp app/test_fret_entry.cpp
    app/test_score_editing.cpp app/test_caret_editor.cpp app/test_symbols.cpp
    app/test_document_set.cpp
    app/test_mix_changes.cpp
    app/test_named_loops.cpp
    app/test_pedal_controller.cpp
    app/test_tuner_controller.cpp
    app/test_score_layout_issues.cpp
    app/test_score_views.cpp
    app/test_score_saving.cpp
    app/test_score_exporting.cpp app/bench_score_exporting.cpp
    app/test_staff_size.cpp
    app/test_layout_settings.cpp
    app/test_layout_adjustments.cpp
    app/test_short_measures.cpp app/test_insert_mode.cpp app/test_fretting.cpp
    app/test_accessible_controls.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/accessible_controls.cpp"
    app/test_score_page.cpp
    app/test_dynamics_lane.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/dynamics_lane_item.cpp"
    app/test_mix_lane.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/mix_lane_item.cpp"
    app/test_instrument_view.cpp
    app/test_instrument_view_item.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/instrument_view_item.cpp"
    app/test_notes_lane.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/notes_lane_item.cpp"
    app/test_recording_lane.cpp
    app/test_recording_lane_item.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/recording_lane_item.cpp"
    app/test_recording_controller.cpp
    app/test_audio_recording_playback.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/recording_controller.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/score_document.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/score_page.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/document_set.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/caret_editor.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/audio_controller.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/audio_file_export.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/pedal_controller.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/tuner_controller.cpp"
    "${PROJECT_SOURCE_DIR}/src/app/src/start_times.cpp"
    app/test_graphics_backend.cpp
    "${PROJECT_SOURCE_DIR}/src/app/src/graphics_backend.cpp")
  set_target_properties(ghostnote_app_tests PROPERTIES AUTOMOC ON)
  target_link_libraries(ghostnote_app_tests PRIVATE Qt6::Qml Qt6::Quick ghostnote::notation ghostnote::core
    ghostnote::files ghostnote::audio_juce ghostnote::audio_fluid ghostnote::audio_sndfile)
  # The fonts the document lays scores out with, where the app has them.
  qt_add_resources(ghostnote_app_tests "test_fonts"
    PREFIX "/fonts"
    BASE "${GHOSTNOTE_FONT_DIR}"
    FILES
      "${GHOSTNOTE_FONT_DIR}/Bravura.otf"
      "${GHOSTNOTE_FONT_DIR}/Bravura.json"
      "${GHOSTNOTE_FONT_DIR}/Arimo.ttf"
      "${GHOSTNOTE_FONT_DIR}/Arimo-Italic.ttf"
      "${GHOSTNOTE_FONT_DIR}/Arimo-Bold.ttf")
  target_compile_definitions(ghostnote_app_tests PRIVATE
    GHOSTNOTE_APP_ICON_SVG="${PROJECT_SOURCE_DIR}/src/app/icons/ghostnote.svg"
    GHOSTNOTE_APP_SMALL_ICON_SVG="${PROJECT_SOURCE_DIR}/src/app/icons/ghostnote-small.svg"
    GHOSTNOTE_FONT_DIR="${GHOSTNOTE_FONT_DIR}"
    GHOSTNOTE_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/corpus"
    GHOSTNOTE_APP_README="${PROJECT_SOURCE_DIR}/src/app/README.md")
  ghostnote_target_warnings(ghostnote_app_tests)
  catch_discover_tests(ghostnote_app_tests
    TEST_PREFIX "app."
    DISCOVERY_MODE PRE_TEST
    DL_PATHS "$<TARGET_FILE_DIR:Qt6::Core>")

  if(WIN32 AND MSVC)
    add_test(NAME app.windows_heap_manifest
      COMMAND "${CMAKE_COMMAND}" "-DMT=${CMAKE_MT}" "-DAPP=$<TARGET_FILE:ghostnote>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/app/windows_heap_manifest.cmake")
  endif()

  # The window without a screen: it loads cleanly and, given a file, lays it
  # out, paints its first page and shows it in every view and with all tracks.
  # Then it edits the song (a new one without a file) through the window and
  # checks what the window shows; what the edits do to the song is checked in
  # the app.editing and app.caret editor tests (ADR-0181).
  # The groups of the command bar and of the tool row must each fit in the
  # window beside the others of their bar. Every control each step shows, in
  # this test and in all below, has a name and a role and takes the Tab key;
  # here the Tab key goes round the window as it is read, and Shift+Tab back
  # (ADR-0235).
  add_test(NAME app.smoke COMMAND ghostnote --smoke-test)
  # The same in the narrowest window, where the command bar and the tool row
  # give up what the menus also offer.
  add_test(NAME app.smoke_narrow
    COMMAND ghostnote --smoke-test --size 760x480 "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp")
  add_test(NAME app.smoke_open_tracks
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/quartet.gp4")
  add_test(NAME app.smoke_open_views
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/guitar-techniques.gp")
  # Text tablature opened, read again with a reading option and back (ADR-0256).
  add_test(NAME app.smoke_open_text_tab
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/text/riff.txt")
  add_test(NAME app.smoke_open_missing
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/missing.gp")
  # The tuner opened at start. Without an audio input (as in CI) it says so
  # instead of listening; either way its QML must load without warnings.
  add_test(NAME app.smoke_tuner COMMAND ghostnote --smoke-test --tuner)
  # The tuner open over a bass: it tunes to the bass's strings, to a tuning of
  # the track's own when the bass is tuned a whole step down, and back on undo.
  add_test(NAME app.smoke_tuner_track
    COMMAND ghostnote --smoke-test --tuner "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp")
  # The song panel open, with the first track's tuning, while the song is
  # edited: its fields show the capo as it moves and comes back.
  add_test(NAME app.smoke_song_pane
    COMMAND ghostnote --smoke-test --tuning "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/quartet.gp4")
  # The measure popup open at the caret while the measures are edited: it
  # shows the caret's measure as it changes, and must stay inside the view,
  # scrolling when it is taller than it.
  add_test(NAME app.smoke_measure
    COMMAND ghostnote --smoke-test --measure "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/guitar-techniques.gp")
  # The lyrics popup open over a staff that sings while a verse is typed: it
  # shows the verse as typed.
  add_test(NAME app.smoke_lyrics
    COMMAND ghostnote --smoke-test --lyrics "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/quartet.gp4")
  # The volume and pan of the caret's beat open at the caret, and the song
  # panel open on a song whose volume and pan change (ADR-0193): the popup
  # and the lanes load without warnings.
  add_test(NAME app.smoke_mix
    COMMAND ghostnote --smoke-test --mix --song-pane "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/fade.gp5")
  # A menu open as the window shows: its items load without warnings, and it
  # closes for the click on the playback cursor.
  add_test(NAME app.smoke_menu
    COMMAND ghostnote --smoke-test --menu view "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp")
  # The caret holds still on screen while an edit above it changes the layout.
  add_test(NAME app.smoke_hold_still COMMAND ghostnote --smoke-test --hold-still)
  # The view follows playback through a song several pages long in a short
  # window, holds still once scrolled by hand and not at all with following off.
  add_test(NAME app.smoke_follow COMMAND ghostnote --smoke-test --follow --size 760x480)
  # The note effects palette open at the caret while effects are set: it
  # lights the tiles of what the caret's note has.
  add_test(NAME app.smoke_effects
    COMMAND ghostnote --smoke-test --effects "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/guitar-techniques.gp")
  # Several songs open at once (ADR-0160): two files named together load side
  # by side in tabs, a measure copied in one is pasted in the other, and the
  # changed one closes once its changes are discarded.
  add_test(NAME app.smoke_songs
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/melody.gp3"
      "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/dal-segno.gp5")
  # A song shown, playing, held open for a second with nothing of the check
  # running, as scripts/usage.py measures it; without an audio device (as in
  # CI) playback does not start, and the window must still close cleanly.
  add_test(NAME app.hold
    COMMAND ghostnote --hold 1 --play "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp")
  # What scripts/usage.py measures besides the hold: the wake-ups and frames
  # counted over its second half, after playback stopped and minimised; notes
  # typed at the caret, each timed to the frame that shows it; and cycles of
  # open, edit, every view, undo and close, with a mark after each.
  add_test(NAME app.hold_after_playback
    COMMAND ghostnote --hold 1 --play --stop-after 0.3 --minimised
      "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp")
  add_test(NAME app.type_notes
    COMMAND ghostnote --type-notes 5 "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/guitar-techniques.gp")
  add_test(NAME app.cycles
    COMMAND ghostnote --cycles 3 "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp"
      "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/melody.gp3")
  # A start with settings of its own, as a person's start reads and writes
  # them, reports its moments from the process to the first frame (START-5,
  # START-2).
  add_test(NAME app.start_times
    COMMAND ghostnote --hold 1 --settings "${CMAKE_CURRENT_BINARY_DIR}/app_start_settings")
  set_tests_properties(app.start_times PROPERTIES
    PASS_REGULAR_EXPRESSION "start: main [0-9.]+ ms, application [0-9.]+ ms, engine [0-9.]+ ms, loaded [0-9.]+ ms, first frame [0-9.]+ ms [(]from (the process|main)[)].*smoke-test: ok")
  set_tests_properties(app.hold_after_playback PROPERTIES
    PASS_REGULAR_EXPRESSION "hold: 1 s[\r\n]+held: 0.5 s, [0-9]+ wake-ups, [0-9]+ frames[\r\n]+.*smoke-test: ok")
  set_tests_properties(app.type_notes PROPERTIES
    PASS_REGULAR_EXPRESSION "keys: 5 typed, 5 shown; to the frame: median [0-9.]+ ms, 95th percentile [0-9.]+ ms, worst [0-9.]+ ms; to the layout: median [0-9.]+ ms")
  set_tests_properties(app.cycles PROPERTIES
    PASS_REGULAR_EXPRESSION "mark: start[\r\n]+mark: cycle 1 open[\r\n]+mark: cycle 1 closed[\r\n]+mark: cycle 2 open.*mark: cycle 3 closed[\r\n]+cycles: 3 cycles[\r\n]+smoke-test: ok")
  # The check for a newer Ghostnote against GitHub's answers saved in a folder
  # (ADR-0192): nothing released, main a change ahead. A notice tells it, its
  # button opens the dialog with main's newest change, and asked again, the
  # same news is not told twice.
  add_test(NAME app.smoke_updates
    COMMAND ghostnote --smoke-test --updates-from "${CMAKE_CURRENT_SOURCE_DIR}/app/updates")
  set_tests_properties(app.smoke_updates PROPERTIES
    PASS_REGULAR_EXPRESSION "updates: new-on-main, 1 change.*notice: .*dialog: .*2099-01-01.*Keep the caret where it was after an undo.*smoke-test: ok;updates: unknown-build.*smoke-test: ok")
  set_tests_properties(app.smoke app.smoke_narrow app.smoke_menu app.smoke_open_tracks
    app.smoke_open_views app.smoke_open_text_tab app.smoke_open_missing app.smoke_songs
    app.smoke_tuner app.smoke_tuner_track app.smoke_song_pane app.smoke_measure app.smoke_lyrics
    app.smoke_mix app.smoke_effects app.hold app.hold_after_playback app.type_notes app.cycles app.start_times
    app.smoke_hold_still app.smoke_follow app.smoke_updates
    PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
      TIMEOUT 60)
  # The new song's edits end in a song with a measure wider than the page: the
  # status bar counts the layout issue (ADR-0150). Two of the layouts are the
  # Letter paper chosen in the layout settings and its undo, seventeen the
  # commands of the Layout menu, one each, three the grips: a drag, a drag
  # ended by Escape and the undo of the first, one each however many steps,
  # and two the hour the audio export is stopped in and its undo.
  set_tests_properties(app.smoke PROPERTIES
    PASS_REGULAR_EXPRESSION "layout issues: 1 \\(measureTooWide in measure 2\\)[\r\n]+.*smoke-test: ok \\(1 pages, [0-9]+ painted, 36 layouts\\)[\r\n]+graphics-backend: .+ \\(offscreen\\)")
  # A file's smoke test lays out once more for the note a click puts on a
  # staff of notation, which it undoes (ADR-0200).
  # Two more than quartet.gp4 lays out alone: the tuning fields follow a capo
  # moved and undone.
  set_tests_properties(app.smoke_song_pane PROPERTIES
    PASS_REGULAR_EXPRESSION "smoke-test: ok \\(1 pages, [0-9]+ painted, 14 layouts\\)")
  # The file opened is the first of the recent scores (ADR-0071) with the two
  # things its import dropped. What its exports hold is checked in the
  # app.exporting tests (ADR-0181).
  set_tests_properties(app.smoke_open_tracks PROPERTIES
    PASS_REGULAR_EXPRESSION "recent: quartet \\(GP4\\)[\r\n]+import: 3 warnings[\r\n]+.*smoke-test: ok \\(1 pages, [0-9]+ painted, 12 layouts\\)")
  set_tests_properties(app.smoke_open_views PROPERTIES
    PASS_REGULAR_EXPRESSION "smoke-test: ok \\(1 pages, [0-9]+ painted, 10 layouts\\)")
  # Three more: the measure popup follows a measure inserted, edited and undone.
  set_tests_properties(app.smoke_measure PROPERTIES
    PASS_REGULAR_EXPRESSION "smoke-test: ok \\(1 pages, [0-9]+ painted, 13 layouts\\)")
  # Three more: the note effects palette lights the tiles of effects set on a
  # note typed, and puts them out again on undo.
  set_tests_properties(app.smoke_effects PROPERTIES
    PASS_REGULAR_EXPRESSION "smoke-test: ok \\(1 pages, [0-9]+ painted, 13 layouts\\)")
  set_tests_properties(app.smoke_narrow app.smoke_menu app.smoke_hold_still PROPERTIES
    PASS_REGULAR_EXPRESSION "smoke-test: ok")
  set_tests_properties(app.smoke_follow PROPERTIES
    PASS_REGULAR_EXPRESSION "follow: in view after [0-9]+ ticks[\r\n]+loop: measures 3 to 6, [1-9][0-9]* bands?[\r\n]+.*smoke-test: ok")
  set_tests_properties(app.smoke_open_missing PROPERTIES WILL_FAIL TRUE)
  set_tests_properties(app.smoke_songs PROPERTIES
    PASS_REGULAR_EXPRESSION "songs: 2 open: [^\r\n]+ \\| [^\r\n]+[\r\n]+songs: pasted measure 1 of [^\r\n]+ into measure 2 of [^\r\n]+[\r\n]+songs: closed the second, 1 open[\r\n]+.*smoke-test: ok")
  set_tests_properties(app.hold PROPERTIES PASS_REGULAR_EXPRESSION
    "hold: 1 s[\r\n]+held: 0.5 s, [0-9]+ wake-ups, [0-9]+ frames[\r\n]+.*smoke-test: ok")
  set_tests_properties(app.smoke_tuner_track PROPERTIES
    PASS_REGULAR_EXPRESSION "tuner: E1 A1 D2 G2[\r\n]+tuner: D1 G1 C2 F2[\r\n]+tuner: E1 A1 D2 G2[\r\n]+.*smoke-test: ok")

  # Recovery copies (ADR-0106): a run edits a new song and, once the song's
  # copy is written, quits at once as a crash would; the next start offers the
  # copy back and recovers it as an unsaved song.
  set(_recovery_folder "${CMAKE_CURRENT_BINARY_DIR}/recovery-check")
  add_test(NAME app.smoke_recovery_clean
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_recovery_folder}")
  add_test(NAME app.smoke_recovery_crash
    COMMAND ghostnote --smoke-test --recovery-folder "${_recovery_folder}" --crash-after-recovery-copy)
  add_test(NAME app.smoke_recovery
    COMMAND ghostnote --smoke-test --recovery-folder "${_recovery_folder}")
  set_tests_properties(app.smoke_recovery_clean PROPERTIES FIXTURES_SETUP recovery_clean)
  set_tests_properties(app.smoke_recovery_crash app.smoke_recovery PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60)
  set_tests_properties(app.smoke_recovery_crash PROPERTIES
    FIXTURES_REQUIRED recovery_clean
    FIXTURES_SETUP recovery_left
    PASS_REGULAR_EXPRESSION "smoke-test: ok \\(left a recovery copy\\)")
  # Alone: it tells the copy a crash left by taking the lock that run held
  # (ADR-0106), and among the parallel tests that lock was once found still
  # taken (most likely the crashed run's process id given to another ghostnote,
  # or its lock file held open by another process).
  set_tests_properties(app.smoke_recovery PROPERTIES
    RUN_SERIAL TRUE
    FIXTURES_REQUIRED recovery_left
    PASS_REGULAR_EXPRESSION "recovery: Left by a crash[\r\n]+.*smoke-test: ok")

  # The window's state from one run to the next (ADR-0137): a run that finds
  # nothing kept moves and resizes the window, closes the effects palette,
  # opens the song panel, zooms in by hand, chooses a dark theme (ADR-0288),
  # lightens the page and shows the continuous view, and quits; the next run
  # opens the window as it was left.
  set(_window_state "${CMAKE_CURRENT_BINARY_DIR}/window-state-check.ini")
  set(_window_state_line "760x480 at 20,40, effects closed, song panel open, zoom 125 % by hand, dark theme high-contrast, white page, continuous view, lower panel open at 260, lanes notes dynamics pan")
  add_test(NAME app.smoke_window_state_clean
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${_window_state}")
  add_test(NAME app.smoke_window_state_keep
    COMMAND ghostnote --smoke-test --window-state "${_window_state}")
  add_test(NAME app.smoke_window_state
    COMMAND ghostnote --smoke-test --window-state "${_window_state}")
  set_tests_properties(app.smoke_window_state_clean PROPERTIES FIXTURES_SETUP window_state_clean)
  set_tests_properties(app.smoke_window_state_keep app.smoke_window_state PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60)
  set_tests_properties(app.smoke_window_state_keep PROPERTIES
    FIXTURES_REQUIRED window_state_clean
    FIXTURES_SETUP window_state_kept
    PASS_REGULAR_EXPRESSION "window state kept: ${_window_state_line}[\r\n]+smoke-test: ok")
  set_tests_properties(app.smoke_window_state PROPERTIES
    FIXTURES_REQUIRED window_state_kept
    PASS_REGULAR_EXPRESSION "window state restored: ${_window_state_line}[\r\n]+smoke-test: ok")

  # A SoundFont from the command line (ADR-0043), the test font of the CLI
  # tests: the window plays through it, keeps it when another file fails to
  # open, and goes back to the built-in synthesizer.
  add_test(NAME app.smoke_soundfont
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp"
      --soundfont "${CMAKE_CURRENT_BINARY_DIR}/cli/test-soundfont.sf2")
  set_tests_properties(app.smoke_soundfont PROPERTIES
    FIXTURES_REQUIRED cli_soundfont
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60
    PASS_REGULAR_EXPRESSION "sound: test-soundfont[\r\n]+pages kept: [0-9]+[\r\n]+smoke-test: ok")

  # The SoundFont that comes with the packages (ADR-0069), where they put it
  # around the app: the test SoundFont, there for this test alone.
  if(APPLE)
    set(_included_soundfonts "$<TARGET_BUNDLE_CONTENT_DIR:ghostnote>/Resources/soundfonts")
  else()
    set(_included_soundfonts "$<TARGET_FILE_DIR:ghostnote>/../share/ghostnote/soundfonts")
  endif()
  add_test(NAME app.included_soundfont_put
    COMMAND "${CMAKE_COMMAND}" "-DFROM=${CMAKE_CURRENT_BINARY_DIR}/cli/test-soundfont.sf2"
      "-DTO=${_included_soundfonts}" -P "${CMAKE_CURRENT_SOURCE_DIR}/app/included_soundfont.cmake")
  add_test(NAME app.included_soundfont_remove
    COMMAND "${CMAKE_COMMAND}" "-DTO=${_included_soundfonts}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/app/included_soundfont.cmake")
  # Before the SoundFont is put there, the option fails with a message.
  set_tests_properties(app.included_soundfont_put PROPERTIES
    FIXTURES_REQUIRED cli_soundfont FIXTURES_SETUP app_included_soundfont
    DEPENDS app.included_soundfont_none)
  set_tests_properties(app.included_soundfont_remove PROPERTIES
    FIXTURES_CLEANUP app_included_soundfont)
  add_test(NAME app.smoke_included_soundfont
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp" --included-soundfont)
  set_tests_properties(app.smoke_included_soundfont PROPERTIES
    FIXTURES_REQUIRED app_included_soundfont
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60
    PASS_REGULAR_EXPRESSION "sound: test-soundfont[\r\n]+pages kept: [0-9]+[\r\n]+smoke-test: ok")
  add_test(NAME app.included_soundfont_none COMMAND ghostnote --included-soundfont)
  set_tests_properties(app.included_soundfont_none PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    PASS_REGULAR_EXPRESSION "no SoundFont comes with this build of Ghostnote")

  # SFZ instruments from the command line (ADR-0066), the test guitar of the
  # CLI tests for the basses of band.gp: its bass track plays the instrument
  # and the others keep the built-in synthesizer; a file that fails keeps it,
  # and the basses can go back to the built-in synthesizer.
  add_test(NAME app.smoke_sfz
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp"
      --bass-sfz "${CMAKE_CURRENT_BINARY_DIR}/cli/test-sfz/test-guitar.sfz")
  set_tests_properties(app.smoke_sfz PROPERTIES
    FIXTURES_REQUIRED cli_sfz
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60
    PASS_REGULAR_EXPRESSION "sfz: guitars none, basses test-guitar[\r\n]+sounds: test-guitar, piano, drums, wind[\r\n]+(.*[\r\n]+)?smoke-test: ok")

  # The guitar SFZ instrument that comes with the packages (ADR-0072), where
  # they put it around the app: the CLI tests' SFZ folder, there for this test
  # alone, whose first instrument by name is test-flac.
  if(APPLE)
    set(_included_sfz "$<TARGET_BUNDLE_CONTENT_DIR:ghostnote>/Resources/sfz")
  else()
    set(_included_sfz "$<TARGET_FILE_DIR:ghostnote>/../share/ghostnote/sfz")
  endif()
  add_test(NAME app.included_guitar_sfz_put
    COMMAND "${CMAKE_COMMAND}" "-DFROM=${CMAKE_CURRENT_BINARY_DIR}/cli/test-sfz"
      "-DTO=${_included_sfz}" -P "${CMAKE_CURRENT_SOURCE_DIR}/app/included_soundfont.cmake")
  add_test(NAME app.included_guitar_sfz_remove
    COMMAND "${CMAKE_COMMAND}" "-DTO=${_included_sfz}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/app/included_soundfont.cmake")
  # Before the instrument is put there, the option fails with a message.
  set_tests_properties(app.included_guitar_sfz_put PROPERTIES
    FIXTURES_REQUIRED cli_sfz FIXTURES_SETUP app_included_guitar_sfz
    DEPENDS app.included_guitar_sfz_none)
  set_tests_properties(app.included_guitar_sfz_remove PROPERTIES
    FIXTURES_CLEANUP app_included_guitar_sfz)
  add_test(NAME app.smoke_included_guitar_sfz
    COMMAND ghostnote --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/guitar-techniques.gp"
      --included-guitar-sfz)
  set_tests_properties(app.smoke_included_guitar_sfz PROPERTIES
    FIXTURES_REQUIRED app_included_guitar_sfz
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60
    PASS_REGULAR_EXPRESSION "sfz: guitars test-flac, basses none[\r\n]+sounds: test-flac[\r\n]+(.*[\r\n]+)?smoke-test: ok")
  add_test(NAME app.included_guitar_sfz_none COMMAND ghostnote --included-guitar-sfz)
  set_tests_properties(app.included_guitar_sfz_none PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    PASS_REGULAR_EXPRESSION "no guitar SFZ instrument comes with this build of Ghostnote")

  # A song of several pages: the notes typed on the first page leave the others
  # as they were, so those keep their textures instead of being painted again.
  set(GHOSTNOTE_APP_LONG_SONG "${CMAKE_CURRENT_BINARY_DIR}/app-long-song.ghost")
  add_test(NAME app.make_long_song
    COMMAND ghostnote-cli edit --out "${GHOSTNOTE_APP_LONG_SONG}" "add-track electric-guitar"
      "append-measures 160")
  set_tests_properties(app.make_long_song PROPERTIES FIXTURES_SETUP app_long_song)
  add_test(NAME app.smoke_keeps_pages COMMAND ghostnote --smoke-test "${GHOSTNOTE_APP_LONG_SONG}")
  set_tests_properties(app.smoke_keeps_pages PROPERTIES
    FIXTURES_REQUIRED app_long_song
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60
    PASS_REGULAR_EXPRESSION "pages kept: [1-9][0-9]*[\r\n]+smoke-test: ok \\([0-9]+ pages")

  # The UI in Spanish: the catalog compiled into the executable loads and the
  # window loads with it. Every string has a translation in every language.
  add_test(NAME app.smoke_spanish COMMAND ghostnote --smoke-test --language es)
  add_test(NAME app.language_unknown COMMAND ghostnote --smoke-test --language xx)
  set_tests_properties(app.smoke_spanish app.language_unknown PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 60)
  set_tests_properties(app.smoke_spanish PROPERTIES
    PASS_REGULAR_EXPRESSION "ui language: es[\r\n]+layout issues: 1 \\(measureTooWide in measure 2\\)[\r\n]+pages kept: [0-9]+[\r\n]+smoke-test: ok")
  set_tests_properties(app.language_unknown PROPERTIES
    PASS_REGULAR_EXPRESSION "no translation for language \"xx\"")

  # Each theme (ADR-0288): the window loads in it with no QML warning, and a
  # song's pages are painted in its colours in every view. A theme added to
  # themes.cpp is added here.
  foreach(_theme_kind IN ITEMS "ghostnote-light light" "sepia light" "ghostnote-dark dark"
                               "high-contrast dark")
    string(REPLACE " " ";" _theme_kind "${_theme_kind}")
    list(GET _theme_kind 0 _theme)
    list(GET _theme_kind 1 _kind)
    add_test(NAME app.smoke_theme_${_theme}
      COMMAND ghostnote --smoke-test --theme ${_theme} "${CMAKE_CURRENT_SOURCE_DIR}/corpus/gp/band.gp")
    set_tests_properties(app.smoke_theme_${_theme} PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
      TIMEOUT 60
      PASS_REGULAR_EXPRESSION "theme: ${_theme} \\(${_kind}\\)[\r\n]+.*smoke-test: ok \\([0-9]+ pages")
  endforeach()
  add_test(NAME app.translations_complete
    COMMAND ${CMAKE_COMMAND}
      -DLUPDATE=$<TARGET_FILE:Qt6::lupdate>
      -DLCONVERT=$<TARGET_FILE:Qt6::lconvert>
      -DAPP_DIR=${PROJECT_SOURCE_DIR}/src/app
      -DSOURCE_LANGUAGE=en
      -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/translations
      -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_translations.cmake)
endif()
