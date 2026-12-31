// SPDX-License-Identifier: AGPL-3.0-or-later
// What the side panel offers each player, and that every symbol it offers goes
// on a note, comes off again and says so.
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/well_formed.hpp>
#include <ghostnote/notation/symbol_note.hpp>

#include "key_map.hpp"
#include "songs_to_edit.hpp"
#include "symbol_catalogue.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

using namespace ghostnote::app;
namespace core = ghostnote::core;
namespace notation = ghostnote::notation;

namespace {

constexpr std::array kPlayers{SymbolPlayer::Guitar, SymbolPlayer::Bass, SymbolPlayer::Keys,
                              SymbolPlayer::Bowed,  SymbolPlayer::Wind, SymbolPlayer::Voice,
                              SymbolPlayer::Drums};
constexpr std::array kPresets{"electric-guitar", "electric-bass", "piano",   "violin",
                              "flute",           "voice",         "drum-kit"};

void make(core::Song& song, core::Entry entry) {
    REQUIRE_FALSE(entry.refused);
    REQUIRE(entry.command);
    entry.command->apply(song);
}

/// Four quarter notes in the first measure, the caret on the third.
struct Played {
    core::Song song;
    core::Caret caret;

    explicit Played(const char* preset, bool chord = false) {
        ScoreDocument score;
        score.newSong(QString::fromUtf8(preset));
        for (int i = 0; score.song() == nullptr && i < 100000; ++i) {
            QCoreApplication::processEvents();
        }
        REQUIRE(score.song() != nullptr);
        song = *score.song();
        const core::Track& track = song.track(0);
        const bool fretted = track.instrument().kind == core::InstrumentKind::Fretted;
        const bool drums = track.instrument().kind == core::InstrumentKind::Percussion;
        for (std::size_t beat = 0; beat < 4; ++beat) {
            caret = {.beat = beat, .string = 2};
            const int fret = 5 + static_cast<int>(beat % 2) * 2;
            make(song, drums     ? core::enterDrum(song, caret, core::Duration{}, 42, false)
                       : fretted ? core::enterFret(song, caret, fret, core::Duration{})
                                 : core::enterPitch(song, caret,
                                                    beat % 2 == 0 ? core::Step::E : core::Step::G,
                                                    core::Duration{}));
            if (chord && fretted) {
                caret.string = 3;
                make(song, core::enterFret(song, caret, fret, core::Duration{}));
            }
        }
        caret = {.beat = 2, .string = 2};
        if (drums) {
            caret = core::enterDrum(song, caret, core::Duration{}, 42, false).caret;
        }
    }

    [[nodiscard]] CaretSymbols symbols() const { return {song, caret, core::LayoutScope::song()}; }
};

std::vector<Symbol> offered(SymbolPlayer player) {
    std::vector<Symbol> all;
    for (const SymbolGroup& group : symbolSet(player).groups) {
        all.insert(all.end(), group.symbols.begin(), group.symbols.end());
    }
    const auto rare = symbolSet(player).rare;
    all.insert(all.end(), rare.begin(), rare.end());
    return all;
}

} // namespace

TEST_CASE("symbol catalogue: each player is offered their own symbols, once each") {
    for (const SymbolPlayer player : kPlayers) {
        const std::vector<Symbol> all = offered(player);
        const std::set<Symbol> once(all.begin(), all.end());
        CHECK(once.size() == all.size());
        for (const Symbol symbol : all) {
            const SymbolEntry entry = symbolEntry(symbol, player);
            INFO(entry.id);
            REQUIRE_FALSE(entry.forms.empty());
            CHECK(entry.usual < entry.forms.size());
            CHECK(symbolNamed(entry.id) == symbol);
            const QString command = QString::fromLatin1(entry.command);
            CHECK((command.isEmpty() || !KeyMap::defaultKeys(command).isEmpty()));
            std::set<std::string> ids;
            for (const SymbolForm& form : entry.forms) {
                CHECK(ids.insert(form.id).second);
                CHECK(std::string_view(form.name).size() > 0);
                CHECK(std::string_view(form.sign).size() > 0);
            }
        }
    }
    CHECK_FALSE(hasSymbol(SymbolPlayer::Drums, Symbol::Bend));
    CHECK_FALSE(hasSymbol(SymbolPlayer::Keys, Symbol::PalmMute));
    CHECK_FALSE(hasSymbol(SymbolPlayer::Voice, Symbol::Strum));
    CHECK(hasSymbol(SymbolPlayer::Guitar, Symbol::Bend, false));
    CHECK(hasSymbol(SymbolPlayer::Drums, Symbol::HiHat, false));
    CHECK_FALSE(hasSymbol(SymbolPlayer::Guitar, Symbol::HiHat));
}

TEST_CASE("symbol catalogue: who plays a track follows its instrument") {
    for (std::size_t i = 0; i < kPresets.size(); ++i) {
        INFO(kPresets[i]);
        CHECK(Played(kPresets[i]).symbols().player() == kPlayers[i]);
    }
}

TEST_CASE("symbol catalogue: every symbol goes on, comes off and can be undone") {
    const std::size_t at = GENERATE(range(std::size_t{0}, std::size_t{7}));
    const bool chord = GENERATE(false, true);
    const Played played(kPresets[at], chord);
    REQUIRE(core::malformation(played.song) == std::nullopt);
    int put = 0;
    for (const Symbol symbol : offered(kPlayers[at])) {
        const SymbolEntry entry = symbolEntry(symbol, kPlayers[at]);
        if (entry.scope == SymbolScope::Action) {
            continue;
        }
        const CaretSymbols before = played.symbols();
        for (const SymbolForm& form : entry.forms) {
            INFO(kPresets[at] << (chord ? " chord " : " note ") << entry.id << " " << form.id);
            if (isPalmRamp(symbol, form.id)) {
                continue; // over several notes: test_symbol_panel.cpp
            }
            if (const QString why = before.refusal(symbol, form.id); !why.isEmpty()) {
                CHECK(why.endsWith(u'.'));
                continue;
            }
            if (before.mark(symbol).form == form.id) {
                continue;
            }
            core::Song song = played.song;
            core::Entry on = before.put(symbol, form.id, entry.amount);
            CHECK_FALSE(on.refused);
            CHECK(on.command != nullptr);
            if (!on.command) {
                continue;
            }
            ++put;
            on.command->apply(song);
            CHECK(core::malformation(song) == std::nullopt);
            const CaretSymbols after(song, on.caret, core::LayoutScope::song());
            CHECK(after.mark(symbol).form == form.id);
            if (entry.amount > 0 && std::string_view(form.id) != "custom" &&
                !std::string_view(form.id).starts_with("vibrato")) {
                CHECK(after.mark(symbol).amount == entry.amount);
            }
            if (symbol != Symbol::Dynamic && !before.mark(symbol)) {
                core::Song without = song;
                core::Entry off = after.remove(symbol);
                CHECK(off.command != nullptr);
                if (off.command) {
                    off.command->apply(without);
                    CHECK(core::malformation(without) == std::nullopt);
                    CHECK_FALSE(
                        CaretSymbols(without, off.caret, core::LayoutScope::song()).mark(symbol));
                }
            }
            on.command->revert(song);
            CHECK(song == played.song);
        }
    }
    CHECK(put > 20);
}

TEST_CASE("symbol catalogue: every mark of the score has symbols, and they are drawn as it") {
    Played played("electric-guitar", true);
    // The third note as the second, which is what a tie needs.
    make(played.song, core::enterFret(played.song, played.caret, 7, core::Duration{}));
    for (const notation::SymbolKind kind : notation::kSymbolKinds) {
        INFO(notation::symbolName(kind));
        int put = 0;
        for (const std::vector<Symbol>& together : symbolsOf(kind)) {
            for (const Symbol symbol : together) {
                const SymbolEntry entry = symbolEntry(symbol, SymbolPlayer::Guitar);
                const char* const form = entry.forms[entry.usual].id;
                INFO(entry.id);
                if (!played.symbols().refusal(symbol, form).isEmpty()) {
                    continue;
                }
                core::Song song = played.song;
                make(song, played.symbols().put(symbol, form, entry.amount));
                CHECK(notation::carries(core::noteEffectsAt(song, played.caret),
                                        core::beatEffectsAt(song, played.caret), kind));
                ++put;
            }
        }
        CHECK(put > 0);
    }
}

TEST_CASE("symbol catalogue: what cannot be together takes the other's place, and says which") {
    Played played("electric-guitar");
    make(played.song, played.symbols().put(Symbol::Bend, "bend", 200));
    const CaretSymbols bent = played.symbols();
    CHECK(bent.mark(Symbol::Bend).amount == 200);
    CHECK(bent.refusal(Symbol::Slide, "legato").isEmpty());
    // A bent note may slide on to the next: both stay.
    CHECK_FALSE(bent.replaced(Symbol::Slide, "legato"));
    make(played.song, bent.put(Symbol::Slide, "legato"));
    CHECK(played.symbols().mark(Symbol::Bend));
    CHECK(played.symbols().mark(Symbol::Slide));

    // Two ornaments would not.
    const auto on = [](Symbol symbol) {
        return symbolEntry(symbol, SymbolPlayer::Guitar).forms.front().id;
    };
    make(played.song, played.symbols().put(Symbol::Trill, on(Symbol::Trill), 0));
    const auto gone = played.symbols().replaced(Symbol::Mordent, on(Symbol::Mordent));
    REQUIRE(gone);
    CHECK(gone->symbol == Symbol::Trill);
    make(played.song, played.symbols().put(Symbol::Mordent, on(Symbol::Mordent), 0));
    CHECK_FALSE(played.symbols().mark(Symbol::Trill));
    CHECK(played.symbols().mark(Symbol::Mordent));

    // Another form of the same symbol is what goes, too.
    const auto other = played.symbols().replaced(Symbol::Slide, "shift");
    REQUIRE(other);
    CHECK(other->symbol == Symbol::Slide);
}

TEST_CASE("symbol catalogue: a chord is spread one way at a time, for as long as it is told") {
    Played played("electric-guitar", true);
    const auto shown = played.symbols().spread(Symbol::Arpeggio, "up");
    REQUIRE(shown);
    CHECK_FALSE(shown->on);
    CHECK(shown->lowFirst);
    CHECK(shown->ticks == 240); // an arpeggio's own, all the quarter note has room for
    CHECK(shown->most == 240);
    REQUIRE(shown->notes.size() == 2);
    CHECK(shown->notes.front()->position->string == 2);

    make(played.song,
         played.symbols().putSpread(Symbol::Arpeggio, "down", {.ticks = 60, .before = 100}));
    CHECK(played.symbols().mark(Symbol::Arpeggio).form == "down");
    CHECK_FALSE(played.symbols().mark(Symbol::Strum));
    CHECK(core::malformation(played.song) == std::nullopt);

    // Another way keeps when the strings sound, and takes the other's place.
    const auto gone = played.symbols().replaced(Symbol::Strum, "down");
    REQUIRE(gone);
    CHECK(gone->symbol == Symbol::Arpeggio);
    make(played.song, played.symbols().put(Symbol::Strum, "down"));
    const auto strummed = played.symbols().spread(Symbol::Strum, "down");
    REQUIRE(strummed);
    CHECK(strummed->on);
    CHECK(strummed->lowFirst);
    CHECK(strummed->ticks == 60);
    CHECK(strummed->before == 100);
    CHECK_FALSE(played.symbols().mark(Symbol::Arpeggio));

    make(played.song, played.symbols().put(Symbol::Rasgueado, "up"));
    CHECK(played.symbols().mark(Symbol::Rasgueado).form == "up");
    make(played.song, played.symbols().put(Symbol::Rasgueado, "down"));
    CHECK(played.symbols().mark(Symbol::Rasgueado).form == "down");
    make(played.song, played.symbols().remove(Symbol::Rasgueado));
    CHECK(played.symbols().spread(Symbol::Strum, "down")->ticks < 30); // a brush by itself: quick
    CHECK_FALSE(Played("electric-guitar").symbols().spread(Symbol::Strum, "down"));
}

TEST_CASE("symbol catalogue: the whammy bar is a curve or a vibrato, a roll counted or not") {
    Played played("electric-guitar");
    make(played.song, played.symbols().put(Symbol::Whammy, "dive", 300));
    make(played.song, played.symbols().put(Symbol::Whammy, "vibrato"));
    CHECK(played.symbols().mark(Symbol::Whammy).form == "vibrato");
    CHECK(core::beatEffectsAt(played.song, played.caret).barVibrato == core::Vibrato::Wide);
    make(played.song, played.symbols().put(Symbol::Whammy, "vibrato-slight"));
    CHECK(played.symbols().mark(Symbol::Whammy).form == "vibrato-slight");
    CHECK(core::beatEffectsAt(played.song, played.caret).barVibrato == core::Vibrato::Slight);
    CHECK(core::beatEffectsAt(played.song, played.caret).whammyBar.isEmpty());
    make(played.song, played.symbols().put(Symbol::Whammy, "dip", 200));
    CHECK(core::beatEffectsAt(played.song, played.caret).barVibrato == core::Vibrato::None);
    // The edge of the pick on the string: nothing else moves it.
    make(played.song, played.symbols().put(Symbol::PickScrape, "down"));
    CHECK_FALSE(played.symbols().mark(Symbol::Whammy));
    make(played.song, played.symbols().put(Symbol::Bend, "bend", 200));
    CHECK_FALSE(played.symbols().mark(Symbol::PickScrape));

    Played drums("drum-kit");
    make(drums.song, drums.symbols().put(Symbol::Tremolo, "16"));
    make(drums.song, drums.symbols().put(Symbol::Tremolo, "buzz"));
    CHECK(drums.symbols().mark(Symbol::Tremolo).form == "buzz");
    CHECK_FALSE(core::beatEffectsAt(drums.song, drums.caret).tremoloPicking);
    make(drums.song, drums.symbols().put(Symbol::Tremolo, "8"));
    CHECK_FALSE(core::beatEffectsAt(drums.song, drums.caret).buzzRoll);
}

TEST_CASE("symbol catalogue: a rest takes what a beat takes and refuses what a note does") {
    Played played("electric-guitar");
    played.caret = {.measure = 1, .beat = 0, .string = 2};
    const CaretSymbols empty = played.symbols();
    CHECK_FALSE(empty.refusal(Symbol::Bend, "bend").isEmpty());
    CHECK_FALSE(empty.refusal(Symbol::Vibrato, "slight").isEmpty());
    CHECK(empty
              .refusal(Symbol::RepeatStart,
                       symbolEntry(Symbol::RepeatStart, SymbolPlayer::Guitar).forms.front().id)
              .isEmpty());
}

TEST_CASE("symbol catalogue: symbols are found by name, sign, use and with a slip") {
    const SymbolSearch guitar(SymbolPlayer::Guitar);
    const auto first = [&](const char* text) {
        const auto found = guitar.find(QString::fromUtf8(text));
        INFO(text);
        REQUIRE_FALSE(found.empty());
        return found.front();
    };
    CHECK(first("bend").symbol == Symbol::Bend);
    CHECK(first("P.M.").symbol == Symbol::PalmMute);
    CHECK(first("palm mute").symbol == Symbol::PalmMute);
    CHECK(first("vibarto").symbol == Symbol::Vibrato);
    CHECK(first("vibrto").symbol == Symbol::Vibrato);
    // A slip is looked for only when nothing is written so.
    CHECK(std::ranges::all_of(guitar.find(QStringLiteral("bend")), [](const SymbolFound& found) {
        return found.by != QStringLiteral("end");
    }));
    // The forms with a name before the curve of one's own, called "Whammy bar of
    // your own".
    const SymbolFound whammy = first("whammy");
    CHECK(whammy.symbol == Symbol::Whammy);
    CHECK(whammy.form == symbolEntry(Symbol::Whammy, SymbolPlayer::Guitar).usual);
    CHECK(first("tr").symbol == Symbol::Trill);
    CHECK(first("mf").symbol == Symbol::Dynamic);
    CHECK(first("bend 1/2").amount == 100);
    CHECK(first("bend 1 1/2").amount == 300);
    CHECK(guitar.find(QStringLiteral("xyzzy")).empty());
    CHECK(guitar.find(QStringLiteral("  ")).empty());

    const SymbolSearch drums(SymbolPlayer::Drums);
    CHECK(std::ranges::none_of(drums.find(QStringLiteral("bend")), [](const SymbolFound& found) {
        return found.symbol == Symbol::Bend;
    }));
    CHECK(std::ranges::contains(drums.foreign(QStringLiteral("bend")), Symbol::Bend));
    CHECK(guitar.foreign(QStringLiteral("bend")).empty());
}
