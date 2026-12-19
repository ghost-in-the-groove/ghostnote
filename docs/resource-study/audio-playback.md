# Audio: the cost of playing and of the sounds held

Part of the resource study of 2026-12-01 (see `README.md` in this folder); a static reading of `main` at `c4a5b88`; numbers quoted from `docs/performance.md` are marked recorded, the rest are estimates.

## How this area uses the machine today

Processor. Playing is paid on the audio thread, per buffer, one track after another. Recorded: playing the large 20-track song through MuseScore General costs 16.7 % of a core in the app (20.5 % before ADR-0146). Offline, the same SoundFont costs 477 s of processor time for 1000 s of audio, about 2.4 % of a core per track, against 30 s for the built-in synthesizer (recorded). The two figures do not agree per track (16.7 % over 20 tracks is about 0.8 % each): the app figure was held for 10 s of the song, the offline one covers all of it. The distortion costs 1.2 ms per second per driven track, 0.12 % of a core (recorded). A paused player with nothing ringing costs 44 µs per second for 20 tracks (recorded).

`Player::renderBlock` cuts short only the case "paused and nothing rings". While the song plays it calls every track's sound, whether the track is muted, soloed out or has no voice sounding. The fader is read afterwards, in the mix.

Memory. Recorded working set while playing through MuseScore General: 379 MiB (433 private); the CLI render takes about 2.6 MiB per SoundFont track past the first. The SoundFont is loaded once and shared by every track's synthesizer (ADR-0146). Each SoundFont track is its own FluidSynth with 128 voices. A song replaced by an edit is parked by the audio thread and freed by the control thread in `Player::tidy()`, which runs in `publish()` (before the hand-over) and in the transport timer; the timer runs only while playing or after a seek.

Disk. Nothing in this area reads the disk while playing. Sounds are read when they are made, on a worker, and kept across loads when they still fit.

Interface thread. It pays `publish()`, the deletion of the song before, and the whole tuner: opening the input device and detecting pitch (recorded 0.39 to 1.07 ms per window, about 30 windows a second).

## Findings

| Id | Finding | Axis | Impact | Effort | Verdict | Where |
|---|---|---|---|---|---|---|
| AUDIO-1 | Muted and soloed-out tracks are synthesised in full and then discarded | cpu | medium | S | done | `src/audio/src/player.cpp:574` |
| AUDIO-4 | Each SoundFont track is its own FluidSynth with 128 voices, and the per-voice cost has no recorded breakdown | cpu | medium | M | closed | `src/audio/backend_fluid/src/sound_font.cpp:99` |
| AUDIO-2 | A track with no voice sounding still runs its whole sound chain while the song plays | cpu | low | M | closed | `src/audio/src/playback.hpp:246` |
| AUDIO-3 | The song let go of is freed on the interface thread, and only when the transport ticks | memory | low | S | done | `src/app/src/audio_controller.cpp:178` |
| AUDIO-5 | The tuner opens its input device on a worker thread (`QtConcurrent::run`) | latency | low | S | done (`PS-04`, `0b205aba`, PR #701) | `src/app/src/tuner_controller.cpp:227` |

### AUDIO-1 · Muted and soloed-out tracks are synthesised in full and then discarded

Where: `src/audio/src/player.cpp:574` (the render), `src/audio/src/player.cpp:612` (the mix), `src/audio/src/playback.hpp:172` (the early return at level zero), `src/audio/src/offline_renderer.cpp:137`.

Axis, impact, effort, verdict: cpu, medium, S, done.

Evidence:

```cpp
for (Loaded::Track& track : current_->tracks) {
    detail::playTrack(*track.sound, track.events, track.next, frame_,
                      slice(track.buffer, done, count), slice(track.right, done, count),
                      [](const detail::FrameEvent&) noexcept {});
}
```

Why it matters: audio thread, every buffer while playing. The fader's `audible` flag is read only in `Loaded::level()` for the mix, and `mixInto()` returns at level zero after the sound has already rendered. Soloing one track to practise still pays the other 19. The offline renderer does the same: every player renders, and `audible` only sets the level.

Proposal: in `renderBlock`, when a track's applied level and its target level are both zero, do not render it. Reset the sound once on entering that state and move `track.next` past the block with `firstAt(events, frame_ + count)`. The block where the level changes still renders, so the ramp stays free of clicks. Offline: skip a track that is not audible, still walking its events when `logEvents` is set. No allocation and no lock: two float compares per track per block.

How to measure it: a bench row next to the paused-player one: one second of the large song's player in 512-frame blocks with 19 of 20 tracks muted, built-in and SoundFont, before and after. App: `--hold` playing the large song through MuseScore General with one track soloed. Offline: the WAV of a song with a muted track must stay identical byte for byte, on one thread and on many.

Second reading: the code is as quoted, at the line cited, and nothing mitigates it; `docs/performance-study.md` already lists it as audio/A4 (low, partial) with the same proposal, and it was not done. The size in the first reading does not hold: 19 tracks at 2.4 % would be 45 % of a core, more than the 16.7 % recorded for all 20 tracks in the app. The saving in the app is bounded by that 16.7 %, so at most about 15 % of one core with one track soloed (estimate); impact lowered from high to medium. Two qualifications to the proposal. A note already sounding when a track is unmuted stays silent until its next attack: a person who toggles solo while listening will hear long notes missing, so this needs a listening check, or the skip can wait a short time after the level reaches zero. And a track that is not audible mixes to zero with or without a mix curve (`levelOf` returns silence), so the offline skip does not need the "no mix curve" condition.

Done on 2026-12-01 (ADR-0222, PR #390): muted and soloed-out tracks skip rendering once their mix level reaches zero and advance `track.next` so held notes strike again when unmuted. Measured on `1 s` of the 20-track large song with 19 tracks muted (`docs/performance.md`): `10.45 ms` -> `0.58 ms` (built-in synth) and `73.9 ms` -> `3.70 ms` (MuseScore General); offline renderer leaves quiet tracks out with 76 corpus WAV renders identical byte for byte.

### AUDIO-4 · Each SoundFont track is its own FluidSynth with 128 voices, and the per-voice cost has no recorded breakdown

Where: `src/audio/backend_fluid/src/sound_font.cpp:99` (settings), `:34` (`kPolyphony = 128`), `:499` (where it is used).

Axis, impact, effort, verdict: cpu, medium, M, closed.

Evidence:

```cpp
fluid_settings_setint(settings, "synth.polyphony", polyphony);
fluid_settings_setint(settings, "synth.reverb.active", 0);
fluid_settings_setint(settings, "synth.chorus.active", 0);
fluid_settings_setint(settings, "synth.dynamic-sample-loading", 1); // only what plays
fluid_settings_setint(settings, "synth.threadsafe-api", 0);         // no locks
fluid_settings_setint(settings, "synth.cpu-cores", 1);
```

Why it matters: this is the costliest thing Ghostnote does (recorded: 477 s of processor time for 1000 s of audio, about 2.4 % of a core per track; "the time goes to FluidSynth's voices"). No interpolation method is set anywhere in `src/audio`, so FluidSynth's default applies. Nothing recorded says how many voices a track holds, so it is not known whether the cost is many release tails or a few costly voices.

Proposal: measure before changing anything. Record the peak and the mean of `fluid_synth_get_active_voice_count` per track over the CLI render of the large song. If the mean is far above the notes held, try a polyphony sized from the measured peak. Separately, time the render with a cheaper interpolation as an A/B. Keep either only if listening on the reference songs finds no difference.

How to measure it: CLI render of the large song through MuseScore General: processor seconds per 1000 s of audio and peak working set, before and after each knob on its own; then the app's playing figure (recorded 16.7 % of a core, 379 MiB).

Measured on 2026-12-02 (ADR-0240; the voice counts are in
`docs/performance.md`): a guitar track holds 12.8 voices on average and 16
at most, a piano track 34 and 42, for 1.9 notes held, so the cost is the
release tails, and the 464 s recorded are for twenty grand pianos. Each
setting was then tried on its own with `ghostnote-cli render-audio` of the
large song of `scripts/usage.py` (20 tracks of grand piano, 1000 s) through
MuseScore General, release build, set for the measurement only: the four run
alternately three times, medians, then each rendered once to a WAV file and
compared sample by sample with the first. The machine was busy with other
builds, and the processor time of a render on every core varied by up to a
third from run to run. Times: wall s, CPU s. Memory: peak working set / peak
private MiB.

| Setting | Time | Memory | The WAV file against 128 voices, fourth order |
|---|---|---|---|
| 128 voices, fourth-order interpolation (as it is) | 45.8, 405 | 200 / 203 | |
| 32 voices | 32.8, 448 | 179 / 181 | 1.4 million samples of 96.2 million differ, by at most 2 of 32767 (82.7 dB below the signal) |
| 16 voices | 35.1, 494 | 175 / 177 | 89.2 million differ, by up to 2204 (26.1 dB below) |
| linear interpolation | 36.6, 404 | 200 / 203 | 78.4 million differ, by up to 36 (55.6 dB below) |

On one thread (`bench -- "[soundfont]"`, the large song of the benchmarks as
guitars, which never needs more than 16 voices, lowest mean of three
alternate runs), one second of all 20 tracks took 74.9 ms as it is, 77.3 ms
with 32 voices and 68.0 ms with linear interpolation. Held to one core, the
whole render of the piano song took 176 s of processor time (219 s of
wall time, a build sharing the core), against 392 to 451 s on every core.

Neither was kept: fewer voices save about 11 KiB a voice and no processor
time, and cut tails wherever a track sounds more voices than the bound,
which the piano tracks here already do at 32; linear interpolation saves 9 %
of the processor time and changes nearly every sample.

Second reading: the settings are as quoted and no call sets the interpolation; `kPolyphony` is 128. This is a question to measure, not a defect: no cost is shown beyond the recorded total. Both knobs change the sound (a stolen voice is a cut tail; linear interpolation dulls high notes), so every golden render changes and the gain must be weighed by ear. The memory share put on the 128 voices is a guess. Verdict partial; impact kept at medium only because the total it aims at is the largest recorded in the area.

Closed on 2026-12-02 (ADR-0240, PR #405): per-voice counts and A/B renders are recorded above and in `docs/performance.md`; neither lower polyphony nor linear interpolation was kept because both change the rendered audio.

### AUDIO-2 · A track with no voice sounding still runs its whole sound chain while the song plays

Where: `src/audio/src/playback.hpp:246`, `src/audio/backend_fluid/src/sound_font.cpp:362`, `src/audio/src/drive.cpp:80`, `src/audio/src/program_set.cpp:66`.

Axis, impact, effort, verdict: cpu, low, M, closed.

Evidence:

```cpp
        dispatched(event);
    }
    render(done, out.size() - done);
}
```

Why it matters: audio thread, every buffer, every track while playing. `FluidSound::process` always calls `fluid_synth_process`; `DrivenSound::render` always runs the drive over its block, silent or not; `ProgramSet::render` renders every member, so a track with k sound changes runs k sounds at all times. Tracks that rest for long stretches pay this for the whole song.

Proposal: measure first: one second of an idle `FluidSound`, an idle `DrivenSound` and an idle built-in synthesizer in 512-frame blocks. Only if it shows, let a sound say it is idle and let `playTrack` skip the render of a piece. `FluidSound` must keep its 64-frame block phase, so the output does not depend on the calls.

How to measure it: new bench rows for the idle second of each sound; then the "1 s of the large song" player bench and the CLI SoundFont render of the large song before and after, with the WAV compared byte for byte.

Second reading: all four places are as described. `docs/performance.md` says of the paused case that a SoundFont's synthesizer "should save more per track; not measured", so the cost is known to exist and has no number. The 0.1 to 0.3 % per idle track is a guess. The skip for FluidSynth is the risky part: it adds a catch-up render before the next note on the audio thread and a way for the output to depend on the calls if it is wrong. Impact lowered from medium to low until the idle rows exist. The cheap half can stand alone: `ProgramSet` could render only members with a voice, and `DrivenSound` could skip the drive when its sound has no voice and its own tail has passed.

Closed on 2026-12-01 (ADR-0222, PR #390; `docs/performance.md`): 1 s of a sound with no voice sounding in 512-frame blocks measured `7.6 µs` (built-in synth), `135 µs` (SoundFont, `0.014 %` of a core), `4.1 µs` (SFZ sampler), and `0.78 ms` (distortion, `0.08 %` of a core; later `40 µs` on silence under ADR-0344). Not skipped because the gain is at most `0.08 %` of a core per resting track and skipping FluidSynth would require catch-up rendering to keep output chunk-independent; empty tracks also no longer create sounds until their first note (PR #444).

### AUDIO-3 · The song let go of is freed on the interface thread, and only when the transport ticks

Where: `src/app/src/audio_controller.cpp:405`, `src/audio/src/player.cpp:269` and `:430` to `:439`.

Axis, impact, effort, verdict: memory, low, S, done.

Evidence:

```cpp
    followDeviceRate();
    player_->tidy();
    const bool playing = player_->isPlaying();
```

Why it matters: `publish()` calls `tidy()` before it hands the new song over; the audio thread parks the old one in `retired_` at its next callback. The transport timer starts only in play and seek (`audio_controller.cpp:367`, `:388`) and stops when not playing. So after an edit or a sound change made while paused, one stale song stays until the next play, seek or edit: every track's frame events and block buffers and, when the sounds changed, the old sounds. The deletion itself runs on the interface thread.

Proposal: let the player hand the retired song out instead of deleting it, and let `AudioController` destroy it on the worker pool. After each publish, one single-shot tick (about 100 ms) takes it even when paused. The audio thread's side does not change.

How to measure it: app `--hold`: open the large song with MuseScore General, play once, pause, switch to the built-in sound, read the working set after 5 s, before and after. For the hitch, a timer around `tidy()` and `publish()` in the release app while the SoundFont is changed during playback.

Second reading: the code is as described and `docs/performance-study.md` lists it as audio/A8 (low, confirmed), not done. The memory is held, not leaked: it goes at the next play, seek or edit. For an ordinary edit the sounds are kept and shared, so the stale song is only events and buffers, a few megabytes (estimate). The 140 MiB case (old SoundFont sounds held after a switch while paused) was not verified: it holds only if nothing else keeps the font alive, and the app may keep it so the person can switch back. The 10 to 50 ms hitch is a guess with no number behind it. Impact lowered from medium to low. The single-shot tick alone fixes the memory part with a few lines; moving the deletion to a worker is worth it only if the timer shows a hitch.

Done on 2026-12-18: `AudioController` now starts a single-shot 100 ms `tidyTimer_` whenever a song or sound bank is published while paused (and cancels it when playback starts, keeping zero wake-ups while idle under `DESIGN-6`). Measured in the `release` preset on the 20-track 500-measure song (`docs/performance.md`): switching from `FluidR3Mono_GM.sf3` (`14.5 MB` SF3 across 20 FluidSynth instances) to the built-in synthesizer took `0.046 ms` in `Player::publish()` and `6.654 ms` median (`7.098 ms` max) in `Player::tidy()`, while built-in song replacement took `0.035 ms` / `0.605 ms` median (`0.671 ms` max). Because `tidy()` stays below `7.1 ms`, deletion stays on the interface thread. In `AudioController` while paused, the 100 ms `tidyTimer_` released `45.09 MiB` working set (`52.94 MiB` private commit) after switching off `FluidR3Mono_GM.sf3`, and `139.34 MiB` working set (`139.04 MiB` private commit) after switching off a `128 MiB` `SoundBank`.

### AUDIO-5 · The tuner opens its input device on a worker thread (`QtConcurrent::run`)

Where: `src/app/src/tuner_controller.cpp:227`, `src/audio/backend_juce/src/microphone_input.cpp:127`.

Axis, impact, effort, verdict: latency, low, S, done (`PS-04`, `0b205aba`, PR #701).

Evidence:

```cpp
    ghostnote::audio::MicrophoneSource* input =
        input_.get(); // outlives the job: see ~TunerController()
    job_ = QtConcurrent::run([input] {
        auto result = input->open();
        return result ? QString() : QString::fromStdString(result.error());
    });
```

Why it matters: interface thread, once each time the tuner is shown. `MicrophoneInput::open()` calls `initialiseWithDefaultDevices(2, 0)` and returns when the device is open. The output device was moved to a worker for this reason (ADR-0122); the input was not. Then, every 30 ms, `poll()` runs the detection on the interface thread: 12 to 32 ms per second of interface time from the recorded 0.39 to 1.07 ms per window, with single stalls of about 1 ms.

Status: Done via `PS-04` (commit `0b205aba`, PR #701). `TunerController` now opens `MicrophoneInput` asynchronously on a worker thread via `QtConcurrent::run` and properly handles cancellation/retries (`stop()`), while pitch detection stays on the timer as intended ("Leave detection where it is unless a profile shows dropped frames").

## Already solved

- Paused player with nothing ringing: `renderBlock` fills silence and runs no sound (`player.cpp:519`); recorded 412 µs to 44 µs per second for 20 tracks.
- The SoundFont is shared by all tracks' synthesizers (ADR-0146): recorded 560 to 379 MiB playing, 12.3 to 2.6 MiB per extra track; samples load only for the presets selected.
- A song is prepared on a worker and published by pointer exchange; the interface thread does not build events or read samples.
- Opening and listing output devices run on a worker (ADR-0122).
- `Player::render` and `renderBlock` use buffers made beforehand, atomics and pointer exchanges; no allocation or lock was found in them. FluidSynth runs with `threadsafe-api` 0, and the font's mutex is taken only where a sound selects or lets go of its presets.
- A program change on the audio thread is an index switch in `ProgramSet::changeProgram`, not a preset load.
- Distortion: a fixed 256-frame block inside the sound; recorded 0.12 % of a core per driven track.
- Offline render: tracks in parallel, mix in track order, so the result does not depend on the threads.
- Tuner input: the interface thread reads into a block sized once (8192) on a 30 ms timer that stops with the tuner.
- The transport timer (16 ms) stops when playback stops.
