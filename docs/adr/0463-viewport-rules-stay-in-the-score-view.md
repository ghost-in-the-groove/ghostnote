# 0463. The viewport rules stay in the score view and are tested through it

- Status: Accepted
- Date: 2026-12-20

## Context

`ScoreView.qml` decides two things about the playback cursor and the caret:

- **Parking** (ADR-0173): while playback is stopped, a click, a key or an
  edit puts playback at the caret's beat and hides the cursor. `touched`,
  `parkAt`, `parkAtCaret`, `onScoreEdited` and the flags `cursorParked`,
  `parking` and `parkPending` carry it.
- **Following** (ADR-0170): the view scrolls so that the cursor's system stays
  in view, holds off for `followPause` after a scroll by hand, and goes to
  the cursor when playback starts or following is turned on.

Two reviews of the architecture have proposed moving these rules into a module
of their own (a C++ or script viewport object that the view consults), so that
they could be tested without the view. The smoke test checked them until now,
with about two dozen steps and a wait of one and a half seconds for the pause.

## Decision

The rules stay in `ScoreView.qml`. They are tested through `ScoreView` in
`tests/app/test_score_view_viewport.cpp`, which loads the view alone (as
`test_score_page.cpp` does) with a `ScoreDocument` and a `CaretEditor` in a
window that is never shown, answers its `seekRequested` as the audio controller
does, and drives it with `cursorSeconds`, `playing`, `followCursor`, the
document's caret and edits (ADR-0181). The smoke test keeps only what needs
the real window: the click, the arrow key, the transport, and the wheel
(a scroll by hand and Ctrl + wheel).

A separate viewport module is **not** built, for three reasons:

1. The view can already be loaded alone. A seam would add nothing a test
   cannot already reach.
2. The recent viewport fixes all live in the QML lifecycle: the Flickable
   clamping its offset before `caretHeld`, waiting for a band to paint, a
   viewport with no height while a panel docks. A module would leave every one
   of them outside it, and they are where the faults are.
3. A module would have one adapter, the view, so its seam would be
   hypothetical; and `follow()` runs at every frame while playing, where a
   call across the QML boundary adds a `QVariant` round trip per frame.

## Consequences

- A change to parking or following adds a case to
  `test_score_view_viewport.cpp`, not a step to the smoke test.
- The pause after a scroll by hand is not waited for: a test sets
  `scrolledByHandAt` back. `followPause` stays a constant of the view.
- A review that meets the size of `ScoreView.qml` again should split it by
  QML component (as the bands, the loop and the caret already are), not by
  moving its rules out of the lifecycle that runs them.
