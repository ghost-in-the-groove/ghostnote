# 0494. What was not opened yet is made while the person is still

- Status: Accepted
- Date: 2026-12-24
- Extends ADR-0247 (made on first use) and ADR-0489 (panes are kept)

## Context

Since ADR-0247 the window starts sooner because each panel and dialog is made on
its first use, and since then the first use pays for it: on a song of 16 tracks,
0.2 s for Tracks, 0.5 s for Effects and 0.1 to 0.2 s for the song panel, Add
track or the chord explorer, with the window frozen meanwhile. The first text
with a character the interface's font lacks adds the time Windows' font database
takes to load the fonts it falls back on, and the first sound that of making the
audio device.

## Decision

**One queue makes them ahead, in one place** (`MakeAhead.qml`, declared at the
end of `Main.qml` with what it makes, in the order it is most used): the lower
panel and its Tracks and Effects panes, the song, track and Tracks in view panels, Add track, the
settings and the chord explorer; and the object that plays, which opens no device.
It makes one at a time, by turning on its `Loader` asynchronously, so that Qt
makes it in slices between frames.

**It works only while the person is still** (`StillWatch`): a song shows, nothing
is laid out or played, and no key, click, movement of the pointer, wheel or touch
came for half a second. Any of them stops it before its next thing; the one being
made goes on in its slices, since Qt offers no way to hold one `Loader` back.

**What is asked for while it is half made is finished at once.** `made()` makes
the `Loader` synchronous before it turns it on, which finishes it. Nothing is
different for who opens something before the queue reaches it.

**The symbols beside the score are made in slices too**, as the panel first shows:
it shows with the first song, whose first frame waited for them. They show once
they are all made, about 0.2 s later: used by halves, the panel did not know its
own field yet and kept the keyboard from it. What needs them, the key that goes to
their field, finishes them. Nothing closed is begun meanwhile: Qt gives each slice
to the newest `Loader`, so the open panel stayed empty until all of it was made, 9 s
after the first page instead of 2.5 in a debug build. Since 2026-12-25 it waits for
whatever is being made, not only for them (`StillWatch::making()`): the pictures of
Settings, opened in the first seconds, stayed empty in the same way.

**The console makes its channels a few at a time**, 8 ms of them in each frame,
until they fill the panel. Each takes 5 to 10 ms and 25 fit across a wide window: a
song opened or chosen with Effects showing held the window for all of them. Its
list grows in width, and so makes them from the left; a channel far to one side is
reached a column at a time, with those that leave at the other. Out of sight it
adds none: they wait for it to show, or for the queue (`makeMore()`).

**What costs no wait is left out**: the dialogs that open within two frames
unmade, such as Export audio. So is the chat, which most never open; opened once,
it is kept as the other panels are, and closing it ends its conversation and the
program it runs, as when it was destroyed.

**One switch.** `Main.qml`'s `makeAhead` is off unless the command line turns it
on, which it does for a person and never for a check or a measurement
(`StartupOptions::checking()`): those keep measuring and checking what a first use
makes.

**What does not need the interface thread is not in the queue.** The fallback
fonts load on a worker after the first frame (`loadFallbackFonts()`): the font
database has a lock and one list for the process, so the text of any thread finds
them loaded.

## Consequences

- About 55 MB more of private memory once all is made, and nothing while no song
  is open.
- An edit takes 1.5 to 2.5 ms more with all made and closed, on a song of 16 tracks
  and 480 measures: what is hidden still hears of it.
- A panel or dialog that takes more than two frames to open the first time is
  added to the queue's steps. It must do nothing while it is hidden (ADR-0489),
  and must not make in one go what a `Loader` would make in slices: placing a
  list at a row makes every row up to it.
- What reads the song and is made ahead reads each song shown after it, asked for
  or not, so it must be cheap to change its song: the list of tracks goes before the
  next song comes in (`DocumentSet::currentLeaving()`, ADR-0489), and the console's
  channels and the tiles of Add track keep what they showed until they show again.
- A slice is as long as the largest thing in it that Qt cannot split. A key that
  comes in the middle of one waits for it: 20 to 50 ms. The object that plays is
  one block of about 75 ms: it belongs to the interface thread.
