# Tutorial study: lessons in the app

Date: 2026-12-10. The owner asked for an interactive tutorial, planned for after
1.0: a player learns how to do something step by step, shown in popups the way
games teach, simply and well explained; arranged in levels, from the
fundamentals to the advanced, well structured; and opened from the welcome
pane and from the menu bar. This study looks at what the research and other
programs show, at what Ghostnote already has to build it on, and sets the
design, the levels, how it is verified without a screen and the pull requests.
The same day the owner proposed a simple and an advanced view of the window;
that has its own study (`docs/simple-view-study.md`), and the first levels are
taught in the simple view.

## 1. Method and limits

Web only: Nielsen Norman Group's studies of tutorials and instructional
overlays; game developers' talks and articles on tutorials (George Fan on
Plants vs. Zombies, Asher Vollmer on Threes, "Prime, Teach, Observe", Josh
Bycer on teaching systems in order); the manuals of JetBrains' Features
Trainer, Ableton Live's Learn View, MuseScore's tours and Yousician's guitar
path; and guidance on accessible product tours. The game talks are behind GDC
Vault: their points come from summaries in Game Developer and are marked so
below. Nothing was tried by hand and no lesson was shown to a player.

## 2. Conclusion

1. **Learn by doing, in the real window, on a practice song.** Each popup asks
   for one thing; the app sees when it is done and moves on. A card with only
   "Got it" is the exception. Reading a deck of cards before using an app did
   not raise task success in NN/g's study (91 % with it, 94 % without), and
   overlays showed no gain either; JetBrains' trainer runs its lessons in the
   real editor and advances when the player does the action.
2. **Pulled, never pushed.** The tutorial opens from the welcome pane, from
   Help ▸ Tutorial and from the command palette. Nothing pops up by itself:
   players offered a tutorial they did not ask for mostly skip it (Fan, from a
   summary), and interface principle 1 keeps the music uncovered unless the
   player asked.
3. **Levels from the fundamentals to the advanced**, each a handful of short
   lessons (two to five minutes, three to seven goals), every lesson open,
   the recommended next one marked. Yousician opened all its missions in 2021
   after years of unlocking them in order; a player coming from another editor
   skips what they know.
4. **One thing at a time, then watched without help.** Ideas come in the order
   they are needed; each level ends with a challenge, a small task with a goal
   and no step-by-step cards ("Prime, Teach, Observe", from its abstract).
5. **Never stuck.** Every goal has a hint and a "Show me" that does it, after
   which the lesson goes on; Skip is always there.
6. **A game's feel without a game's pressure**: a spotlight on what to touch, a
   card with the keys drawn as keys, a row of dots for the goals, a check that
   pops, a map of levels with badges, the Ghostnote ghost as the guide. No
   timers, scores, lives or streaks: the player has an instrument on the lap,
   and a tutorial that grades adults talks down to them (Vollmer, from a
   summary).
7. **Lessons are data, checked without a screen.** `ghostnote-cli lessons
   --check` runs every lesson from its practice song: each goal not reached
   before its "Show me" and reached after it, and every command, step and key
   it names known. An app test finds every control a lesson points at. A
   lesson cannot go stale silently when the window changes.
8. **Accessible, and free while closed.** The card never takes the keys from
   the score; its text is announced and its buttons have commands. Nothing is
   loaded until a lesson opens.

## 3. What others do

- **NN/g.** In a study of 70 people on four mobile apps, those who read the
  tutorial did no better than those who skipped it, and found the tasks
  harder. Instructional overlays gave the same result. Help belongs where a
  player's own action shows the need; walkthroughs earn their place only for
  a way of working the player has never met.
  https://www.nngroup.com/articles/mobile-tutorials/,
  https://www.nngroup.com/articles/onboarding-tutorials/
- **Games** (from summaries). Fan: teach inside play, spread instructions out
  to the moment they matter, and expect an offered skip to be taken. "Prime,
  Teach, Observe": prepare the player for a mechanic, teach it, then watch them
  use it alone. Vollmer: empower the player without patronising. Bycer: teach
  systems in order of importance and open more as the player goes.
  https://gamedeveloper.com/design/gdc-2012-10-tutorial-tips-from-i-plants-vs-zombies-i-creator-george-fan,
  https://gdcvault.com/play/1020131/Prime-Teach-Observe-Tutorializing-Innovative,
  https://gamedeveloper.com/design/video-i-threes-i-creator-shares-tips-on-making-great-game-tutorials,
  https://www.gamedeveloper.com/design/tutorial-design-for-multi-system-games
- **JetBrains' Features Trainer.** A course of tutorials, each of lessons, each
  of tasks done in the real editor; most tasks advance when the right action is
  used, some when the right code is typed; a lesson is done when all its tasks
  are. Lessons are scripts kept apart from the code.
  https://www.jetbrains.com/help/idea/feature-trainer.html,
  https://blog.jetbrains.com/idea/2016/12/ide-features-trainer/
- **Ableton Live 12's Learn View.** Shown at the first start, closed with a
  cross, reopened from the Help menu or a key; modules of lessons, filtered by
  topic and marked as completed; each lesson a video and a short text. It does
  not watch the set.
  https://www.ableton.com/en/live-manual/12/first-steps/
- **MuseScore's tours** (2018). Popups with a highlight, shown the first time a
  feature is used, written as XML files; turned off in the first-start wizard,
  shown again or reset from Help ▸ Tours. Few tours were written.
  https://musescore.org/en/node/278495, https://musescore.org/en/node/274365
- **Yousician's guitar path.** Ten playing levels split into themes, and
  missions of about ten minutes made of tasks (videos, exercises, songs); all
  missions open since 2021.
  https://support.yousician.com/hc/en-us/articles/206930639-How-the-guitar-learning-path-works,
  https://yousician.com/blog/new-guitar-syllabus-2021
- **Accessible tours.** A reader cannot see a spotlight, so the text names the
  target in words; the card is announced when it appears (a Drupal tour that
  moved no focus was never read out); a dimmed layer must not trap the
  keyboard; Escape closes; focus returns where it was; checked at 200 % and
  with reduced motion.
  https://ezud.com/accessible-onboarding-tutorials/,
  https://www.drupal.org/node/2961001

What Ghostnote does not take: MuseScore's tours that open on first use
(pushed), Ableton's videos (heavy, unchecked, and to be remade for every change
and language), Yousician's scoring.

## 4. What Ghostnote already has

- **Commands with ids** that stay across starts and languages, carried by the
  menus' items, and keys the player chooses, read from `KeyMap` (ADR-0202). The
  keyboard guide's table ties text to keys the same way (ADR-0205).
- **Every edit is a step** declared once (ADR-0218), and `ghostnote-cli
  app-commands` names the step that does each command of the app. A lesson's
  "Show me" and its check speak that language.
- **`ghostnote-cli read`** gives measures as steps: a song goal is "these
  measures read as these steps".
- **The document's signals** (`scoreEdited`, `caretChanged`, `inputChanged`,
  `historyChanged`, `editFailed`) say when to check a goal; the undo history
  gives a checkpoint to go back to.
- **Every control named** and found by a walker (ADR-0235,
  `AccessibleControls`): a lesson points at a control by its command id or its
  object name, and the smoke test walks the card too.
- **Song tabs**: a practice song opens beside the player's own.
- **State kept from run to run** (ADR-0137): progress is kept the same way.
- **Missing**: one signal saying "command X ran" whichever way it ran (menu,
  keys, palette, a button of the tool row). The keys and the palette seem to go
  through the menus' items; the first app pull request checks every route and
  adds the signal where they meet.

## 5. Design

### 5.1 Where it opens

- **The welcome pane**: "Learn Ghostnote" in the column of what to do, with
  the progress (the level, the lessons done) and "Continue: …" when a lesson
  was left halfway.
- **Help ▸ Tutorial…** (`help.tutorial`) opens the map of levels; **Help ▸
  Continue lesson** (`help.continueLesson`) while one is halfway. Both are in
  the command palette with their keys, as every command is.
- **Doors from where a player is stuck** (§8, PR 12): a panel's door, a line
  of the keyboard guide, a result in the palette opens the lesson that teaches
  it, as NN/g's contextual help asks.
- Nothing opens by itself. A version that adds lessons may mark them "new" on
  the welcome pane, no more.

### 5.2 The map of levels

The levels top to bottom as a path: each a band with its name and its badge,
its lessons as nodes (done, started, next, open) and its challenge at the
end. Every lesson can be opened; "next" is the first not done in order. Reset
progress at the bottom. Drawn from `Theme.qml` and `Icons.qml`, no images.

### 5.3 A lesson

- **Its practice song** opens in a new tab named for the lesson, made from the
  lesson's starting song: the options of `ghostnote-cli new` and a few steps,
  so it is text and tested. It closes without asking to save and writes no
  recovery copy; at the end, Keep this song saves a copy. The lesson may set
  the view (simple or advanced) and open the panels it needs, and puts them
  back when it ends.
- **The card**, one goal at a time: the ghost; a title of a few words, an
  imperative ("Write a 3 on the second string"); one or two sentences on why
  and how; the keys drawn as key caps, the player's own; a row of dots (goal 3
  of 6); Hint, Show me (once the hint was seen), Skip and a cross.
- **The spotlight** dims the window around the target, made of four rectangles
  (no shader, no layer) and a ring; the dim takes no clicks, so the rest of
  the window still works. The card sits beside the target with a pointer,
  flips to stay inside the window, keeps off the caret's system, and follows
  the target when the window or a panel moves.
- **A goal reached**: its dot fills, a check pops (within the timings of
  `docs/interface.md` and principle 5) and the next card comes. At the end a
  card lists what the lesson taught with its keys, and Next lesson.
- **Help that grows**: a hint after 20 s without progress or on a refused key
  (`editFailed`); then Show me, which runs the goal's own steps or command so
  the player sees it done, then goes on.
- **Off the path**: when the player's edits leave the goal out of reach (the
  measure deleted, another track chosen), the card offers Put it back, which
  undoes back to the goal's checkpoint.

### 5.4 Goals

| Kind | Reached when | Checked on | Show me |
|---|---|---|---|
| song | measures M to N of a track read as the given steps | `scoreEdited`, reading only those measures | the steps, as one undoable edit |
| caret | the caret, input duration, voice or typing mode as named | `caretChanged`, `inputChanged` | the session's steps (ADR-0218) |
| command | a command ran, any way | the command signal (§4) | runs the command |
| window | a panel or dialog open, the view, playback, a loop | that property's signal | the command that does it |
| read | nothing to do: the card has Got it | — | — |

At most one card in three is a "read" card.

### 5.5 Lesson files

One file per level, `resources/lessons/<level>.json`, read with yyjson. A
lesson holds an id (kept with the progress), a title, its view, its starting
song and its goals; a goal holds its kind, its text, the control it points at
(a command id or an object name, never a translated label), its condition and
its Show me. Texts are English with placeholders, `{cmd:file.save}` for a
command's keys as the player set them and `{keys:digits}` for the score's own,
so no translation writes a key.

The reader lives beside `ghostnote_cli_steps`, in a library without Qt
(`ghostnote_cli_lessons`) that both the command line and the app link, as the
app links the steps (ADR-0218). A table in C++, as the keyboard guide has, was
weighed: Qt's translation tools would read it as it is, but hundreds of texts
would sit in code. With files, `ghostnote.py translations` hands their texts to
the translation files (through a generated list, never committed) and the app
translates each at show time, in a context of its own. Spanish comes with
each level (ADR-0030). The first pull request's ADR settles this.

### 5.6 Accessibility

- The card never takes the focus: keys go on reaching the score or whatever
  the goal needs. Its text is announced when it appears (Qt 6.8 added an
  announcement for assistive technology, `Accessible.announce`, to be
  confirmed on each system), and again by a command (`help.lessonRead`).
- Its buttons are commands with keys of their own (`help.lessonHint`,
  `help.lessonShowMe`, `help.lessonSkip`, `help.lessonClose`) and are in the
  Tab order; Escape stays the score's.
- The text names the target in words ("the Play button, left of the
  transport").
- The high-contrast theme's colours; motion off where the app turns it off;
  text that fits at 200 %.
- The map and the card pass the smoke test's walker (ADR-0235).

### 5.7 Cost

Nothing is loaded or connected until a lesson opens: a `Loader`, the level's
file (tens of KB) read when it opens. While a lesson runs, a check reads only
the measures its goal names, on the document's signals. The spotlight is four
rectangles and a ring. Closed, the tutorial costs nothing, shown with
`ghostnote.py usage` before and after in the app's pull request. Progress is a
few bytes a lesson in the settings.

## 6. The levels

A first proposal; each level's pull request settles its lessons. Levels 0 and
1 are taught in the simple view, the rest in the advanced view; a lesson says
which and sets it.

| Level | Name | What it teaches |
|---|---|---|
| 0 | First steps | the window; open a song and play it; move the caret; zoom; undo and redo; find any command; save |
| 1 | Writing tablature | frets on strings; durations, dots and rests; measures that add up; chords; ties; copy and paste; the second digit |
| 2 | Rhythm and form | time signature and tempo; tuplets; repeats, endings and sections; the measure popup; insert and overwrite |
| 3 | Guitar techniques | the effects palette: hammer-on and pull-off, slides, bends and their curves, vibrato, palm mute and dead notes, harmonics, let ring, strums |
| 4 | The score | the standard staff and the view switch; key signatures; dynamics and articulations; text, chord symbols and diagrams; lyrics; pages and PDF |
| 5 | Tracks and sound | tracks and instruments; tunings and capo; drums; a track's sound; SFZ; the mix; the tuner |
| 6 | Practising | the A-B loop and named loops; speed and the speed trainer; metronome and count-in; frets that keep the hand still; playing along with a recording |
| 7 | Production | the piano roll; velocity and played timing; the dynamics lane; the effects chain and its presets; parameters during the song; the guitar rig |
| 8 | Files | Guitar Pro, MusicXML, MIDI and text tablature opened, and the import report; MusicXML, MIDI, audio and stems written |
| 9 | Your way of working | the keys you choose; themes; the command line |

Each level has four to eight lessons and a challenge: Level 1's is a riff shown
as a picture on the card, written by the player, checked by its measures, with
no cards meanwhile. About 60 lessons, 300 goals and 700 strings to translate. A
feature not built when its level is written (the rig, playing along, the chat)
joins the level when it is.

## 7. Verified without a screen (ADR-0003)

- `ghostnote-cli lessons [--json]`: the levels, lessons and goals, with their
  ids and texts.
- `ghostnote-cli lessons --check [LEVEL...] [--json]`: for each lesson, makes
  its practice song; for each goal, checks it is not reached, runs its Show me,
  checks it is reached, and goes on from there; names any command id that
  `app-commands` does not know, any step that does not parse, any placeholder
  that does not resolve and any text longer than the card holds. Cases in
  `tests/cli/cases/`.
- `tests/app`, through the runner's own interface (ADR-0181): a lesson opened,
  the document edited as a player would, goals advancing, Put it back,
  progress kept; and, over every lesson, each control it points at found and
  shown in the state its goal starts from, so a renamed control or a removed
  command fails CI, not a player.
- Every lesson text has its Spanish.
- `app.smoke`: the map and the card load with no warning and pass the walker.
- Not verifiable without people: whether a text is clear and a lesson well
  paced. Each level is tried by hand on the dev build; before a level is
  ticked, a few players go through it, as the owner arranges.

## 8. Pull requests

Milestone 11 in `docs/roadmap.md`, after 1.0.

1. ADR, the lesson files, `ghostnote_cli_lessons`, `ghostnote-cli lessons`
   and its check, one sample lesson. Opus, high: a file format and how it is
   verified.
2. In the app: the runner, the card, the spotlight, Help ▸ Tutorial and
   Continue lesson, the welcome pane's entry, the "command ran" signal,
   progress kept; Level 0. Sonnet, high: the focus shared with the score and
   its keys is subtle.
3. The map of levels, hints, Show me, Skip, Put it back, the ends of a lesson
   and a level, challenges. Sonnet, medium.
4. to 11. One level each, 1 to 9 (5 and 7 may split), with their Spanish.
   Sonnet, medium. A lesson whose feature is missing waits for it.
12. Doors to the lessons: panels, the keyboard guide's lines, the palette's
    results. Sonnet, medium.
13. The map and the card with a screen reader on the three systems, by hand.

PR 1 needs nothing before it. Levels 0 and 1 are taught in the simple view, so
they follow that view's first pull requests (`docs/simple-view-study.md`,
§8); if the simple view comes later, they are written in the advanced view
first and moved. From Milestone 11 on, a feature a player sees comes with its
lesson, or its pull request says why not (`docs/interface.md`, "Checking a
change").

## 9. Risks and open questions

- **Lessons going stale** as the window changes: the anchor test and `--check`
  catch it, at the price that a change to the window touches its lessons in
  the same pull request.
- **Talking down to players**: short texts, everything skippable, every lesson
  open, no scores.
- **Translation volume**: about 700 strings, multiplied by every language
  Milestone 5 adds.
- **The card covering what the goal needs**: placed away from the target and
  the caret's system, and checked by the anchor test's geometry.
- **For the ADR**: files or a C++ table; whether a challenge shows before its
  level's lessons are done (proposed: yes, marked); a sound when a goal is
  reached (proposed: none at first); a ghost pointer that shows a drag in the
  piano roll (later).

## 10. Sources

- https://www.nngroup.com/articles/mobile-tutorials/
- https://www.nngroup.com/articles/onboarding-tutorials/
- https://gamedeveloper.com/design/gdc-2012-10-tutorial-tips-from-i-plants-vs-zombies-i-creator-george-fan
- https://gdcvault.com/play/1020131/Prime-Teach-Observe-Tutorializing-Innovative
- https://gamedeveloper.com/design/video-i-threes-i-creator-shares-tips-on-making-great-game-tutorials
- https://www.gamedeveloper.com/design/tutorial-design-for-multi-system-games
- https://www.jetbrains.com/help/idea/feature-trainer.html
- https://blog.jetbrains.com/idea/2016/12/ide-features-trainer/
- https://www.ableton.com/en/live-manual/12/first-steps/
- https://musescore.org/en/node/278495
- https://musescore.org/en/node/274365
- https://support.yousician.com/hc/en-us/articles/206930639-How-the-guitar-learning-path-works
- https://yousician.com/blog/new-guitar-syllabus-2021
- https://ezud.com/accessible-onboarding-tutorials/
- https://www.drupal.org/node/2961001
