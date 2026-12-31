# 0520. A song is made ready before its first Play

- Status: Accepted
- Date: 2026-12-30

## Context

The first Play made the player and the sounds of the song's tracks (ADR-0148). The
window answered meanwhile, but the music came late: a second for a band through a large
SoundFont, and 0.05 to 0.7 s for one through three sampled instruments, which read then
what the song plays (ADR-0512). Songs shown later, once there was a player, were made
ready as they were shown, and edits as they were made.

What held the first one back is the device. It opens on the first Play (ADR-0122), and the
sounds are made for its rate.

## Decision

- **The player is made half a second after a song is shown**, on the same worker, once the
  sounds chosen are open. The score is laid out and shown first.
- **The device stays closed until something is played.** Opening it could wake
  headphones or take an output another program wants, for a person who only writes.
- **The player is made at the rate of the last device opened**, kept in the settings, or
  48 kHz. A device that opens at another gets a player of its own: Play waits for it as
  before, less what was read from disk.
- From then on each edit is prepared as it is made, as it was after the first Play.

## Alternatives

- Only reading the samples ahead: a SoundFont's sounds are read as they are made, for a
  rate, and would still be waited for.
- Asking the system for the rate without opening the device: each audio system has its own
  way, and some answer only once it is open.
- Making it ready when the pointer comes near Play: too late for a second of work, and the
  space bar gives no warning.

## Consequences

- The first Play waits for the device alone. A song of three sampled instruments starts in
  2 to 4 ms once it is open, where it took 47 to 122, and 680 the first time its files were
  read.
- A song that is only looked at or written holds the sounds it plays in memory, as one
  played already did: 20 to 240 MiB with large sampled instruments.
- A sample that cannot be read is told when the song is shown.
