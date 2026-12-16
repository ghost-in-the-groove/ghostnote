# Coverage-guided libFuzzer targets (SEC-14) and non-libFuzzer corpus replay
# tests that run in every build (dev, release, sanitize, Windows, macOS, Linux).

add_library(ghostnote_fuzz_harnesses STATIC fuzz_harnesses.cpp)
target_link_libraries(ghostnote_fuzz_harnesses PUBLIC ghostnote::io ghostnote::audio
  ghostnote::audio_nam ghostnote::chat)
ghostnote_target_warnings(ghostnote_fuzz_harnesses)

if(GHOSTNOTE_BUILD_FUZZERS)
  set(GHOSTNOTE_FUZZER_TARGETS
    fuzz_gp3_5
    fuzz_gpx
    fuzz_gp6_8
    fuzz_musicxml
    fuzz_midi
    fuzz_text_tab
    fuzz_ghost
    fuzz_sfz
    fuzz_wav
    fuzz_flac
    fuzz_nam
    fuzz_acp
    fuzz_mcp)
  foreach(target IN LISTS GHOSTNOTE_FUZZER_TARGETS)
    add_executable(${target} ${target}.cpp)
    target_link_libraries(${target} PRIVATE ghostnote_fuzz_harnesses)
    ghostnote_target_warnings(${target})
    target_link_options(${target} PRIVATE -fsanitize=fuzzer)
  endforeach()
  add_custom_target(ghostnote_fuzzers DEPENDS ${GHOSTNOTE_FUZZER_TARGETS})
endif()

if(GHOSTNOTE_BUILD_TESTS)
  add_executable(ghostnote_fuzz_corpus_tests test_fuzz_corpus.cpp
    "${PROJECT_SOURCE_DIR}/tests/no_error_dialogs.cpp")
  target_link_libraries(ghostnote_fuzz_corpus_tests PRIVATE ghostnote_fuzz_harnesses Catch2::Catch2WithMain)
  target_compile_definitions(ghostnote_fuzz_corpus_tests PRIVATE
    GHOSTNOTE_FUZZ_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/corpus"
    GHOSTNOTE_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tests/corpus")
  ghostnote_target_warnings(ghostnote_fuzz_corpus_tests)
  catch_discover_tests(ghostnote_fuzz_corpus_tests
    TEST_PREFIX "fuzz."
    DISCOVERY_MODE PRE_TEST)
endif()
