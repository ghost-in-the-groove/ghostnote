// SPDX-License-Identifier: AGPL-3.0-or-later
// Every symbol the side panel offers, as one table: what it is called and what
// it does, the words it is found by, who plays it, how it goes on a note, why
// it may not and what it takes the place of (ADR-0477).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/symbol_colours.hpp>

#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::app {

enum class Symbol : std::uint8_t {
    Tie,
    Legato,
    Slide,
    SlideIn,
    SlideOut,
    Slur,
    Bend,
    Vibrato,
    Whammy,
    PalmMute,
    DeadNote,
    LetRing,
    Ghost,
    Harmonic,
    Wah,
    Accent,
    Marcato,
    Staccato,
    Staccatissimo,
    Tenuto,
    Fermata,
    Breath,
    Caesura,
    Dynamic,
    Crescendo,
    Diminuendo,
    Fade,
    Stress,
    PickStroke,
    Strum,
    Arpeggio,
    Rasgueado,
    PickScrape,
    Golpe,
    Tremolo,
    Tap,
    Slap,
    Pop,
    Grace,
    Trill,
    Mordent,
    UpperMordent,
    Turn,
    InvertedTurn,
    Text,
    Lyrics,
    Chord,
    Ottava,
    Pedal,
    Fingering,
    Pluck,
    Measure,
    Section,
    RepeatStart,
    RepeatEnd,
    DoubleBarline,
    Ending,
    Simile,
    Sign,
    Jump,
    MeasureBefore,
    MeasureAfter,
    RemoveMeasure,
    SystemBreak,
    PageBreak,
    KeepWith,
    HiHat,
    Snare,
    Cymbal,
    Sticking,
    Pizzicato,
};
inline constexpr std::size_t kSymbolCount = static_cast<std::size_t>(Symbol::Pizzicato) + 1;

/// Who plays the track: what the panel offers, how it groups it and what it
/// calls it follow from this.
enum class SymbolPlayer : std::uint8_t { Guitar, Bass, Keys, Bowed, Wind, Voice, Drums };
inline constexpr std::size_t kSymbolPlayerCount = static_cast<std::size_t>(SymbolPlayer::Drums) + 1;

/// What a symbol goes on. An action (a dialog, a measure added) is no mark: it
/// has no state and the document, not the catalogue, carries it out.
enum class SymbolScope : std::uint8_t { Note, Beat, Measure, Action };

/// One of the ways to write a symbol. The texts are English sources of the
/// "EffectsPalette" translations.
struct SymbolForm {
    const char* id;
    const char* name;
    const char* does;  ///< what it does, in a sentence
    const char* words; ///< other words it is looked for by
    const char* sign;  ///< how it is drawn small (symbol_table.hpp)
};

struct SymbolEntry {
    Symbol symbol = Symbol::Tie;
    const char* id = "";
    const char* name = "";
    SymbolScope scope = SymbolScope::Note;
    std::span<const SymbolForm> forms{};
    std::size_t usual = 0;                    ///< the form offered first
    std::span<const int> amounts{};           ///< how far it goes, in cents, when it goes anywhere
    int amount = 0;                           ///< the amount offered first
    std::optional<core::NoteEffect> effect{}; ///< the one whose key puts it on
    const char* command = "";                 ///< the window's that does the same (KeyMap)

    [[nodiscard]] std::optional<std::size_t> formNamed(std::string_view form) const noexcept;
};

struct SymbolGroup {
    const char* id;
    const char* shortName; ///< in the index
    const char* name;      ///< over its cards
    std::span<const Symbol> symbols;
};

/// What the panel offers a player.
struct SymbolSet {
    std::span<const SymbolGroup> groups;
    std::span<const char* const> rows; ///< of the view that shows every sign (symbol_table.hpp)
    std::span<const Symbol> rare;      ///< found by looking for them, in no group
    std::span<const Symbol> recent;    ///< shown as used lately until something is
};

[[nodiscard]] const SymbolSet& symbolSet(SymbolPlayer player) noexcept;
/// `symbol` as `player` calls it, with the forms it has for them.
[[nodiscard]] SymbolEntry symbolEntry(Symbol symbol, SymbolPlayer player) noexcept;
[[nodiscard]] std::optional<Symbol> symbolNamed(std::string_view id) noexcept;
/// Whether `player` is offered `symbol`, in a group or, with `rare`, by looking
/// for it.
[[nodiscard]] bool hasSymbol(SymbolPlayer player, Symbol symbol, bool rare = true) noexcept;
/// Who plays `track`, from its kind and its General MIDI program.
[[nodiscard]] SymbolPlayer symbolPlayer(const core::Track& track);
/// `source` in the language of the window.
[[nodiscard]] QString symbolText(const char* source);

/// Whether the form is a palm mute that goes off the strings, or onto them, over
/// several notes (ADR-0523): rampedPalm() puts it on all of them at once.
[[nodiscard]] bool isPalmRamp(Symbol symbol, std::string_view form) noexcept;
[[nodiscard]] core::Entry rampedPalm(const core::Song& song, std::span<const core::Caret> places,
                                     std::string_view form);
/// The symbols drawn as `kind` on the score, those that take one another's
/// place together: what the menu of such a mark offers.
[[nodiscard]] std::vector<std::vector<Symbol>> symbolsOf(notation::SymbolKind kind);

/// The symbols of the note at a caret: which it has, which cannot go on it and
/// why, and the edits that put them on and take them off. Reads the song once,
/// when made; valid while the song does not change.
class CaretSymbols {
public:
    struct Mark {
        std::string_view form{}; ///< empty: the note does not have the symbol
        int amount = 0;          ///< in cents, always up from 0
        explicit operator bool() const noexcept { return !form.empty(); }
        friend bool operator==(const Mark&, const Mark&) = default;
    };

    CaretSymbols(const core::Song& song, const core::Caret& caret, core::LayoutScope scope);

    [[nodiscard]] SymbolPlayer player() const noexcept { return player_; }

    /// The form of `symbol` the note, its beat or its measure has. "custom" is
    /// a curve drawn by hand, on a bend or the whammy bar.
    [[nodiscard]] Mark mark(Symbol symbol) const;

    /// Why `form` of `symbol` cannot go here whatever is taken off first, in a
    /// sentence; empty when it can. What would take the place of another
    /// symbol can.
    [[nodiscard]] QString refusal(Symbol symbol, std::string_view form) const;

    /// What would go to let `form` of `symbol` in: another symbol, or another
    /// form of the same one.
    struct Replaced {
        Symbol symbol;
        std::string_view form;
    };
    [[nodiscard]] std::optional<Replaced> replaced(Symbol symbol, std::string_view form) const;

    /// Puts `form` of `symbol` on, `amount` cents far for those that go
    /// somewhere, taking off what it replaces, as one undo step. A trill goes
    /// as many semitones up as hundreds of cents asked, or to the next step of
    /// the key when none are.
    [[nodiscard]] core::Entry put(Symbol symbol, std::string_view form, int amount = 0) const;
    /// The curve of the bend or the whammy bar on the note, or the one `form`
    /// would put on it. Up from 0 for both: the bar's goes down by as much.
    [[nodiscard]] core::BendCurve curve(Symbol symbol, std::string_view form, int amount) const;
    /// Puts a bend or a whammy bar drawn by hand on, as put() does its forms.
    [[nodiscard]] core::Entry putCurve(Symbol symbol, const core::BendCurve& curve) const;
    /// When the notes of the caret's chord sound.
    struct Spread {
        bool on = false;                        ///< whether the chord is spread at all
        bool lowFirst = true;                   ///< from the low notes to the high ones
        int ticks = 0;                          ///< from the first note to the last, 480 a quarter
        int before = 0;                         ///< the per cent of them before the beat
        int most = 0;                           ///< the ticks there is room for
        std::vector<const core::Note*> notes{}; ///< as the strings lie, the high ones first
    };
    /// How the chord is spread or, when it is not, how `form` of `symbol`, a
    /// strum, an arpeggio or a rasgueado, would do it. Nothing without a chord.
    [[nodiscard]] std::optional<Spread> spread(Symbol symbol, std::string_view form) const;
    /// Spreads the chord in `timing`, as it is or as `form` of `symbol` does.
    [[nodiscard]] core::Entry putSpread(Symbol symbol, std::string_view form,
                                        core::StrumTiming timing) const;
    /// Takes `symbol` off; nothing changes when it is not there.
    [[nodiscard]] core::Entry remove(Symbol symbol) const;

private:
    // A note near the caret's: the one the caret would be on there.
    struct Near {
        core::Caret caret;
        const core::Note* note = nullptr;
        const core::Beat* beat = nullptr;
    };
    struct Clash {
        Symbol symbol;
        core::Caret caret;
        std::string_view form;
    };

    [[nodiscard]] Near neighbour(bool after) const;
    [[nodiscard]] std::vector<Clash> clashes(Symbol symbol) const;
    [[nodiscard]] const core::MeasureHeader& header() const;
    [[nodiscard]] core::Entry change(Symbol symbol, std::string_view form, int amount) const;
    // `edit` once what `symbol` replaces is off.
    [[nodiscard]] core::Entry
    replacing(Symbol symbol, const std::function<core::Entry(const CaretSymbols&)>& edit) const;
    struct StrumWay {
        core::Strum way = core::Strum::None;
        core::StrumStyle style = core::StrumStyle::Brush;
    };
    // The strum of the beat or, without one, the one `form` of `symbol` is.
    [[nodiscard]] StrumWay strumOr(Symbol symbol, std::string_view form) const;
    // Whether the beat's chord is spread in the way of `style`.
    [[nodiscard]] bool strummed(core::StrumStyle style) const;
    // The whammy bar as a curve or as a vibrato, never both.
    [[nodiscard]] core::Entry changeBar(const core::BendCurve& curve, core::Vibrato vibrato) const;
    [[nodiscard]] core::Entry changeMeasure(Symbol symbol, std::string_view form) const;

    const core::Song& song_;
    core::Caret caret_;
    core::LayoutScope scope_;
    SymbolPlayer player_ = SymbolPlayer::Guitar;
    bool fretted_ = false;
    const core::Beat* beat_ = nullptr; // null on the free slot
    const core::Note* note_ = nullptr; // null on a rest or a string without a note
    core::NoteEffects noteEffects_{};
    core::BeatEffects beatEffects_{};
    Near before_{};
    Near after_{};
};

/// Something found by symbolsFound().
struct SymbolFound {
    Symbol symbol = Symbol::Tie;
    std::size_t form = 0;
    int amount = 0; ///< asked for with it ("bend 1/2"), in cents; 0 for none
    double score = 0.0;
    QString by{}; ///< the word it was found by when it is not in its name
};

/// The symbols `text` looks for among those of a player: by name, by sign or
/// letter, by what they do, with a letter wrong and without accents.
class SymbolSearch {
public:
    /// The most it finds.
    static constexpr std::size_t kMost = 24;

    explicit SymbolSearch(SymbolPlayer player);

    /// What the player has, the best first.
    [[nodiscard]] std::vector<SymbolFound> find(const QString& text) const;
    /// What only others have, found by its name: one of each symbol, `most` at
    /// most.
    [[nodiscard]] std::vector<Symbol> foreign(const QString& text, std::size_t most = 3) const;

private:
    struct Indexed {
        Symbol symbol;
        std::size_t form;
        bool usual;
        bool amounts;
        bool drawn; ///< a curve of one's own: after the forms with a name
        QStringList name;
        QStringList words;
        QStringList does;
        /// The first words of the form's name and of the symbol's: looked for by
        /// those, a symbol offers its usual form first.
        QStringList starts{};
    };

    [[nodiscard]] static std::vector<SymbolFound> run(const std::vector<Indexed>& among,
                                                      const QString& text);

    std::vector<Indexed> own_;
    std::vector<Indexed> others_;
};

} // namespace ghostnote::app
