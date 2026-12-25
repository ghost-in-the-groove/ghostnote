# 0385. Guitar Pro 7-8 recording track, assets, and sync points import

- Status: Accepted; amended on 2026-12-25 (points 2 and 4)
- Date: 2026-12-09

## Context

Ghostnote's Milestone 6 ("Playing along with the song's recording") supports external backing-track audio synchronized to written score measures ([ADR-0381](0381-recording-sync-map.md)). Guitar Pro 7 and 8 (`.gp`) archives can carry:

1. A `<BackingTrack>` element describing an embedded or linked backing-track audio file, its playback state (`Default`, `Mute`, `Solo`), enabled flag, channel-strip volume, original path, and frame padding offset.
2. An `<Assets>` collection containing `<Asset id="...">` entries with SHA-1 digests (`<OriginalFileSha1>`) and archive paths (`<EmbeddedFileStoredPath>`, `<EmbeddedFilePath>`).
3. `<MasterTrack><Automations><Automation>` entries with `<Type>SyncPoint</Type>` anchoring bar positions and repeat occurrences (`<Bar>`, `<Position>`, `<BarOccurrence>`) to timestamps inside the backing track (`<FrameOffset>`, `<MillisecondOffset>`, or `<Seconds>`) along with `<ModifiedTempo>` and `<OriginalTempo>`.

Importing this data directly into `core::Song` would mix archive extraction and foreign container metadata into `ghostnote_core`, while storing raw audio bytes in `core::Song` conflicts with Ghostnote's rule of keeping recordings external to `.ghost` songs. Furthermore, archive entry lookup and extracting embedded audio files to disk introduce zip-bomb and path-traversal security risks (`SEC-5`).

## Decision

1. **Decoupled reader in `ghostnote_io` (`gp_recording.hpp` / `gp_recording.cpp`)**:
   - Define `GpSyncPoint`, `GpRecordingInfo`, `GpRecordingOptions`, and the entry points `importGpRecording()`, `importGpRecordingFile()`, `importGpRecordingFromGpif()`, `sanitizeRecordingFilename()`, and `writeGpRecordingAudioFile()` in `namespace ghostnote::io`, keeping `pugixml`, `miniz`, `Qt`, `JUCE`, and `ghostnote::audio` completely out of public headers and `ghostnote_io`.
   - `importGpRecording()` and `importGpRecordingFromGpif()` return `std::expected<std::optional<GpRecordingInfo>, FormatError>`: valid scores without backing-track metadata, assets, or sync points return `std::nullopt` rather than an error, while corrupt archives, missing `Content/score.gpif`, malformed XML, invalid reference frame rates, and archive/asset budget violations return `FormatError` following [ADR-0360](0360-every-reader-ends-in-one-finish.md).
   - Callers in `app` and `cli` bridge `GpRecordingInfo` and `GpSyncPoint` into `audio::RecordingSettings` and `audio::RecordingSyncPoint` and extract embedded audio files onto disk when needed, leaving `ghostnote_core` unchanged.

2. **GPIF schema parsing and fallbacks**:
   - **`<BackingTrack>`**: Reads `<Name>`, `<OriginalFilePath>`, `<AssetId>`, `<Source>`, `<Enabled>` (default `true`), `<PlaybackState>` (`Default`, `Mute`, `Solo`), `<FramePadding>` (divided by `referenceFrameRateHz`, default `44100.0`, keeping finite signed values), and `<ChannelStrip>` (or `<RSE><ChannelStrip>`) volume from `<Parameters>` index `12` (overridden by non-bypassed `DSPParam_12` at `Bar=0, Position=0`, clamped to `[0.0, 2.0]`, defaulting to `0.8` when absent or non-finite).
   - **`<Assets><Asset id="...">`**: Indexes assets by `id` using `detail::KeyIndex` (linear scan up to 8, hash-indexed above). Resolves `<BackingTrack>` by `<AssetId>`, falling back to the single `<Asset>` when `<AssetId>` is empty and `<Assets>` has one entry, or to direct `<EmbeddedFileStoredPath>` / `<EmbeddedFilePath>` under `<BackingTrack>`.
   - **`SyncPoint` automations**: Reads `<MasterTrack><Automations><Automation>` with `<Type>SyncPoint</Type>`, reading `<Bar>` (or `<BarIndex>`), optional `<Position>` in `[0.0, 1.0)`, `<Value>/<SyncPointValue>` (falling back to `<Value>` or `<Automation>`), `<BarOccurrence>`, `<ModifiedTempo>`, `<OriginalTempo>`, and recording offset from `<Seconds>`, `<MillisecondOffset>` (`ms / 1000.0`), or `<FrameOffset>` (`frames / referenceFrameRateHz`). Non-finite or negative offsets and out-of-range positions or bar indices are ignored with a warning; non-finite or negative tempo annotations reset to `0.0`. Valid sync points are sorted stably by `(measure, position, barOccurrence)` with the latest duplicate winning per `(measure, position, barOccurrence)`.
   - **Amended 2026-12-25.** The reader gives the song's own `core::RecordingSyncAnchor`s, in the order of `core::anchoredBefore()`, in place of a `GpSyncPoint` of its own, and leaves out the tempo annotations, which nothing read. `gpSyncPoints()` fits them to a song for the import, the CLI and the app alike, and all three play them in the play order (ADR-0381, point 7), so a song saved from the file keeps the pins of each repeat and those inside a bar. A file gives at most as many as a native one may hold.

3. **Bounded archive lookup and security invariants (`SEC-5`)**:
   - Archive asset paths (`EmbeddedFileStoredPath`, `EmbeddedFilePath`) are normalized and checked strictly before consulting `ZipReader`: paths containing NUL bytes, ASCII control characters, Windows drive prefixes (`C:`), leading path separators (`/` or `\`), trailing separators, or `..` segments are rejected with a warning and yield no embedded bytes.
   - Normalized relative paths are resolved against `ZipReader::names()` trying `<path>` and `Content/<path>`. When `GpRecordingOptions::loadEmbeddedAudio` is `false`, `ZipReader::names()` verifies archive entry existence without inflating the audio payload. When `true`, `ZipReader::entry()` inflates strictly within `GpRecordingOptions::maxAssetBytes` (default `256 MiB`) and cumulative `GpRecordingOptions::maxArchiveBytes` (default `512 MiB`), rejecting forged sizes and zip bombs with `FormatError`.
   - `sanitizeRecordingFilename()` strips directory prefixes, drive letters, `..` / `.` components, NUL bytes, control characters, invalid UTF-8, Windows forbidden characters (`<>:"/\|?*`), leading/trailing dots and spaces, and neutralizes Windows reserved device stems (`CON`, `PRN`, `AUX`, `NUL`, `COM0`–`COM9`, `LPT0`–`LPT9`), defaulting to `"recording.audio"` when empty.
   - `writeGpRecordingAudioFile()` validates non-empty audio bytes and an existing directory, constructs a single-component UTF-8 path from `sanitizeRecordingFilename()`, rejects symlinks or existing directories at the target path, verifies containment inside `directory`, and writes via `detail::writeFileAtomically()` ([ADR-0291](0291-one-writer-per-temporary-file.md)).

4. **Keeping the attachment through a native save**:
   - Opening a Guitar Pro file with a backing track initializes the song's recording attachment and leaves the document at its initial revision. Removing the recording is then an ordinary undoable edit.
   - A native attachment for embedded audio references the original Guitar Pro archive. Playback extracts its recording into a temporary directory, which the app discards when it releases the recording. Keep the Guitar Pro file with the project when moving the project.
   - **Amended 2026-12-25.** A linked recording is found by one rule, `files::findExternalRecordingFile()`, in the import, in `render-audio` of a `.gp` and in the app: at the link, a relative one from the score's folder, then by its name beside the score, but never when a relative link names a folder. The import attaches the file found; a link to a folder that does not hold it is reported and left out, since a song that kept it would play any file of its name beside it (ADR-0381, point 6).
   - A backing track soloed in the file plays alone when `render-audio` renders the `.gp`. A song has no solo for its recording, so the import reports the solo as lost: the song plays the score with it.

## Consequences

- `ghostnote_io` extracts GP7-8 recording metadata, sync points, and optional audio assets without widening `ghostnote_core` or pulling audio/UI dependencies into `src/io`.
- Metadata-only scans (`loadEmbeddedAudio = false`) inspect embedded track info and sync points with zero audio decompression overhead.
- Malformed ZIP archives, zip bombs, path traversal attempts, and hostile filenames fail safely or sanitize to a single valid filename inside the destination directory.
