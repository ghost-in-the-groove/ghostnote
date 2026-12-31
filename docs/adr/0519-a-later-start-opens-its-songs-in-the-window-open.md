# 0519. A later start opens its songs in the window already open

- Status: Accepted
- Date: 2026-12-30

## Context

Songs open in tabs of one window (ADR-0160), but a song opened from the desktop while
Ghostnote ran started a second Ghostnote. Each held its own copy of the instruments it
played, hundreds of megabytes, and measures could not be copied from one to the other.
Several files opened together from the desktop started one each. ADR-0160 left handing
the files to the one that runs as a task of its own.

## Decision

- **A start that asks for nothing but files gives them to the Ghostnote that runs**
  (`SingleInstance`), which opens each in a tab and comes to the front, and ends. One
  without files only brings the window to the front.
- **A lock file says which start is the first**, taken before the window is made, so that
  files opened together all go to one window. The others wait for it to listen.
- **A local socket carries the paths**, open to the same person only. Anything that is not
  a file of this computer is left out.
- **Nothing here keeps a song from opening.** If the one that runs does not listen or does
  not answer in 5 s, the start opens a window of its own, as before.
- **A start with any option is its own**, such as a check, a screenshot or a measurement;
  those with one folder of `--settings` are one application among them. So is another
  copy of the program, such as a build being developed beside the installed one: the
  name of the lock has its path.

## Alternatives

- Sharing the samples between processes, in mapped memory: it saves the memory alone, and
  each sample would need an owner that outlives whoever read it.
- A setting to have separate windows: no one has asked for it. `--theme`, or any other
  option, opens one.

## Consequences

- Two songs side by side need two windows of one process, which ADR-0160 turned down.
- On macOS the system gives the files to the program that runs by itself, by an event the
  app does not read yet.
