// SPDX-License-Identifier: AGPL-3.0-or-later
// What the frame of the effects needs of an editor, whatever holds the effects
// (ADR-0441): checked against a list of effects kept in memory, with no song
// and no chain. The open view, a knob heard while it turns and written once
// let go, a macro, a reset, the switch, and the current card and open view
// staying on their effects when others come and go.
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/parameter_text.hpp>

#include "effect_editor.hpp"
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::EffectEditor;
using ghostnote::core::Effect;
using ghostnote::core::EffectId;
using ghostnote::core::EffectKind;
using CompressorP = ghostnote::core::CompressorParameter;

// A list of effects that is not a chain: every write changes the list at once
// and tells the base, as an editor over a song does after an edit.
class ListOfEffects : public EffectEditor {
public:
    struct Heard {
        EffectId id;
        std::size_t parameter;
        double value;
    };

    std::vector<Effect> effects;
    std::vector<Heard> heard;
    int writes = 0;
    int resets = 0;
    std::vector<std::size_t> lastResetPlaces;
    std::optional<std::size_t> part;
    bool silent = false; ///< hearValue() hands nothing over

    /// Puts an effect of `kind` at `at` (the end for -1) with identifier `id`.
    void put(EffectKind kind, EffectId id, int at = -1) {
        Effect effect = Effect::of(kind);
        effect.id = id;
        effects.insert(at < 0 ? effects.end() : effects.begin() + at, std::move(effect));
        refresh();
    }
    void take(EffectId id) {
        std::erase_if(effects, [id](const Effect& e) { return e.id == id; });
        refresh();
    }
    void refresh() {
        std::vector<Row> rows;
        for (const Effect& effect : effects) {
            rows.push_back(rowOf(effect));
        }
        showRows(std::move(rows), false);
    }
    [[nodiscard]] Effect* find(EffectId id) {
        const auto found = std::ranges::find(effects, id, &Effect::id);
        return found == effects.end() ? nullptr : &*found;
    }

protected:
    [[nodiscard]] const Effect* effectWithId(EffectId id) const override {
        const auto found = std::ranges::find(effects, id, &Effect::id);
        return found == effects.end() ? nullptr : &*found;
    }
    bool writeValue(EffectId id, std::size_t parameter, double value) override {
        Effect* effect = find(id);
        if (effect == nullptr || effect->values[parameter] == value) {
            return false;
        }
        effect->values[parameter] = value;
        ++writes;
        refresh();
        return true;
    }
    bool writeBypass(EffectId id, bool bypassed) override {
        Effect* effect = find(id);
        if (effect == nullptr || effect->bypassed == bypassed) {
            return false;
        }
        effect->bypassed = bypassed;
        ++writes;
        refresh();
        return true;
    }
    bool writeReset(EffectId id, std::span<const std::size_t> places,
                    std::span<const double> /*to*/) override {
        Effect* effect = find(id);
        if (effect == nullptr) {
            return false;
        }
        ++resets;
        lastResetPlaces.assign(places.begin(), places.end());
        const Effect defaults = Effect::of(effect->kind);
        for (std::size_t p = 0; p < effect->values.size(); ++p) {
            if (places.empty() || std::ranges::find(places, p) != places.end()) {
                effect->values[p] = defaults.values[p];
            }
        }
        refresh();
        return true;
    }
    bool writeMacro(EffectId id, std::size_t macro, double position) override {
        Effect* effect = find(id);
        if (effect == nullptr) {
            return false;
        }
        const auto table = ghostnote::core::effectMacros(effect->kind);
        const ghostnote::core::MacroValues set =
            ghostnote::core::macroValues(*effect, table[macro], position);
        for (const ghostnote::core::ParameterValue& one : set.span()) {
            effect->values[one.parameter] = one.value;
        }
        ++writes;
        refresh();
        return true;
    }
    bool hearValue(EffectId id, std::size_t parameter, double value) override {
        if (silent) {
            return false;
        }
        heard.push_back({id, parameter, value});
        return true;
    }
    void hearPart(EffectId id, std::optional<std::size_t> alone) override {
        static_cast<void>(id);
        part = alone;
    }
    [[nodiscard]] ghostnote::core::ValueReading valueReading() const override {
        return {.secondsPerWhole = 4.0};
    }
};

// Counts the times a signal is emitted (QtTest's spy is not linked).
struct Count {
    int n = 0;
    template <typename Sender, typename Signal>
    Count(Sender* sender, Signal signal) {
        QObject::connect(sender, signal, sender, [this] { ++n; });
    }
    [[nodiscard]] int count() const { return n; }
};

} // namespace

TEST_CASE("Effect editor: rows follow the effects and the current card stays on its effect",
          "[effect-editor]") {
    ListOfEffects list;
    list.put(EffectKind::Equalizer, 10);
    list.put(EffectKind::Compressor, 11);
    REQUIRE(list.count() == 2);
    CHECK(list.data(list.index(1), EffectEditor::KindRole).toString() ==
          QStringLiteral("compressor"));
    CHECK(list.data(list.index(1), EffectEditor::EffectIdRole).toInt() == 11);

    list.setCurrent(1);
    CHECK(list.currentId() == 11);
    Count inserted(&list, &QAbstractItemModel::rowsInserted);
    list.put(EffectKind::Reverb, 12, 0);
    CHECK(inserted.count() == 1);
    // The card chosen stays on its effect, though it is the second now.
    CHECK(list.current() == 2);
    CHECK(list.currentId() == 11);

    list.setBypassed(2, true);
    CHECK(list.currentBypassed());
    CHECK(list.data(list.index(2), EffectEditor::BypassedRole).toBool());
    list.setBypassed(2, false);
    CHECK_FALSE(list.currentBypassed());
}

TEST_CASE("Effect editor: the open view follows its effect", "[effect-editor]") {
    ListOfEffects list;
    list.put(EffectKind::Equalizer, 10);
    list.put(EffectKind::Compressor, 11);
    Count opened(&list, &EffectEditor::openChanged);
    Count view(&list, &EffectEditor::viewChanged);
    list.setOpenId(11);
    CHECK(opened.count() >= 1);
    CHECK(view.count() == 1);
    CHECK(list.open() == 1);
    CHECK(list.openKind() == QStringLiteral("compressor"));
    CHECK(list.openSections().size() >= 1);
    CHECK(list.openValues().size() ==
          static_cast<qsizetype>(ghostnote::core::effectParameters(EffectKind::Compressor).size()));

    // An effect put before it moves its row, not its view.
    list.put(EffectKind::Reverb, 12, 0);
    CHECK(list.open() == 2);
    CHECK(list.openKind() == QStringLiteral("compressor"));

    // A value changed reaches the view's values.
    Count values(&list, &EffectEditor::openValuesChanged);
    list.commit(static_cast<int>(CompressorP::kThreshold), -30.0);
    CHECK(values.count() == 1);
    CHECK(list.openValues().at(static_cast<qsizetype>(CompressorP::kThreshold)).toDouble() ==
          Approx(-30.0));
    CHECK_FALSE(list.openAtDefaults());

    // Its effect taken out closes the view.
    list.take(11);
    CHECK(list.openId() == 0);
    CHECK(list.open() == -1);
    CHECK(list.openKind().isEmpty());
    CHECK(view.count() == 2);
}

TEST_CASE("Effect editor: a knob is heard while it turns and written once let go",
          "[effect-editor]") {
    ListOfEffects list;
    list.put(EffectKind::Compressor, 7);
    list.setOpenId(7);
    const int threshold = static_cast<int>(CompressorP::kThreshold);

    CHECK(list.preview(threshold, -20.0));
    REQUIRE(list.heard.size() == 1);
    CHECK(list.heard.back().id == 7);
    CHECK(list.heard.back().parameter == CompressorP::kThreshold);
    CHECK(list.heard.back().value == Approx(-20.0));
    // Held to what the parameter allows.
    CHECK(list.preview(threshold, -500.0));
    CHECK(list.heard.back().value >= -60.0);
    CHECK(list.writes == 0);

    list.commit(threshold, -20.0);
    CHECK(list.writes == 1);
    CHECK(list.find(7)->values[CompressorP::kThreshold] == Approx(-20.0));

    // Let go where it began: nothing is written, the song's value is heard again.
    list.heard.clear();
    list.commit(threshold, -20.0);
    CHECK(list.writes == 1);
    REQUIRE(list.heard.size() == 1);
    CHECK(list.heard.back().value == Approx(-20.0));

    // A drag given up, or a parameter the kind lacks.
    list.heard.clear();
    list.endPreview(threshold);
    CHECK(list.heard.size() == 1);
    CHECK_FALSE(list.preview(99, 1.0));
    list.commit(99, 1.0);
    CHECK(list.writes == 1);

    // Where nothing hears, a preview says so.
    list.silent = true;
    CHECK_FALSE(list.preview(threshold, -10.0));
}

TEST_CASE("Effect editor: a value is written, read and placed along its knob", "[effect-editor]") {
    ListOfEffects list;
    list.put(EffectKind::Compressor, 7);
    list.setOpenId(7);
    const int threshold = static_cast<int>(CompressorP::kThreshold);
    CHECK(list.formatValue(threshold, -18.0).contains(QStringLiteral("18")));
    CHECK(list.parseValue(threshold, QStringLiteral("-12")) == Approx(-12.0));
    CHECK(std::isnan(list.parseValue(threshold, QStringLiteral("loud"))));
    const double share = list.share(threshold, -30.0);
    CHECK(share > 0.0);
    CHECK(share < 1.0);
    CHECK(list.valueAt(threshold, share) == Approx(-30.0));
    CHECK(list.formatValue(99, 1.0).isEmpty());
    CHECK(std::isnan(list.parseValue(99, QStringLiteral("1"))));
}

TEST_CASE("Effect editor: a macro is previewed, written and lights what it moves",
          "[effect-editor]") {
    ListOfEffects list;
    list.put(EffectKind::Compressor, 7);
    const auto table = ghostnote::core::effectMacros(EffectKind::Compressor);
    REQUIRE_FALSE(table.empty());
    const QVariantList macros = list.data(list.index(0), EffectEditor::MacrosRole).toList();
    REQUIRE_FALSE(macros.isEmpty());
    const QVariantMap first = macros.front().toMap();
    const int macro = first.value(QStringLiteral("macroPlace")).toInt();
    CHECK(first.value(QStringLiteral("effectId")).toInt() == 7);

    CHECK_FALSE(list.macroText(7, macro, 0.5).isEmpty());
    CHECK(list.macroText(8, macro, 0.5).isEmpty());

    CHECK(list.previewMacro(7, macro, 0.9));
    CHECK_FALSE(list.heard.empty());
    CHECK(list.writes == 0);

    list.heard.clear();
    list.endMacroPreview(7, macro);
    CHECK_FALSE(list.heard.empty()); // the song's values again

    // A macro let go where it began writes nothing.
    const double at = first.value(QStringLiteral("position")).toDouble();
    list.commitMacro(7, macro, at);
    CHECK(list.writes == 0);
    list.commitMacro(7, macro, at < 0.5 ? 0.9 : 0.1);
    CHECK(list.writes == 1);

    // The lights are the open effect's, and go out with the pointer.
    list.setOpenId(7);
    Count lit(&list, &EffectEditor::litChanged);
    list.lightMacro(7, macro);
    CHECK_FALSE(list.lit().isEmpty());
    list.lightMacro(7, -1);
    CHECK(list.lit().isEmpty());
    CHECK(lit.count() == 2);
    list.lightMacro(8, macro);
    CHECK(list.lit().isEmpty());
}

TEST_CASE("Effect editor: a reset puts back every value, or those of a section",
          "[effect-editor]") {
    ListOfEffects list;
    list.put(EffectKind::Compressor, 7);
    list.setOpenId(7);
    list.commit(static_cast<int>(CompressorP::kThreshold), -40.0);
    list.commit(static_cast<int>(CompressorP::kAttack), 100.0);
    REQUIRE_FALSE(list.openAtDefaults());

    const QVariantList sections = list.openSections();
    REQUIRE_FALSE(sections.isEmpty());
    int section = -1;
    for (int s = 0; s < sections.size(); ++s) {
        for (const QVariant& parameter :
             sections[s].toMap().value(QStringLiteral("parameters")).toList()) {
            if (parameter.toMap().value(QStringLiteral("place")).toInt() ==
                static_cast<int>(CompressorP::kThreshold)) {
                section = s;
            }
        }
    }
    REQUIRE(section >= 0);
    CHECK_FALSE(list.sectionAtDefaults(section));
    list.resetSection(section);
    CHECK(list.resets == 1);
    CHECK_FALSE(list.lastResetPlaces.empty());
    CHECK(list.sectionAtDefaults(section));
    CHECK(list.find(7)->values[CompressorP::kThreshold] ==
          Approx(ghostnote::core::effectParameters(EffectKind::Compressor)[0].initial));

    list.resetOpen();
    CHECK(list.resets == 2);
    CHECK(list.lastResetPlaces.empty());
    CHECK(list.openAtDefaults());
}

TEST_CASE("Effect editor: the switch, a value by name and a part heard alone", "[effect-editor]") {
    ListOfEffects list;
    list.put(EffectKind::Compressor, 7);
    list.setOpenId(7);
    list.setOpenBypassed(true);
    CHECK(list.openBypassed());
    CHECK(list.find(7)->bypassed);
    list.setOpenBypassed(false);
    CHECK_FALSE(list.openBypassed());

    list.setValue(0, QStringLiteral("threshold"), -33.0);
    CHECK(list.find(7)->values[CompressorP::kThreshold] == Approx(-33.0));
    list.setValue(0, QStringLiteral("no such parameter"), 1.0);
    list.setValue(5, QStringLiteral("threshold"), -1.0);
    CHECK(list.writes == 3);

    list.soloOpen(2);
    CHECK(list.part == std::optional<std::size_t>(2));
    list.soloOpen(std::nullopt);
    CHECK_FALSE(list.part.has_value());
    // A chain's edit has no shape here: nothing changes.
    CHECK_FALSE(list.editOpen({}));
}
