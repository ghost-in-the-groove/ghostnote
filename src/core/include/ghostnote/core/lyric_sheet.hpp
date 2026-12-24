// SPDX-License-Identifier: AGPL-3.0-or-later
// The lyrics of a staff read as a sheet of lines, in the order they are sung,
// and the edits made on them (ADR-0480). The syllables stay on their beats
// (ADR-0084): the sheet is worked out from the song and never saved.
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/syllables.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// A beat of the staff's first voice.
struct LyricBeat {
    std::size_t measure = 0;
    std::size_t beat = 0;

    friend bool operator==(const LyricBeat&, const LyricBeat&) = default;
};

/// A note a syllable can be sung on, one time that it is played: a beat with
/// notes that are not all tied (ADR-0084), with the beats tied on to it.
struct LyricNote {
    /// `occurrence` of a verse that no repeat of the song sings.
    static constexpr std::size_t kNotPlayed = static_cast<std::size_t>(-1);

    LyricBeat place{};
    std::size_t verse = 0;      ///< the verse sung this time
    std::size_t occurrence = 0; ///< of its measure, in Song::playOrder()
    Fraction at{};              ///< from the start of its stanza, in whole notes
    Fraction length{};
    bool slurred = false;            ///< a hammer-on, a pull-off or a legato slide reaches it
    bool strong = false;             ///< at the start or the middle of its measure
    std::optional<LyricBeat> tied{}; ///< the first beat tied on to it

    friend bool operator==(const LyricNote&, const LyricNote&) = default;
};

/// A measure of a stanza.
struct LyricMeasure {
    std::size_t measure = 0;
    std::size_t occurrence = 0; ///< in Song::playOrder(), or LyricNote::kNotPlayed
    Fraction at{};              ///< from the start of the stanza, in whole notes
};

/// Notes sung one after another: from the start of a section, the return of a
/// repeat or a long silence to the next.
struct LyricStanza {
    std::string section{}; ///< the section it starts or repeats; empty for neither
    std::size_t pass = 0;  ///< how many times its first measure was played before
    bool played = true;    ///< false for a verse that no repeat sings
    std::vector<LyricMeasure> measures{};
    Fraction length{};
    std::vector<LyricNote> notes{};
    /// Where its phrases end, as indexes of `notes` past each one's last note:
    /// a guess from the rests and the long notes.
    std::vector<std::size_t> phrases{};
};

/// A line of lyrics on notes. `notes[k]` is the index of the note syllable `k`
/// is sung on; the syllables that no note is left for count on from the last.
struct LyricLine {
    std::string text{};
    std::vector<LineSyllable> syllables{};
    std::vector<std::size_t> notes{};

    [[nodiscard]] std::string_view syllable(std::size_t k) const {
        return std::string_view(text).substr(syllables[k].begin,
                                             syllables[k].end - syllables[k].begin);
    }

    friend bool operator==(const LyricLine&, const LyricLine&) = default;
};

/// A line of the sheet: notes [from, to) of a stanza and what they sing.
struct LyricRow {
    std::size_t stanza = 0;
    std::size_t from = 0;
    std::size_t to = 0;
    LyricLine line{};
};

/// Which note each syllable goes on, one after another and a note each where
/// it can be. With fewer notes than syllables, words whose vowels meet share a
/// note, and then syllables are left over; with more, slurred notes go on with
/// the syllable before them and the free ones stay at the end. `fixed[k]`, when
/// given, is the note of syllable `k`. O(syllables x notes).
[[nodiscard]] std::vector<std::size_t>
settleSyllables(std::span<const LineSyllable> syllables, std::span<const LyricNote> notes,
                std::span<const std::optional<std::size_t>> fixed = {});

/// Where the phrases of `notes` end (LyricStanza::phrases); `measure` is how
/// long a measure lasts.
[[nodiscard]] std::vector<std::size_t> lyricPhrases(std::span<const LyricNote> notes,
                                                    const Fraction& measure);

/// What a line of pasted lyrics is.
enum class LyricTextKind : std::uint8_t {
    Blank,
    Heading, ///< the name of a section: "[Chorus]", "Estribillo:"
    Chords,  ///< chord names over the next line, not sung
    Sung,
};
struct LyricTextLine {
    LyricTextKind kind = LyricTextKind::Blank;
    std::string text{}; ///< without the brackets, a "x2" or the number of a verse

    friend bool operator==(const LyricTextLine&, const LyricTextLine&) = default;
};
[[nodiscard]] std::vector<LyricTextLine> lyricTextLines(std::string_view text);

/// The rule the lyrics of `staff` were parted by, as far as they tell: Hyphens
/// when the rules of Spanish would crowd one in eight of its syllables (the
/// words are not Spanish), otherwise `preferred`.
[[nodiscard]] SyllableRule syllableRuleOf(const Staff& staff, SyllableRule preferred);
/// The rule for lyrics about to be written: Hyphens when one in eight of the
/// words of `text` cannot be Spanish by how it is spelt, otherwise `preferred`.
[[nodiscard]] SyllableRule syllableRuleOf(std::string_view text, SyllableRule preferred);

/// The notes the first syllables of a row are put on, one each.
struct PlacedRow {
    std::size_t row = 0;
    std::vector<std::size_t> notes{};
};

/// Lyrics placed on several lines at once.
struct PouredLyrics {
    Entry entry{};
    std::vector<std::string> left{}; ///< lines the song has no notes for
    std::optional<LyricNote> last{}; ///< the first note of the last line placed
};

/// The sheet of one staff. A stanza sings in each pass of a repeat the verse of
/// that pass, as MIDI export does (ADR-0084); a pass after the second is shown
/// once the one before it sings, and verses no repeat sings come after the
/// last. The rows are the lines written (Syllable::lineEnd) and, where nothing
/// is, the phrases of the music.
///
/// Every edit is one undo step; the caret stays, moved on only when a beat
/// before it is split. An edit that changes nothing has no command. Indexes
/// out of range throw std::out_of_range.
class LyricSheet {
public:
    /// `cuts` are notes that start a row though no line written ends before
    /// them: `place` and `verse` tell which.
    LyricSheet(const Song& song, std::size_t track, std::size_t staff, SyllableRule rule,
               std::span<const LyricNote> cuts = {});

    [[nodiscard]] const std::vector<LyricStanza>& stanzas() const noexcept { return stanzas_; }
    [[nodiscard]] const std::vector<LyricRow>& rows() const noexcept { return rows_; }
    [[nodiscard]] std::span<const LyricNote> notes(std::size_t row) const;
    [[nodiscard]] SyllableRule rule() const noexcept { return rule_; }

    /// The syllables of a row that no note is left for. They are kept on its
    /// last note, so nothing typed is lost.
    [[nodiscard]] std::size_t leftover(std::size_t row) const;
    /// Whether every syllable is where settleSyllables() puts it.
    [[nodiscard]] bool settled(std::size_t row) const;
    /// What the notes of a row sing in the first verse: what is heard where
    /// its own verse is empty.
    [[nodiscard]] LyricLine firstVerse(std::size_t row) const;
    /// The row holding a note of a verse, if any.
    [[nodiscard]] std::optional<std::size_t> rowAt(const LyricBeat& place, std::size_t verse) const;

    /// `text` on the notes of the row. The syllables placed by hand that it
    /// keeps stay on their notes.
    [[nodiscard]] LyricLine typed(std::size_t row, std::string_view text) const;
    /// The row sings `text` as typed() places it ("Set lyrics", "Remove lyrics"
    /// without any).
    [[nodiscard]] Entry type(std::size_t row, std::string_view text, const Caret& caret) const;
    /// Syllable `syllable` goes to note `note` of its row, no further back than
    /// the one before it, which it then shares; those before stay and those
    /// after make room.
    [[nodiscard]] Entry move(std::size_t row, std::size_t syllable, std::size_t note,
                             const Caret& caret) const;
    /// Where move() would leave the syllables of the row.
    [[nodiscard]] std::vector<std::size_t> moved(std::size_t row, std::size_t syllable,
                                                 std::size_t note) const;
    /// Where the syllables of the row go with its first ones on `notes`, one
    /// each and in order.
    [[nodiscard]] std::vector<std::size_t> placed(std::size_t row,
                                                  std::span<const std::size_t> notes) const;
    /// Puts the syllables of several rows where placed() says, as they were
    /// marked by ear, in one step.
    [[nodiscard]] Entry place(std::span<const PlacedRow> rows, const Caret& caret) const;
    /// Every syllable goes where settleSyllables() puts it.
    [[nodiscard]] Entry settle(std::size_t row, const Caret& caret) const;
    /// What follows from syllable `syllable` on goes to the start of the next
    /// row; the last row is cut there.
    [[nodiscard]] Entry pushDown(std::size_t row, std::size_t syllable, const Caret& caret) const;
    /// The line ends before syllable `syllable`, no syllable moving.
    [[nodiscard]] Entry cut(std::size_t row, std::size_t syllable, const Caret& caret) const;
    /// The row and the one before it become one line, no syllable moving.
    [[nodiscard]] Entry join(std::size_t row, const Caret& caret) const;
    /// Whether the syllables left over can go on in the next row: it is of the
    /// same stanza and sings nothing.
    [[nodiscard]] bool canRunOn(std::size_t row) const;
    /// The line goes on over the notes of the next row.
    [[nodiscard]] Entry runOn(std::size_t row, const Caret& caret) const;
    /// The longest note of the row that can be parted becomes two, for a
    /// syllable more; no command when none can.
    [[nodiscard]] Entry splitLongest(std::size_t row, const Caret& caret) const;
    /// The lines of `text` go to the phrases from the start of `row` on: a
    /// heading to the section it names, and each block of lines to one stanza
    /// when it fits there.
    [[nodiscard]] PouredLyrics pour(std::size_t row, std::string_view text,
                                    const Caret& caret) const;
    /// Every line says what it does parted by `rule`.
    [[nodiscard]] Entry part(SyllableRule rule, const Caret& caret) const;
    /// No verse of the staff sings anything.
    [[nodiscard]] Entry clear(const Caret& caret) const;

private:
    [[nodiscard]] LyricLine read(std::span<const LyricNote> notes) const;
    void write(Staff& staff, std::span<const LyricNote> notes, const LyricLine& line) const;
    void markLinesBefore(Staff& staff, std::size_t stanza, std::size_t note) const;
    void put(Staff& staff, std::size_t row, const LyricLine& line) const;
    [[nodiscard]] Entry entry(Staff changed, const Caret& caret, std::string_view name) const;

    std::size_t track_;
    std::size_t staffIndex_;
    SyllableRule rule_;
    Staff staff_;
    std::vector<LyricStanza> stanzas_{};
    std::vector<LyricRow> rows_{};
};

} // namespace ghostnote::core
