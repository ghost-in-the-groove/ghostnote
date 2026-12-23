# 0482. One rule for who has the keyboard

- Status: Accepted
- Date: 2026-12-23

## Context

The keyboard writes notes here, so a key that reaches the wrong place edits the
song unseen. Each card, dialog, menu and window gave the keyboard back in its own
way, and faults came from what one of them did not know:

- A popup that fades is still closing when the next thing is pressed. Qt gives
  the keyboard away again when the fade ends, and eleven cards of the score gave
  it to the score then. With the measure card open, pressing the Artist field and
  typing 7 wrote a fret.
- An item hidden with the keyboard keeps it. The main window looked for that and
  a panel's own window did not: typing went into a field folded out of sight.

## Decision

Each window has one `WindowKeyboard` (`src/window_keyboard.hpp`). It gives the
keyboard, in order, to:

1. the modal popup opened last, or a popup over it;
2. the item that has it, when it is shown, enabled and in the window. A popup
   that ends its fade takes it from nothing that got it meanwhile. A control that
   goes with it in an open popup, modal or not (a button that hides once
   pressed), passes it on to the one before it there, or else the one after, or
   else the popup itself;
3. the last item outside the popups that had it and still can;
4. the `keyboardRest` of the panel that had it: an item the panel's root names,
   so that a view that changes or a card that goes leaves the panel's keys at
   hand instead of sending what is typed to the score;
5. the window's home: the score in the main window, the panel's place in a
   window of its own.

It looks once after the keyboard, a popup or that item's visibility changes, and
nothing runs per frame.

**Who may ask for the keyboard** (`forceActiveFocus`): what a person goes to. A
control pressed; the field a popup opens on; the item a key moves to, as the
score is that of Escape in the chat's message; the score, before a card about its
caret opens.

**Who may not**: what goes away. A popup says nothing about the keyboard in
`onClosed`, and no window or popup looks for a lost one. A popup opened in the
main window by a command run from a panel's own window brings the keyboard there
by itself.

Two things stay as they were. A `Picker` borrows the keyboard for its list and
gives it back before it acts on the choice, as the choice may open a dialog; the
list is no popup with the keyboard, its combo box reads the keys. The chat's list
of models goes on to the message field, which is a step forward, not a return.

## Consequences

- A new popup needs no line about the keyboard, and a new window needs one
  `WindowKeyboard`.
- Pressing something outside a card gives it the keyboard for good.
- The rule relies on two things Qt does: a popup's item is in the window's
  overlay while it shows, and it leaves the overlay just before Qt moves the
  keyboard. `tests/app/test_keyboard_focus.cpp` runs every kind of popup by every
  way of closing and would show a change.
