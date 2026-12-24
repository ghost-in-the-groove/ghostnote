# 0490. Settings that show what they do

- Status: Accepted
- Date: 2026-12-23

## Context

Settings was a list of names with a value beside each, and a line of help for
the one pointed at. What a continuous view, a paper or a vibrato of the other
kind looks like could only be learnt by choosing it, closing the window and
looking. Its search needed the option's own words, spelled right. Options that
belong to a panel (the mixer's look, the timeline's, the tuner's A4) could only
be found by opening that panel. The dialog was one file of 3,100 lines with a
hand-written row for each option, so an option meant five or six edits in it.

## Decision

**One catalogue, one table of values, one drawing each.** An option is:

- an entry of `PreferencesCatalog.qml`: its words, its kind of control, its
  choices and what each does, the words it is found by, and what it applies to;
- a row of `PreferenceValues.qml`: how it is read, written and put back, and why
  it cannot be changed now;
- a drawing of `PreferencePreview.qml`, made with the value on show.

`PreferencesDialog.qml` holds no option by name but for the actions. It makes
the rows of the category shown, or of those the search found, and nothing else.

**The option pointed at is on the stage**, drawn and explained at the right; a
choice pointed at is drawn as it would be, without being chosen. Nothing outside
the window changes until a choice is made. Pointing waits 55 ms, or 220 ms while
the pointer goes towards the stage, so that the rows it crosses do not count. The
keyboard shows the same: the option it is on.

**What can be real is real.** A score is laid out by `ghostnote_notation`
through `ScoreSample`: laid out once, kept while something shows it and painted
again only for a colour. A level or a pan is the mixer's own control. The rest
are sketches in the colours of the theme they show, which `Themes::look()` gives
without choosing it.

**The search works on the catalogue** (`PreferencesSearch.js`): each word by its
best match in the title, the choices, the keys, the synonyms in both languages,
the section and the explanation. It forgives accents and one or two letters, puts
a value named ("sepia") on the stage at once and offers it, and says where what is
not in Settings is.

**The options of the panels are here too**, the same values as in their panels.
New ones: the language and what the program starts with, reduced motion, hearing a
note as it is written, the volume of the click, a count-in of two measures and
the size of the sound's buffer (`OutputDeviceChoice::bufferFrames`). Those the
window keeps are rows of the table of ADR-0462.

**Two lists go with it**: "Changed", the options that are not as they were at
first, and "Reset everything", which asks first.

## Consequences

- An option without a row, words or a drawing fails
  `tests/app/test_preferences_dialog.cpp`, which walks the catalogue and draws
  every value of every option.
- A drawing is made as it is shown and dropped with the next one, so the window
  costs a drawing at a time. The rows of a category are made at once: some 25.
- The language is read before the window exists, from the settings
  (`readEarlyArguments`), so another one waits for the next start.
- In Windows' shared mode a sound device has one size of buffer: a smaller one
  opens the device in its low-latency mode, and what the device gives in the end
  is told beside the option.
