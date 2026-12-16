// SPDX-License-Identifier: AGPL-3.0-or-later
// Standard MIDI File import and export (ADR-0009).
#pragma once

#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/result.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::io {

struct MidiOptions {
    /// Threads that read or write the tracks: 0 decides from the number of notes
    /// and the machine, 1 does everything on the calling thread. The result never
    /// depends on it.
    unsigned threads = 0;
    /// Export only: a fretted track's strings each on a MIDI channel of its own,
    /// as MIDI guitars send them (ADR-0258). Its notes keep their strings and
    /// frets, its tuning and capo go in a text event, and its bends, slides,
    /// vibrato and whammy bar are written as each string's pitch bend. Tracks
    /// whose strings do not fit in MIDI's channels keep one channel, and the
    /// warnings say so.
    bool stringChannels = false;
    /// Export as it sounds only (ADR-0445): by track, the controls of the sampler
    /// library each plays through (audio::trackTechniques()). A palm mute, a dead
    /// note, a harmonic, tapping, slap or pop of a track whose entry has a control
    /// for it is written as that keyswitch or controller before the note, and the
    /// notes after it are taken back to plain; a track without an entry, or whose
    /// library has none of them, is written with General MIDI's programs where
    /// the technique has one. What neither carries is in the warnings.
    std::vector<core::TrackTechniques> techniques{};
};

/// Reads a Standard MIDI File (format 0 or 1; format 2 is read as format 1).
/// Notes are placed on a rhythm grid chosen per beat, the simplest one that
/// holds them exactly or, for played (unquantized) music, the closest one; then
/// written as notes, rests, ties and tuplets in up to four voices per staff.
/// Pitches are spelled in the key in force. Each channel of each track becomes a
/// track whose instrument comes from its program (channel 10: drums), except a
/// guitar sent a channel a string, which becomes one fretted track with each
/// note on its channel's string (ADR-0257). Fails only
/// when the bytes are not a Standard MIDI File; what the model cannot hold is
/// listed in ImportResult::warnings.
[[nodiscard]] std::expected<ImportResult, FormatError>
importMidi(std::span<const std::uint8_t> bytes, const MidiOptions& options = {});

/// Reads a .mid, .midi or .smf file.
[[nodiscard]] std::expected<ImportResult, FormatError>
importMidiFile(const std::filesystem::path& path, const MidiOptions& options = {});

/// Writes the song as a format 1 Standard MIDI File: a conductor track with the
/// title, copyright, meters, keys and tempos, then one track per track with its
/// name, instrument name, program and notes (ties joined, velocity from the
/// dynamic; drums on channel 10). What MIDI cannot hold (fret positions, guitar
/// techniques, articulations...) is listed in the warnings.
[[nodiscard]] ExportResult exportMidi(const core::Song& song, const MidiOptions& options = {});

/// Writes a .mid file atomically and returns the warnings. Throws
/// std::runtime_error (with the path) on I/O failure.
std::vector<std::string> exportMidiFile(const core::Song& song, const std::filesystem::path& path,
                                        const MidiOptions& options = {});

/// Writes the song as a DAW would play it (ADR-0440): the same file as
/// exportMidi(), conductor track and mix included, but each track's notes are
/// `performance`, the notes of the song as playback plays them
/// (audio::Sequence::performance(), seconds from the start with repeats
/// unrolled), placed in the file by the song's own tempo. Let ring, staccato and
/// tenuto are in the lengths; tremolo picking, trills, mordents, turns and
/// strums are the notes they make; accents, ghost notes, hairpins and each
/// note's velocity are in the velocities; each note keeps its played start and
/// length. Ticks are rounded to the file's division, so a time may differ from
/// playback's by half a tick. The file is not meant to be read back as the
/// score: for that, exportMidi(). Hammer-ons and pull-offs are struck again;
/// `options.stringChannels` writes the strings' channels without the bends
/// (use the overload with the pitch events for those).
[[nodiscard]] ExportResult exportMidiAsPlayed(const core::Song& song,
                                              std::span<const core::PerformedNote> performance,
                                              const MidiOptions& options = {});

/// The same with `options.stringChannels` writing each string's channel as it
/// sounds (ADR-0443): `pitch`, what audio::Sequence::performedPitch() answers
/// for a sequence made with `keepPitch`, is the string's pitch bend (bends,
/// slides, vibrato and the whammy bar, with a range as wide as the song needs,
/// set by RPN 0), and a hammer-on, a pull-off or a legato slide is no new
/// attack. Without `stringChannels` `pitch` is not read.
[[nodiscard]] ExportResult exportMidiAsPlayed(const core::Song& song,
                                              std::span<const core::PerformedNote> performance,
                                              std::span<const core::PerformedPitch> pitch,
                                              const MidiOptions& options = {});

/// Writes the export as it sounds to a .mid file atomically and returns the
/// warnings. Throws std::runtime_error (with the path) on I/O failure.
std::vector<std::string> exportMidiAsPlayedFile(const core::Song& song,
                                                std::span<const core::PerformedNote> performance,
                                                const std::filesystem::path& path,
                                                const MidiOptions& options = {});

/// The same with the pitch events of the overload of exportMidiAsPlayed().
std::vector<std::string> exportMidiAsPlayedFile(const core::Song& song,
                                                std::span<const core::PerformedNote> performance,
                                                std::span<const core::PerformedPitch> pitch,
                                                const std::filesystem::path& path,
                                                const MidiOptions& options = {});

} // namespace ghostnote::io
