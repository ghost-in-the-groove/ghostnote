// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/microphone_input.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/tuning.hpp>

#include "score_document.hpp"
#include "translations.hpp"
#include "tuner_controller.hpp"
#include <QLocale>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <set>
#include <string_view>

namespace {

using namespace ghostnote::app;
using ghostnote::core::Tuning;

} // namespace

TEST_CASE("Every core edit name has a unique app translation entry", "[app][translations]") {
    const auto edits = editNameTranslations();
    std::set<std::string_view> seen;
    for (const Translation& entry : edits) {
        CHECK_FALSE(entry.key.empty());
        REQUIRE(entry.text != nullptr);
        CHECK(*entry.text != '\0');
        CHECK(seen.insert(entry.key).second);
    }

    const auto coreNames = ghostnote::core::edit_names::coreEditNames();
    CHECK_FALSE(coreNames.empty());
    for (const std::string_view name : coreNames) {
        INFO("edit name: " << name);
        CHECK(hasEditNameTranslation(name));
        CHECK_FALSE(translateEditName(name).isEmpty());
    }
}

TEST_CASE("Tuning preset translations match ScoreDocument and TunerController",
          "[app][translations]") {
    const auto entries = tuningPresetTranslations();
    std::set<std::string_view> seen;
    for (const Translation& entry : entries) {
        CHECK_FALSE(entry.key.empty());
        REQUIRE(entry.text != nullptr);
        CHECK(*entry.text != '\0');
        CHECK(seen.insert(entry.key).second);
    }

    const auto presets = Tuning::presetNames();
    REQUIRE_FALSE(presets.empty());
    for (const std::string_view preset : presets) {
        INFO("tuning preset: " << preset);
        CHECK(hasTuningPresetTranslation(preset));
        CHECK_FALSE(translateTuningPreset(preset).isEmpty());
    }

    TunerController tuner([] { return std::unique_ptr<ghostnote::audio::MicrophoneSource>{}; });
    const QStringList tunerLabels = tuner.tuningLabels();
    REQUIRE(tunerLabels.size() == static_cast<qsizetype>(presets.size()) + 1);
    CHECK(tunerLabels.first() == QStringLiteral("Chromatic"));

    const QVariantList docPresets = ScoreDocument::tuningPresets();
    REQUIRE(docPresets.size() == static_cast<qsizetype>(presets.size()));

    for (std::size_t i = 0; i < presets.size(); ++i) {
        const QString expected = translateTuningPreset(presets[i]);
        const qsizetype qIdx = static_cast<qsizetype>(i);
        CHECK(tunerLabels.at(qIdx + 1) == expected);
        CHECK(docPresets.at(qIdx).toMap().value(QStringLiteral("name")).toString() == expected);
    }
}

TEST_CASE("Qt's own texts follow the language of the interface", "[app][translations]") {
    using ghostnote::app::interfaceLocale;
    const QLocale spain(QLocale::Spanish, QLocale::Spain);
    const QLocale mexico(QLocale::Spanish, QLocale::Mexico);

    // The system's own locale while the interface speaks its language.
    CHECK(interfaceLocale(QStringLiteral("es"), mexico) == mexico);
    CHECK(interfaceLocale(QStringLiteral("en"), QLocale::c()) == QLocale::c());
    // Else the interface's language, asked for or the one fallen back to.
    CHECK(interfaceLocale(QStringLiteral("en"), spain).language() == QLocale::English);
    CHECK(interfaceLocale(QStringLiteral("en"), QLocale(QLocale::French, QLocale::France))
              .language() == QLocale::English);
    CHECK(interfaceLocale(QStringLiteral("es"), QLocale(QLocale::English, QLocale::UnitedStates))
              .language() == QLocale::Spanish);
}
