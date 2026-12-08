// SPDX-License-Identifier: AGPL-3.0-or-later
// What a song read from text tablature keeps to read it again (ADR-0256):
// the text, the options it was read with and those asked last, and the
// options and warnings of each state that undo and redo return to.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/io/text_tab.hpp>

#include <QStringList>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::app {

/// The reading of the song shown from text tablature, for one song at a time.
/// The options asked last are what the reading options show, so that a
/// change made while a read runs builds on the change before it.
class TextReadings {
public:
    /// What to do about options asked to read with.
    enum class Ask : std::uint8_t {
        Read,    ///< read the text again with them
        Nothing, ///< they are asked already
        Drop,    ///< they are those the song was read with: drop the read that runs
    };

    /// The song shown is `song`, read at `revision` from `text` with the
    /// options a first reading takes, giving `warnings`; no text for a song
    /// not read from text, which has nothing to read again.
    void start(std::shared_ptr<const std::string> text, const core::Song& song,
               std::uint64_t revision, const QStringList& warnings);

    /// Whether the song shown was read from text and can be read again.
    [[nodiscard]] bool readable() const noexcept { return text_ != nullptr; }
    /// The text the song was read from; none when not readable().
    [[nodiscard]] const std::shared_ptr<const std::string>& text() const noexcept { return text_; }
    /// The options asked last: those a read that runs is for, else those the
    /// song shown was read with.
    [[nodiscard]] const io::TextTabOptions& asked() const noexcept { return asked_; }
    /// The string counts of the song's fretted tracks as first read, in track
    /// order, each once: the staves a tuning can be chosen for.
    [[nodiscard]] const std::vector<int>& strings() const noexcept { return strings_; }

    /// `options` are asked for: what to do, now that they are the options
    /// asked last.
    [[nodiscard]] Ask ask(const io::TextTabOptions& options);

    /// The read asked last could not be put in place: the options the song
    /// shown was read with are asked again.
    void failed() noexcept { asked_ = read_; }

    /// A successful edit of `parent` discarded redo and moved the oldest
    /// reachable revision to `oldest`. Drop the readings it left unreachable.
    void discardHistory(std::uint64_t oldest, std::uint64_t parent) noexcept;

    /// The song read with `options`, giving `warnings`, replaced the state at
    /// `before`, which kept `warningsBefore`, as the state at `after`: the
    /// options are now those read with and asked.
    void replaced(const io::TextTabOptions& options, const QStringList& warnings,
                  std::uint64_t before, const QStringList& warningsBefore, std::uint64_t after);

    /// Undo or redo reached the state at `revision`: the warnings it was read
    /// with, its options now those read with and asked, when it is a state
    /// of a reading; nothing otherwise.
    [[nodiscard]] std::optional<QStringList> returnTo(std::uint64_t revision);

private:
    struct Reading {
        io::TextTabOptions options;
        QStringList warnings;
    };

    std::shared_ptr<const std::string> text_;
    io::TextTabOptions read_;  ///< the song shown was read with these
    io::TextTabOptions asked_; ///< asked last
    std::vector<int> strings_;
    /// The options and warnings of each state a reading left, by its revision.
    std::map<std::uint64_t, Reading> readings_;
};

} // namespace ghostnote::app
