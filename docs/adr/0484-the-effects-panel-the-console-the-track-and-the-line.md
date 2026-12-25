# 0484. The effects panel: the console, the track and the line

- Status: Accepted
- Date: 2026-12-23
- Changes ADR-0413 (the strip of cards) and the console of Milestone 8

## Context

The Effects tab (ADR-0413) had a console whose channels held everything, and a
strip with a card per effect. Used at real heights, both ran out of room:

- Folding the panel cut the bottom off instead of showing the same with less.
  Under 260 px the faders went first, and under 120 px the panel could not go.
- A chain of eight effects, or a song of twenty tracks, scrolled everything:
  the returns and the master left the window with the tracks.
- An effect was turned in a full view under the strip, which hid the chain.
- The inspector was a list of thirty knobs of the same weight. Opening it made
  the columns of the console another width, so every fader moved.

## Decision

**Three ways to look, one panel.** `Console` shows every channel. `Track` shows
one: the mixer of all of them at the left, the chain in the middle, the output at
the right. Low, either becomes a line. The buses and the master are in all of
them, and never scroll away with the tracks.

**The height decides how much of each thing shows, not which things.** The least
is 48 px, a line: the channel, its fader, its effects as chips, its sends. A drag
that ends between the line and the next layout goes to the line. Each part has a
smaller form it takes: a fader lies down, an insert is its icon, a send is its
letter, an effect is a spine with its name along it.

**The layout is a function apart from the window.** `console_layout` and
`track_layout` take the room and the lengths of the chains and give every measure.
They know no Qt Quick, so the tests go over heights, widths, tracks and effects
and check that nothing passes its room. QML only places. `ConsolePlan` tells of a
change when a measure came out different.

**A column has one width, with the inspector and without it.** What the inspector
takes is room the tracks scroll in. With room to spare, the returns and the
master stand at the right edge.

**An effect is always chosen in the Track view.** Its tile takes the room there
is: its drawing, then as many of its controls as fit, as bars with the name and
the value in them, in the order they are turned most. The number of those that did
not fit opens the full view over the panel, in a sheet. The other tiles keep their
drawing and their main control, and with no room for that become spines.

**The channels beside the chain are a list to find one and set its volume.** A row
has the instrument, the name, the fader with its level in it, the mute and the
solo. What only the chosen channel needs, its sends and its pan, is in the output,
which is that channel's column of the console. Two lines part the tracks from the
buses and the buses from the master, which is no bus.

**An empty chain offers what was made for its instrument.** The place of the first
effect, and beside it the chains whose tag is the channel's family (guitar, bass,
drums, voice, master), the player's first. With none, the six effects most used on
that family, a click each. `EffectChainEditor::startingPoints()` decides both.

**Every effect has a drawing.** Those without a graph of their own (drives,
modulations, wah, gate, volume) get one from `effect_shape`: what a drive does to
a wave, how a modulation swings. A handle on it turns the two values it draws.
Points and drags are worked out there as shares of the display, and the item
writes its geometry again only when a value, a size or a colour changed.

**The inspector is pages, not a list.** `effect_pages` gives each kind its pages,
two rows at most, with what is turned most on the first one. A page never scrolls
and never changes the height of the panel. The same table says which value is the
main one of each kind, for the tiles, the chips and the inserts.

**An effect is added by what it does.** The menu groups the kinds, says each in a
line and finds one by other words than its name ("echo", "warm").

**Hearing without effects is a way to listen, not an edit.** `songWithoutEffects`
makes the song playback gets while it is on. The song is not touched, nothing is
undone, and it ends when the panel is out of sight. Holding an effect's power
button is the same for that effect alone (`songWithEffectFlipped`): it plays the
other way until the button is let go. A click is the edit.

**Only the columns in sight are made.** The width of the console's list comes from
the plan, not from what the list has made so far. With that, opening the console on
24 tracks takes about a fifth more processor time than before this change; without
it, it took twice as much.

**Quick controls.** A double click on a channel opens its inspector and on an
effect opens the effect. A double click on a control goes back to its default. The
keys are in the README of the app.

## Consequences

- `EffectChain.qml` is gone. `EffectCard.qml` stays for the rig (ADR-0441). Later removed: the rig's views stopped using it too.
- `EffectView` is the full view as before, now in the sheet.
- The lower panel may be as low as 48 px, but only for this tab docked at the
  bottom. The lanes keep 120 px.
- A new kind of effect needs a row in the table of what is offered and one in
  `effect_pages`; the tests fail without them.
- Loudness and true peak show under the master's output, from 364 px. A track's
  level is in its own bar, in the mixer and in the output, and in the console.
