// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/microphone_input.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/loss.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/loss.hpp>

#include "failure_text.hpp"
#include "score_document.hpp"
#include "translations.hpp"
#include "tuner_controller.hpp"
#include <QCoreApplication>
#include <QLocale>
#include <QStringList>
#include <QTranslator>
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

TEST_CASE("Every phrase a file's losses are worded with is listed for translation",
          "[app][translations]") {
    std::set<std::string_view> listed;
    for (const char* text : lossTranslations()) {
        CHECK(listed.insert(text).second);
    }
    for (const std::string_view phrase : ghostnote::io::kLossPhrases) {
        INFO("loss phrase: " << phrase);
        CHECK(listed.contains(phrase));
    }
    using namespace ghostnote::core;
    for (const std::string_view phrase :
         {kLossTimes, kLossInMeasure, kLossFirstInMeasure, kLossOnLine, kLossFirstOnLine,
          kLossInTrack, kLossFirstInTrack}) {
        INFO("place: " << phrase);
        CHECK(listed.contains(phrase));
    }
}

TEST_CASE("A loss is worded in the window's language, its names as they are",
          "[app][translations]") {
    using ghostnote::core::Loss;
    using ghostnote::core::LossPlace;
    const Loss value{.what = "effect {} dropped", .args = {"A01"}};
    const Loss counted{
        .who = "Lead", .what = "bends dropped", .first = LossPlace::atMeasure(1), .count = 3};
    const Loss ofTrack{.what = "track has no end-of-track event", .first = LossPlace::atTrack(0)};
    const Loss bus{.what = "{} effects dropped", .args = {"delay"}};

    CHECK(lossText(value) == QStringLiteral("effect A01 dropped"));
    CHECK(lossText(counted) == QStringLiteral("Lead: bends dropped (3 times, first in measure 2)"));
    CHECK(lossText(ofTrack) == QStringLiteral("track has no end-of-track event (track 1)"));
    CHECK(lossText(bus) == QStringLiteral("delay effects dropped"));

    class Spanish : public QTranslator {
        [[nodiscard]] QString translate(const char* context, const char* source,
                                        const char* /*disambiguation*/, int /*n*/) const override {
            if (std::string_view(context) != "ghostnote::app::Losses") {
                return {};
            }
            const std::string_view text(source);
            if (text == "effect {} dropped") {
                return QStringLiteral("efecto {} descartado");
            }
            if (text == "bends dropped") {
                return QStringLiteral("bends descartados");
            }
            if (text == "track has no end-of-track event") {
                return QStringLiteral("la pista no tiene evento de fin");
            }
            if (text == " ({} times, first in measure {})") {
                return QString::fromUtf8(" ({} veces, la primera en el compás {})");
            }
            if (text == " (track {})") {
                return QStringLiteral(" (pista {})");
            }
            if (text == "{} effects dropped") {
                return QStringLiteral("efectos de {} descartados");
            }
            if (text == "delay") {
                return QStringLiteral("retardo");
            }
            return {};
        }
        [[nodiscard]] bool isEmpty() const override { return false; }
    };
    Spanish spanish;
    REQUIRE(QCoreApplication::installTranslator(&spanish));
    CHECK(lossText(value) == QStringLiteral("efecto A01 descartado"));
    CHECK(lossText(counted) ==
          QString::fromUtf8("Lead: bends descartados (3 veces, la primera en el compás 2)"));
    CHECK(lossText(ofTrack) == QStringLiteral("la pista no tiene evento de fin (pista 1)"));
    CHECK(lossText(bus) == QStringLiteral("efectos de retardo descartados"));
    QCoreApplication::removeTranslator(&spanish);
}
