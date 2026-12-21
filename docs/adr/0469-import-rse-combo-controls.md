# 0469. Import the controls of a clean electric guitar chain

- Status: Proposed
- Date: 2026-12-20

## Context

The general mapping in ADR-0433 treats an amp's first value as its gain.
On the eight-control Top 30 the first value is bass. Changing that knob
used to change how hard Ghostnote drove the guitar. The built-in tremolo
and reverb disappeared. A drive pedal kept its drive but lost tone and
output level. An optical tremolo always came back at its defaults.

## Decision

Use the following layouts only for the named models with exactly these
numbers of values. Preserve the existing fallback for unfamiliar layouts.
Keep the chain in its original slot, including when a sound switch selects
it. A bypassed unit contributes no blocks.

| GPIF effect | Controls in file order | Ghostnote blocks |
| --- | --- | --- |
| A01_ComboTop30 | Bass, treble, tone cut, master, reverb time and level, tremolo speed and depth | Crunch amp at its native drive, cabinet, optional tremolo, optional plate |
| E03_OverdriveScreamer | Drive, tone, level | Overdrive |
| E23_TremoloOpto | Speed, intensity | Tremolo |

Check control order with an original score in Guitar Pro 8.1.4-43. For
each of three copies, use one bit of the zero-based control index as the
value of every Top 30 knob. Observe which knobs move between their limits
in the editor. For three and two controls use distinct minimum, middle
and maximum values as applicable. Keep the scores and WAV exports local.

Use the existing processors and their smoothing, oversampling and routing.
Map bass and treble independently. Reduce presence from 60% to 0% as tone
cut rises. Centre output controls at unity with 12 dB on either side.
Map rate to 1–12 Hz, depth to 0–100%, reverb time to 0.25–3.75 seconds
and mix to 0–50%. Omit integrated effects with zero amount. These ranges,
voicing, choice of plate and order inside the combo are estimates.
The displayed control positions alone cannot establish the transfer
functions or an impulse response.

## Consequences

The extra blocks are editable and count towards the same rig limit. An
empty cabinet still passes audio through. A saved native song keeps its
own settings. Only a fresh GP import uses these mappings.

Compare the same six isolated strokes bypassed, through the pedal alone,
through the amp, and with its tone cut moved. Compare the change relative
to bypass on each engine to separate instrument level from effect level.
Check different input dynamics and tail energy. Preserve the reference
character while retaining improvements such as reduced aliasing. Record
residual differences and listen on other material before judging fidelity.

Run `python scripts/rse_effects.py gp-off.wav gp-on.wav gn-off.wav gn-on.wav`
on six one-second windows each containing a half-second E4 followed by a
rest. Use the same sample rate and integer PCM with no normalisation.
For the off measurement remove the effect chain. In a six-note test,
adding an empty ByPass element to the Top 30 in GPIF gave the same WAV
as leaving it active in Guitar Pro 8.1.4-43. An empty chain gave a
different WAV. Keep the existing import convention for older files.
The report subtracts each engine's bypass measurement before comparing
the results. Gain measures the first half, brightness measures the energy
of adjacent sample differences relative to signal energy, and tail compares
the second half to the first. Ratios have a floor of −100 dB. A tail can
spill into the next window, so check long delays separately. These three
diagnostics cannot establish perceptual similarity by themselves.
