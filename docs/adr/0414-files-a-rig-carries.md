# 0414. Files a rig carries: assets in the song and the rig file

- Status: Accepted; what reading does with a file that does not hold is
  changed by [ADR-0447](0447-a-missing-file-stays-in-its-block.md)
- Date: 2026-12-10

## Context

[ADR-0410](0410-the-guitar-rig-blocks-cables-and-the-order.md) (sections 2,
3 and 13) gives a rig's blocks files of their own: the captures of task 8 and
the impulse responses of the cabinet (task 10b). It says what they are (the
bytes as the player gave them, their SHA-256, a kind, a name, an author and a
licence, at most 8 MiB), that the song's archive holds each once and checks it
when read, and that a rig can be saved to a file of its own. It leaves open
how the JSON names them, what a block holds when it plays two files, how a
rig file is told from a song, and what reading does with a file that does not
hold. This record settles those, as built in task 9.

## Decision

### The asset in core

`core::Asset` (`asset.hpp`) holds the bytes behind a `shared_ptr<const
std::vector<std::uint8_t>>`, their SHA-256 and an `AssetAbout`: a kind
(`capture`, `impulse-response`), the file's type (its extension, 1 to 8
lowercase letters or digits), a name, an author and a licence (each at most
1000 bytes). `Asset::make` computes the hash once and refuses what breaks
those limits; an asset never changes after it is made, and `withAbout` gives
another description over the same bytes. Two assets are equal when their
hashes and descriptions are.

A block holds its files as `std::vector<AssetRef>`, a shared pointer to a
const asset that compares by value, so `RigBlock`'s defaulted equality and
the copies of the song undo keeps share the bytes and compare what they say.
A kind says which files it plays (`blockFiles()`): a cabinet, one or two
impulse responses (its two microphones or speakers and their blend); every
other kind today, none. `checkRig` refuses more files than the kind plays, a
file of another kind, or an empty place. `setRigBlockFile` sets the file in a
place (taking one away moves the next one up) and `loadRig` adds a whole rig,
each one undo step.

SHA-256 is written in core from FIPS 180-4 and checked against the standard
vectors (the empty message, `abc`, the 448- and 896-bit messages, a million
`a`s, and the lengths either side of the padding's block boundary). Core
never reads inside the bytes: the audio module reads a WAV (task 10b).

The cabinet kind (`EffectKind::Cabinet`, blend and level) is declared with
the assets, so that a kind plays files and the format can be tested end to
end; it sits only in a rig (`onlyInRig()`: a chain refuses it), and until task
10b gives it its sound the engine passes the sound through it.

### In the song's archive

- A block lists its files as `"assets": ["<hash>", ...]`, the 64 lowercase
  hexadecimal digits of each SHA-256, in their places. (ADR-0410 wrote
  `"asset"`, one hash; a cabinet plays two, so the key is a list.)
- The song lists every asset once at its end, after `"tracks"`, as
  `"assets": [{"hash", "kind", "type", "name", "author", "licence"}]`, the
  last three only when they are not empty. Each is the archive entry
  `assets/<hash>.<type>`, written once however many blocks, rigs or tracks
  play it, compressed at the fastest level (recordings and responses barely
  compress). Two descriptions of the same bytes are written as the first
  block that plays them has it.
- A song without assets writes neither, so it saves the same bytes as before.
- Reading checks the list (a hash written twice, or a description that breaks
  the limits, is an error at its place, as any other), then reads each entry
  only when a block names it, through the reader's budgets and at most 8 MiB,
  and checks its bytes against its hash. One asset is made per hash and
  shared by every block that plays it. A file that is not listed, missing,
  damaged, too large or not matching its hash is left out of its block with a
  warning naming the block and the hash, and the block is switched off
  (`bypassed`), so the rest of the rig plays and the player sees which block
  lost what. `song.json` read alone has no archive, so its files are missing.
- A file that holds no asset keeps the old path when opened: its bytes are
  freed once `song.json` is read. One that holds some keeps the archive's
  bytes until its blocks' files are read.

### The rig file

A rig file is the same archive with a type of its own: the extension
`.ghostrig`, the `mimetype` entry `application/vnd.ghostnote.rig+zip`, the
JSON in `rig.json` as `{"format": "ghostnote-rig", "formatVersion": 1,
"generator", "rig": {...}, "assets": [...]}`: one rig as `song.json` writes
it, and the assets it plays, as a song lists them. Reading one reads the rig
as a song's is read, with the same warnings; a song is not a rig file nor a
rig file a song (their `mimetype` differs). `io::encodeRigFile`,
`readRigFile`, `saveRigFile` (written atomically, as a song is) and
`openRigFile` are its interface.

### `ghostnote-cli`

- `edit` steps: `block-file <track> <rig> <block> 1|2 <path>|none` reads a
  file (at most 8 MiB) into a block's place, named after the file, its type
  its extension; `none` takes it away. `rig-load <track> <path>` adds a rig
  file's rig last of the track's, its warnings on standard error.
- `rig-save SONG TRACK RIG OUT` writes one rig and its files as a rig file. It
  is a command and not a step, since it changes no song.
- `rigs` lists a block's files: name, hash and size, and with `--json` all
  of `AssetAbout` and the byte count.

## Consequences

- An asset costs its bytes once in memory however many copies of the song
  undo keeps, and once in the file; the JSON adds one line a file
  (`docs/performance.md`).
- A song that plays a file cannot be read whole without its archive;
  `readSongJson` keeps the rest and says what it lost.
- A capture (task 8) gives its kind its files through `blockFiles()` and
  plays them; nothing else changes in the format.
- The package's own rigs (ADR-0410 section 14) are rig files read through the
  same reader.
