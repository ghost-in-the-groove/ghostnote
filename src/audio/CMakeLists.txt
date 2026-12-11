# ghostnote_audio: the sequencer, the built-in synthesizer, offline rendering,
# real-time-safe DSP and audio file helpers. Pure C++23.
add_library(ghostnote_audio STATIC
  src/audio_export.cpp
  src/block_timer.cpp
  src/colour.cpp
  src/amp.cpp
  src/amp_core.cpp
  src/compressor.cpp
  src/cabinet.cpp
  src/convolution.cpp
  src/resampler.cpp
  src/delay.cpp
  src/drive.cpp
  src/drive_pedals.cpp
  src/effect_chain.cpp
  src/fft.cpp
  src/equalizer.cpp
  src/limiter.cpp
  src/modulation.cpp
  src/multiband.cpp
  src/rotary.cpp
  src/oversampler.cpp
  src/saturation.cpp
  src/saturation_core.cpp
  src/offline_renderer.cpp
  src/output_device.cpp
  src/pitch_detector.cpp
  src/pedal.cpp
  src/player.cpp
  src/program_set.cpp
  src/recording_playback.cpp
  src/recording_stream.cpp
  src/recording_stretch.cpp
  src/recording_sync.cpp
  src/reverb.cpp
  src/rig.cpp
  src/reverb_design.cpp
  src/sample_ring.cpp
  src/sequence.cpp
  src/sfz.cpp
  src/sfz_bank.cpp
  src/sfz_path.cpp
  src/sound_bank.cpp
  src/speed_trainer.cpp
  src/trainer_session.cpp
  src/track_engine.cpp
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
add_library(ghostnote_audio_sndfile STATIC
  backend_sndfile/src/audio_files.cpp
  backend_sndfile/src/export_request.cpp)
add_library(ghostnote::audio_sndfile ALIAS ghostnote_audio_sndfile)

target_include_directories(ghostnote_audio_sndfile PUBLIC backend_sndfile/include)
target_link_libraries(ghostnote_audio_sndfile
  PUBLIC
    ghostnote::audio
  PRIVATE
    ghostnote::files
    SndFile::sndfile)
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
