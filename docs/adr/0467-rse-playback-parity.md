# 0467. How to judge playback against Guitar Pro 8 RSE

- Status: Proposed
- Date: 2026-12-20

## Context

[Milestone 14](../roadmap.md#milestone-14---preserve-the-sound-of-guitar-pro-8-rse-after-10)
uses Guitar Pro 8's Realistic Sound Engine (RSE) as a reference for the
character of the instruments and effects. A useful first question is whether a quiet
note played on the fifth fret of the second string sounds different from
the open first string at the same pitch. A General MIDI program and a MIDI
pitch alone cannot tell the player which recording to use.

Ghostnote already plays techniques through its sampler (ADR-0066, ADR-0068,
ADR-0070) and imports program changes, rigs and rig switches (ADR-0208,
ADR-0433, ADR-0435). Some effect settings are estimates. An imported amp
can have a cabinet with no impulse response. A good match on a single dry
note can still leave a large difference on the chorus of a song.

In one Guitar Pro 8 installation the standard library contained 350
`.gp7bank` archives. All listed `Samples.xml`. In the electric guitar
example the map associated pitches with strings, dynamics and pickups,
and the first recording had an Ogg Vorbis header. This is enough to plan
a first reader experiment. It does not establish how RSE chooses or blends
takes, or that other versions use the same layout.

## Decision

Judge the result at four points in the signal path. Each comparison uses
the same original score and a named version of Guitar Pro 8 and its standard
library. Keep a separate result for each instrument, technique and effect
tested. A good mix cannot excuse a missing stroke on an isolated track.

### 1. Keep the two sources of evidence separate

CI uses small, self-made scores, sample maps, waveforms and expected results.
It proves which notes play, how a voice responds and whether the comparison
detects a deliberate error. It runs on a machine without Guitar Pro.

The reference run uses a local installation. First document which uses the
applicable terms permit, separately for reading banks and comparing exports.
If bank access is unavailable, leave that reader disabled and exercise the
performance cases with an independently licensed library. Identify that
library in the report. Such a run cannot certify the bank reader. If the
reference cannot be measured, the case stays unverified. Keep vendor files,
extracted samples and reference audio out of the repository, CI, project
files and distributions.

#### Reference configuration and access review (RSE-01, 2026-12-20)

The first reference uses Guitar Pro 8.1.4-43 and Standard Soundbank
2.0.0-9 on Windows. The version numbers come from the installed product
records. The public [licence](https://www.guitar-pro.com/c/9-software-end-user-license-agreement)
describes personal and professional use in section 1.1 and restrictions on
components, data structures and settings in section 4. We found no grant
for loading the supplied banks in another synthesizer. Apply these rules
to this configuration and review other terms before adding another.

| Input | What Ghostnote does |
|---|---|
| Installed library | Report its presence. [ADR-0471](0471-local-sample-banks.md) covers explicit local selection when the user has rights to use the content. Discovery alone grants no permission. |
| Original score | Use the normal editor and documented export in a licensed installation. Choose the reference sound there. |
| WAV of an original performance | Compare locally when the tester has the rights to the recording. Keep only the measurements for publication. The export option does not establish a right to redistribute samples. |
| Test bank or audio | Generate it independently or use a compatible library with documented provenance. Check CI and package contents for vendor material. |

The [track sound controls](https://www.guitar-pro.com/docs/gp8/audio/soundsetup/sound-settings)
let the tester vary the bank, chain and sound changes independently. Use
[WAV exports](https://www.guitar-pro.com/docs/gp8/import-export/export/export-audio)
of individual tracks and the full mix. Retain the following locally for
each case so a second tester can reproduce it.

- Score revision, measure range, track, tempo, tuning, played timing and
  dynamics, bank and settings, active effects in order, automation and mix.
- Application and library versions, output rate, channels, render options,
  leading silence and tail. Turn off the count-in, click, backing recording
  and export normalisation. Keep the same gain across repeated takes.
- At least three reference passes. Start with timing variation disabled
  where possible. Measure deliberate variation separately over repeated
  phrases. Record the spread before setting a tolerance for that case.

### 2. Compare one change at a time

Run `python scripts/rse_scores.py build/rse` once from a checkout. It
creates six original CC0 scores and a versioned `cases.json` in a new
directory. Open each calibration score in both programs. Select the clean
electric sound in Guitar Pro, set the other tracks to the named instruments
and log the choices. The files specify notes and programs, leaving bank
selection and processing to the tester. Save the configured score separately
and use that same copy for both exports. Keep `reserved/` out of tuning.

| Calibration score | Required results |
|---|---|
| dry.gp | Six E4 strokes in consecutive one-second windows. Alternate open first string and fifth fret on the second at each of three dynamics. Check both pickups separately. |
| phrase.gp | Two muted attacks at different levels, a hammer-on, a bend against a steady note, a slide and a dead note. |
| processed.gp | Same notes and timing as the phrase. Take one bypassed pass, then one per block and one with a sound change at measure 2. |
| band.gp | The phrase with bass, kit and keys. Capture each track and both master states. |

The reserved phrase and band change the fret position, slide interval,
measure order and tempo. These six cases establish the first comparisons.
Extend the table as each remaining family enters RSE-18 through RSE-20.

For the dry case, render six seconds including the last rest. Use integer
PCM and the same rate as the three local reference WAV files. For example,
from the checkout with a 44.1 kHz reference and no export delay, run

    python scripts/ghostnote.py cli -- --json render-audio build/rse/calibration/dry.gp --out build/rse/dry.wav --format wav24 --sample-rate 44100 --no-master --no-recording
    python scripts/rse_compare.py build/rse/dry.wav take1.wav take2.wav take3.wav

The first command uses the default CLI sound unless given a SoundFont or
SFZ. The second reports differences from the median and the range across
takes for every stroke, with one-based track, measure and note numbers.
Onset and end use 3% of the stronger channel's peak in the one-second
window. Level uses both channels over that window. Pitch uses the first
clear autocorrelation peak between 180 and 550 Hz after the attack.
The exit code is 1 for differences outside the proposed limits, missing
or unmeasurable strokes and 2 for invalid input. A zero result covers
these four measurements only. This probe assumes aligned isolated notes,
so keep chords, different timings and processed tracks out of it.

| Stage | First comparison | What a failure isolates |
|---|---|---|
| Dry note | Play E4 open, then on the second string in standard tuning. Repeat softly and loudly, then change pickup. | String, layer, attack, pitch, level and decay |
| Phrase | Palm-mute two strokes, hammer on, bend against a ringing string and slide into a sustained note. | Timing, sample transitions, independent pitch curves and note endings |
| Processed track | Add one block, bypass it, then switch from clean to driven midway through the phrase. | Input gain, effect response, routing, switch time and tails |
| Band | Add bass, drums and keys. Compare tracks, then the mix before and after mastering. | Balance, stereo image, sends and master processing |

Use `ghostnote-cli --json sequence` with `--notes` and `--events` to check
the score as played before tuning a sound. Trace the resolved bank, take,
string or kit piece, articulation and fallback through the CLI. Keep this
trace off the audio thread. Compare `render-audio` output with the matching
reference at the same rate. Measure the full mix directly because a shared
compressor can react differently to isolated tracks.

### 3. Decide what passes before tuning

Freeze a coverage table and numeric limits in RSE-02 and RSE-03. Include
every family in the pinned standard library, the techniques and controls
they expose, and the planned combinations of effects. Mark a case as
required, or explain why it does not apply to that instrument. Keep fresh
scores for RSE-29. A failing example used for tuning joins the regression
set and needs a new, unseen example for the final run.

Keep the written notes, intended articulations, routing and scheduled
changes intact. Use the acoustic thresholds below to flag differences
for review. A measured difference can be accepted when the passage keeps
its character and a controlled comparison demonstrates a benefit such as
less aliasing under drive or smoother transitions between notes. Record
the reason, settings and evidence. Keep explicit user settings intact.
Validate the thresholds
against repeated references and deliberately altered examples before use.
Document any change with its reason and rerun affected cases.

| Measure | Proposed limit per case |
|---|---|
| Attacks, order, articulations and sound changes | No missing, extra or wrong events, no unintended fallback |
| Onset and note ending on isolated strokes | Within 5 ms and 20 ms respectively |
| Steady pitch and the target of a bend | Within 5 cents on voiced sections |
| Level of an isolated note and left/right balance | Within 1 dB over the same active window |
| Integrated loudness of a full mix | Within 1 LU |

Measure and report any fixed export delay with a separate calibration
pass. Apply one offset to the entire render. Keep relative track timing
and raw levels intact. Compare the pitch path, attack and release envelopes,
energy by frequency band and effect tails in matching time windows. Set
limits for those curves per technique from the repeatability study. For
varying takes, compare the distribution of timing, levels and timbres.
Test the method with a swapped pickup, a bent neighbour and a cut tail.

Run blind, randomised paired comparisons on the reserved phrases and
mixes. Match loudness for listening only. Rate fidelity to the reference
and preference separately. Include the previous Ghostnote render and a
deliberately altered control. Record the measure and quality affected, such
as a brighter pick attack or a more natural delay tail. Listeners may
distinguish the two engines and still judge the performance faithful.
An inconclusive run needs more evidence.

### 4. Make the same choice at playback and export

The song keeps a portable sound identity. Library roots and the discovery
cache belong to local settings. Resolve an explicit track choice first,
then its imported sound, then the existing SFZ, SoundFont and built-in
fallbacks. Show the requested and actual sources and the reason for any
substitution. A missing library must never overwrite the requested sound.
Use the same resolution for preview, playback and export.

Bound scans to known installation locations and selected local folders.
Skip unchanged files and never follow a path supplied by a score to find
a bank. Parse maps within entry, byte and depth limits. Prepare only the
needed sounds on workers, share decoded samples within a memory budget
and release unused data off the audio thread (ADR-0112, ADR-0120). Measure
against a baseline before enabling discovery. With the feature off there
must be no scan. Under load require no missed block deadlines, no unbounded
growth and no bank I/O, allocation or locks in the callback.

## Consequences

Close the milestone when the required cases preserve the performance,
acoustic differences are resolved or justified, listening confirms fidelity
and the real-time checks hold. Each result
names its reference version, coverage, measured differences, listening
verdict and any substitutions. Publish the figures and the procedure
without local paths or audio. A new bank version needs another run.
A passing CI build alone leaves the RSE comparison open.

The reader, storage format and any changes to the sampler or effects get
their own decisions when the corresponding tests establish what is needed.
