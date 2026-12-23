# 0235. Every control named and reached by the Tab key

- Status: Accepted
- Date: 2026-12-02

## Context

Milestone 7 asks before 1.0 that every control be named and reached from the
keyboard, checked with a screen reader on each platform. The reader is
checked by hand. What a test can hold is the ground a reader stands on: that
each control says what it is and that the keyboard gets to it.

Nothing held it. A reviewer looked, and each new panel was a chance to forget.
When the smoke test first walked the window, 56 kinds of control in 19 QML
files failed it:

- the tools of the score: the entry tools, the effect tiles, the tool row's
  icon buttons, kept from the keyboard on purpose (`takesFocus: false`,
  `Qt.NoFocus`) so that a click left it with the score;
- items made clickable by hand: the view switch, the song string, the track
  rows, the welcome pane's recent songs, the status bar's notices (a label
  with a `MouseArea`);
- steppers, pickers and fields named only by the label beside them, which a
  reader does not join to them;
- the menu bar, which Tab skipped.

The smoke test cannot ask the platform. The offscreen platform it runs on has
no accessibility, and Qt gives its controls their roles and implied names only
once a reader is active. So the test reads what the QML declares.

## Decision

- **What a control is.** Walking the items the window shows
  (`AccessibleControls`, `src/app/src/accessible_controls.cpp`), a control is
  any of these:
  - a Qt Quick Controls button: `AbstractButton`, so also tool buttons, menu
    items, menu bar items and delegates;
  - a value control: a text field or text input, a slider, a dial, a spin
    box, a combo box, a tumbler;
  - an item that an enabled `TapHandler` or `DragHandler` makes clickable;
  - the item that a `MouseArea` taking a button lies in, or the area itself
    when it has a role of its own;
  - any item the Tab key reaches (`activeFocusOnTab`).

  A hidden item is skipped, and so is all it holds. What a value control holds
  is part of it and is not walked.
- **What a control must have.**
  - A name: `Accessible.name`, or a button's text. Names are written in
    `qsTr()`, like any text a person reads.
  - A role: Qt's own controls have one; anything else declares
    `Accessible.role`.
  - The Tab key: `activeFocusOnTab`, or a `focusPolicy` with `Qt.TabFocus`.
    Space or Enter does what a click does. (Amended 2026-12-23: Qt clicks a
    button with Space alone, and the window's own Space, which plays, went
    before it. The window's `WindowKeyboard` (ADR-0482) sees to both keys for
    every button that has the keyboard: Enter clicks it once, whatever the
    dialog around it does with Enter, and Space goes before the shortcut only
    while the button shows the keyboard's ring. It also takes Tab and Shift+Tab
    out of a field of several lines, where Qt writes a tab.)
- **The one way out.** `Accessible.ignored: true` says that an item is no
  control: it only helps the pointer, and the keyboard does its work
  elsewhere. Examples:
  - a double click on a track's name, which F2 on the track's row does;
  - a row of the command palette, which the field's arrows and Enter drive;
  - the score's paper, whose keys go through the caret;
  - the toast's area, which goes by itself.

  A comment beside it says where the keyboard does that work. What an ignored
  item holds is still walked. The test keeps no list of names to skip.
- **When.** `app.smoke` and all its variants walk the window as each step
  starts and once more at the end. Each control that lacks something fails the
  test with one line, written once while the control lives. The line gives the
  control's type, id and words, the nearest item above it with an id, and its
  file, then what it lacks. The log also counts the controls, the items, the
  walks and their time. A view can abandon a delegate before removing its
  items. A control whose QML context has been invalidated is skipped because
  its bindings will never finish.
- **The tab order.** Plain `app.smoke` shows both sides of the score and takes
  the keyboard from the score round the main window with Tab, typed as the
  system types it, and back to the score. Then it does the same with
  Shift+Tab. It checks that:
  - every control the window shows outside a popup is reached exactly once;
  - Shift+Tab takes the same way back;
  - the parts come in the order a person reads them. That order is the
    command bar, the song string, the tool row, the song tabs, the note
    effects, the score, the song panel or the tuner, the status bar, and then
    the score again;
  - in a bar, each stop lies right of the one before;
  - in a panel, no stop lies wholly above the one before.

  A control that passes the keyboard to what it holds (a spin box to its
  number) is one stop.
- **How the order is set.** Tab follows the order the items are declared in,
  so the declarations follow the reading order. When that puts an item before
  one it must be drawn over, the item gets a `z`: the song string over the
  tool row, the note effects over the score. No `KeyNavigation` chains.
- **The tools of the score.** The Tab key reaches a tool of the score
  (`Qt.TabFocus`), but a click leaves the keyboard with the score.
  `IconButton.takesFocus` is gone. A `Picker` of the score keeps
  `takesFocus: false`, which now means Tab but no click.
- **Cost.** The app does nothing extra at run time: only `--smoke-test`
  walks. The walk works out each type once and caches it, and a small cache
  holds the types met last, so it reads no property by its name.
  - Debug build: about 2 ms per walk over about 800 items, so 160 ms of a
    15-second `app.smoke` with 77 walks.
  - The tab-order step takes about 230 key presses.

## Consequences

- A new panel fails `app.smoke` until every control in it is named, has a role
  and is reached by Tab, from its first pull request. Only a panel some step
  shows is held. A popup is held while a step shows it, and a popup that no
  step opens is not held at all.
- The tab order is held in the main window only. A popup or a dialog keeps Tab
  inside itself.
- On macOS, Tab reaches only text fields until the person turns on keyboard
  navigation in the system settings, and Qt follows the system. There the
  tab-order step is skipped and the log says so; the walk still holds every
  control to the Tab key. The test packages for macOS show this skip, and the
  offscreen tests check the order on every platform.
- The smoke test cannot hear what a reader says, so these are still checked by
  hand on each platform (the next item on the roadmap):
  - a control's value (the song string's place in the song);
  - what changes without a click: the toast, the caret's place in the score,
    the command palette's chosen row;
  - the order a reader walks.

  The themes' contrast is also still to be measured.
- Offscreen, the smoke test has only the music font, which sets text taller
  than a person sees it. A panel's rows then lie lower than they should, so
  inside a panel the test does not hold left to right.
