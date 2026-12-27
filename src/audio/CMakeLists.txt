# ghostnote_audio: the sequencer, the built-in synthesizer, offline rendering,
# real-time-safe DSP and audio file helpers. Pure C++23.
add_library(ghostnote_audio STATIC
  src/audio_export.cpp
  src/bank_loader.cpp
  src/block_timer.cpp
  src/colour.cpp
  src/amp.cpp
  src/amp_core.cpp
  src/compressor.cpp
  src/cabinet.cpp
  src/capture_block.cpp
  src/convolution.cpp
  src/resampler.cpp
  src/delay.cpp
  src/drive.cpp
  src/drive_pedals.cpp
  src/effect_chain.cpp
  src/fft.cpp
  src/gate.cpp
  src/equalizer.cpp
  src/limiter.cpp
  src/library_scan.cpp
  src/modulation.cpp
  src/multiband.cpp
  src/rotary.cpp
  src/wah.cpp
  src/volume.cpp
  src/oversampler.cpp
  src/saturation.cpp
  src/saturation_core.cpp
  src/offline_renderer.cpp
  src/output_device.cpp
  src/pitch_detector.cpp
  src/pedal.cpp
  src/player.cpp
  src/program_set.cpp
  src/source_layers.cpp
  src/recording_playback.cpp
  src/recording_stream.cpp
  src/recording_stretch.cpp
  src/recording_sync.cpp
  src/reverb.cpp
  src/rig.cpp
  src/rig_cost.cpp
  src/input_level.cpp
  src/reverb_design.cpp
  src/sample_ring.cpp
  src/sequence.cpp
  src/sfz.cpp
  src/sfz_bank.cpp
  src/sfz_path.cpp
  src/sound_bank.cpp
  src/sound_bank_chain.cpp
  src/sound_level.cpp
  src/speed_trainer.cpp
  src/trainer_session.cpp
  src/track_engine.cpp
  src/track_sound.cpp
  src/track_rigs.cpp
  src/synth.cpp
  src/tone_generator.cpp
  src/transient_shaper.cpp
  src/tuner.cpp
  src/wav_reader.cpp
  src/flac_reader.cpp
  src/loudness.cpp
  src/meters.cpp
  src/wav_writer.cpp)
add_library(ghostnote::audio ALIAS ghostnote_audio)

target_include_directories(ghostnote_audio PUBLIC include)
target_include_directories(ghostnote_audio SYSTEM PRIVATE ${GHOSTNOTE_SIGNALSMITH_STRETCH_INCLUDE_DIRS})
# pffft stays behind detail::Fft (src/fft.hpp), never in a public header.
target_link_libraries(ghostnote_audio PUBLIC ghostnote::core PRIVATE ghostnote::files pffft::pffft)
ghostnote_target_warnings(ghostnote_audio)

# ghostnote_audio_juce: the only target that sees JUCE (ADR-0002). Its public
# header is plain C++; JUCE stays an implementation detail behind a pimpl.
add_library(ghostnote_audio_juce STATIC
  backend_juce/src/com_apartment.cpp
  backend_juce/src/microphone_input.cpp
  backend_juce/src/midi_input.cpp
  backend_juce/src/system_audio.cpp)
add_library(ghostnote::audio_juce ALIAS ghostnote_audio_juce)

target_include_directories(ghostnote_audio_juce PUBLIC backend_juce/include)
target_link_libraries(ghostnote_audio_juce
  PUBLIC
    ghostnote::audio
  PRIVATE
    juce::juce_audio_devices
    juce::juce_audio_basics
    juce::juce_events
    juce::juce_core
    juce::juce_recommended_config_flags
    # CoIncrementMTAUsage(), so that a device can open on a worker (ADR-0122).
    $<$<PLATFORM_ID:Windows>:ole32>)
target_compile_definitions(ghostnote_audio_juce PRIVATE
  JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
  JUCE_STANDALONE_APPLICATION=1
  JUCE_USE_CURL=0
  JUCE_WEB_BROWSER=0
  JUCE_MODAL_LOOPS_PERMITTED=0
  # Debug builds would otherwise print "JUCE vX.Y.Z" to stderr at start-up on
  # macOS and Linux, polluting ghostnote-cli output.
  JUCE_DISABLE_JUCE_VERSION_PRINTING=1)
target_compile_options(ghostnote_audio_juce PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/bigobj>)
# Strict warnings for our files only; JUCE's module sources compile in this target too.
ghostnote_source_warnings(backend_juce/src/system_audio.cpp backend_juce/src/midi_input.cpp
                          backend_juce/src/microphone_input.cpp backend_juce/src/com_apartment.cpp)

# ghostnote_audio_sndfile: audio files through libsndfile (ADR-0251): renders
# encoded as FLAC, MP3 (LAME) and Ogg Vorbis, and recordings decoded. Its
# public header is plain C++; libsndfile stays in its source.
find_package(SndFile CONFIG REQUIRED)
find_package(pugixml CONFIG REQUIRED)
find_package(yyjson CONFIG REQUIRED)
add_library(ghostnote_audio_sndfile STATIC
  backend_sndfile/src/audio_files.cpp
  backend_sndfile/src/gp_bank.cpp
  backend_sndfile/src/gp_catalog.cpp
  backend_sndfile/src/gp_resolver.cpp
  backend_sndfile/src/export_request.cpp)
add_library(ghostnote::audio_sndfile ALIAS ghostnote_audio_sndfile)

target_include_directories(ghostnote_audio_sndfile PUBLIC backend_sndfile/include)
target_link_libraries(ghostnote_audio_sndfile
  PUBLIC
    ghostnote::audio
  PRIVATE
    ghostnote::files
    SndFile::sndfile
    pugixml::pugixml
    yyjson::yyjson)
ghostnote_target_warnings(ghostnote_audio_sndfile)

# ghostnote_audio_fluid: SoundFonts as sound banks, through FluidSynth (ADR-0043).
# Its public header is plain C++; FluidSynth stays in its source.
add_library(ghostnote_audio_fluid STATIC backend_fluid/src/sound_font.cpp)
add_library(ghostnote::audio_fluid ALIAS ghostnote_audio_fluid)

target_include_directories(ghostnote_audio_fluid PUBLIC backend_fluid/include)
target_link_libraries(ghostnote_audio_fluid
  PUBLIC
    ghostnote::audio
  PRIVATE
    ghostnote::files
    FluidSynth::libfluidsynth)
ghostnote_target_warnings(ghostnote_audio_fluid)

# ghostnote_audio_nam: captures of real amps and pedals played by
# NeuralAmpModelerCore, resampled around by r8brain-free-src (ADR-0212,
# ADR-0410 section 9). Its public header is plain C++; both libraries, Eigen and
# nlohmann-json stay in its source. ghostnote_nam_core compiles their sources
# without the project's warnings; NeuralAmpModelerCore registers each network
# kind from a file-scope object, so the whole archive is linked.
find_package(Eigen3 CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
file(GLOB GHOSTNOTE_NAM_SOURCES CONFIGURE_DEPENDS
  "${nam_core_SOURCE_DIR}/NAM/*.cpp" "${nam_core_SOURCE_DIR}/NAM/*/*.cpp")
add_library(ghostnote_nam_core STATIC ${GHOSTNOTE_NAM_SOURCES} "${r8brain_SOURCE_DIR}/r8bbase.cpp")
get_target_property(GHOSTNOTE_JSON_INCLUDE nlohmann_json::nlohmann_json INTERFACE_INCLUDE_DIRECTORIES)
# NeuralAmpModelerCore includes "json.hpp" from nlohmann's own folder.
target_include_directories(ghostnote_nam_core SYSTEM PUBLIC
  "${nam_core_SOURCE_DIR}" "${nam_core_SOURCE_DIR}/NAM" "${r8brain_SOURCE_DIR}"
  "${GHOSTNOTE_JSON_INCLUDE}/nlohmann")
target_link_libraries(ghostnote_nam_core PUBLIC Eigen3::Eigen nlohmann_json::nlohmann_json)
# Float samples, as Ghostnote's audio engine; the A2 fast path, as in
# NeuralAmpModelerCore's own build.
target_compile_definitions(ghostnote_nam_core PUBLIC NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST)
if(MSVC)
  target_compile_options(ghostnote_nam_core PRIVATE /W0 /bigobj /EHsc)
else()
  target_compile_options(ghostnote_nam_core PRIVATE -w)
endif()

add_library(ghostnote_audio_nam STATIC backend_nam/src/nam_about.cpp
  backend_nam/src/nam_captures.cpp)
add_library(ghostnote::audio_nam ALIAS ghostnote_audio_nam)
target_include_directories(ghostnote_audio_nam PUBLIC backend_nam/include)
target_link_libraries(ghostnote_audio_nam
  PUBLIC
    ghostnote::audio
  PRIVATE
    "$<LINK_LIBRARY:WHOLE_ARCHIVE,ghostnote_nam_core>")
ghostnote_target_warnings(ghostnote_audio_nam)
if(MSVC)
  # The parser of nlohmann-json's binary formats comes with its SAX reader; with
  # one that takes any value, code of it is never reached, which MSVC says of
  # system headers too.
  set_source_files_properties(backend_nam/src/nam_about.cpp PROPERTIES COMPILE_OPTIONS "/wd4702")
endif()
