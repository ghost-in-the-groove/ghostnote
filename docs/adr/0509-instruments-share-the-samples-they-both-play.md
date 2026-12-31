# 0509. Instruments share the samples they both play

- Status: Accepted
- Date: 2026-12-29

## Context

A sampled library often comes as several instruments over one folder of
samples: the same guitar played with a pick and with the fingers, with noises
or without. The loader (ADR-0481) read an instrument once however many tracks
played it, but knew nothing of the files inside. A song that used two of them
read the same recordings twice and held them twice: 2009 MiB for a guitar of
1004.5 MiB of samples, where the budget for all the instruments is 2 GiB.

## Decision

- **A sample file is in memory once for all the instruments of a `BankLoader`**
  (`SharedSamples`), while any of them plays it. It is known by its resolved
  path, its size and its time, as an instrument is.
- **The sample takes its part of the common budget, not the instrument**
  (`SampleShare`), and gives it back when the last instrument that holds it
  goes. The limit of each instrument, 1 GiB, still counts every sample it
  plays, so that what opens does not depend on what is open beside it but for
  the common budget.
- **An instrument chosen again by hand reads again only what changed.** This
  replaces that point of ADR-0481: the instrument is made anew from its files,
  and a sample whose size and time are the same is the one in memory.
- Two instruments read at the same moment may both decode a file they share:
  the first to finish puts it in memory and the other's copy goes at once. One
  does not wait for the other, so no reading depends on another that may be
  stopped.
- Guitar Pro sounds are not shared: their recordings come decoded for one
  instrument and have no file of their own.

## Consequences

- Changing between two instruments of one library, or having both, costs
  little time and no memory. Two libraries near 1 GiB still do not fit with a
  third.
- A sample written again within its file system's resolution of time, with the
  same length, is taken for the one before until every instrument that plays it
  goes.
- Whatever changes a sample as it is read must be part of what it is known by,
  as whether it may have two sides. Its width need not be: it follows from what
  the file holds.
