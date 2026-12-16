# 0199. A MIDI pedal plays, pauses and turns pages

- Status: Accepted
- Date: 2026-11-29

## Context

A player with a guitar in their hands has no hand free for the keyboard.
Players ask Guitar Pro for control by a MIDI pedal, by name: play and pause,
and turn the page. Foot controllers and page turners send MIDI over USB or
Bluetooth: most a controller change (the sustain pedal's 64, or one of their
own), some a note or a program change; a pedal held down may repeat its value,
and an expression pedal sends every value on its way down.

Other page turners type keys instead, mostly Page Down and Page Up; those
need no MIDI, only keys that turn the score's pages.

## Decision

- `audio::PedalMap` maps each action (play or pause, next page, previous
  page) to one `PedalTrigger`: a controller on a channel (pressed as it goes
  to 64 or above, again only after it has gone below), a note starting, or a
  program change. A trigger asks for one action at a time. The map is learned
  from the pedal, not guessed: `pressOf()` says what a message presses, so
  pressing the pedal once binds it.
- `audio::MidiInputPort` (ghostnote_audio_juce, JUCE behind a pimpl as for the
  microphone, ADR-0002) listens to one MIDI input; its callback, on the
  system's MIDI thread, queues short channel messages in a lock-free ring that
  the interface thread reads. System messages (clock, sysex) are left out.
- `ghostnote-cli midi-inputs` lists the inputs; `ghostnote-cli pedal --map
  ACTION=TRIGGER ... --messages ...` reports what each message presses and
  asks for, and `--listen SECONDS [--input ID]` does it for an input's
  messages, so a pedal can be tried without the window.

## Consequences

- The tests drive the map with messages; no test needs a MIDI device, and CI
  has none. Listening is checked only for an input that is not there.
- In the window, Sound ▸ MIDI pedal… chooses the input and learns each
  action from one press (`PedalController`, read every 15 ms while an input
  is open, none until one is chosen); the input and the triggers are kept
  with the window's settings. A page turn shows the top of the next or the
  previous page, as a scroll by hand that following playback waits for, and
  Page Down and Page Up do the same for the pedals that type keys.
- Values as well as presses (ADR-0441, slice 11): a controller below 120, a
  pitch bend or a channel pressure can move a rig's macro instead
  (`PedalSource`, `PedalMacro`, `PedalMap::bindMacro()`). It is learned from
  one movement, has a range in whole percent at the pedal's heel and toe
  (inverted when the toe is lower) and moves the macro with every message.
  One source does one thing: a controller that moves a macro does not press an
  action, and learning either takes it from the other. A pair of controllers
  making one 14-bit value is not read (a foot controller sends 7 bits; the
  pitch bend's 14 are in one message). In the window the macro is held through
  the document's preview of a rig's knob, never written, until the caret goes
  to another rig or track, another song opens, an audition starts, the input
  or the assignment goes, or a hand turns the macro; the macros' assignments
  are kept with the presses, in the settings of the player's machine.
- Only channel messages are read, three bytes at most: a pedal that sends
  sysex or MIDI 2.0 messages is not understood.
