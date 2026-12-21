// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_catalogue.hpp"

#include <ghostnote/core/tuning.hpp>

#include "command_search.hpp"
#include "general_midi.hpp"
#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr char kContext[] = "ghostnote::app::InstrumentCatalogue";

struct LabelEntry {
    std::string_view id;
    const char* text;
};

struct AliasText {
    const char* text;
    const char* disambiguation;
};

struct AliasEntry {
    std::string_view id;
    AliasText aliases;
};

constexpr std::array<const char*, 9> kFamilyLabels{
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Guitars"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Basses"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Keyboards"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Percussion"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Strings"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Winds"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Brass"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Voices"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Other instruments"),
};

constexpr std::array kPresetNames{
    LabelEntry{"electric-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Electric guitar")},
    LabelEntry{"distortion-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Distortion guitar")},
    LabelEntry{"acoustic-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Acoustic guitar")},
    LabelEntry{"classical-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Classical guitar")},
    LabelEntry{"seven-string-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "7-string guitar")},
    LabelEntry{"eight-string-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "8-string guitar")},
    LabelEntry{"electric-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Electric bass")},
    LabelEntry{"five-string-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "5-string bass")},
    LabelEntry{"six-string-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "6-string bass")},
    LabelEntry{"fretless-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Fretless bass")},
    LabelEntry{"piano", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Piano")},
    LabelEntry{"electric-piano",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Electric piano")},
    LabelEntry{"organ", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Organ")},
    LabelEntry{"drum-kit", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Drums")},
    LabelEntry{"violin", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Violin")},
    LabelEntry{"viola", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Viola")},
    LabelEntry{"cello", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Cello")},
    LabelEntry{"contrabass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Contrabass")},
    LabelEntry{"flute", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Flute")},
    LabelEntry{"clarinet",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Clarinet in B-flat")},
    LabelEntry{"alto-sax",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Alto saxophone")},
    LabelEntry{"tenor-sax",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Tenor saxophone")},
    LabelEntry{"trumpet",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Trumpet in B-flat")},
    LabelEntry{"french-horn",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Horn in F")},
    LabelEntry{"trombone", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Trombone")},
    LabelEntry{"tuba", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Tuba")},
    LabelEntry{"voice", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Voice")},
    LabelEntry{"choir", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Choir")},
    LabelEntry{"ukulele", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Ukulele")},
    LabelEntry{"mandolin", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Mandolin")},
    LabelEntry{"banjo", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Banjo")},
};

constexpr std::array kPresetAliases{
    AliasEntry{
        "electric-guitar",
        QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                           "guitar, clean guitar, lead guitar, rhythm guitar, 6-string guitar",
                           "search aliases")},
    AliasEntry{
        "distortion-guitar",
        QT_TRANSLATE_NOOP3(
            "ghostnote::app::InstrumentCatalogue",
            "overdrive guitar, overdriven guitar, rock guitar, metal guitar, distorted guitar",
            "search aliases")},
    AliasEntry{"acoustic-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "acoustic, steel guitar, steel-string guitar, folk guitar",
                                  "search aliases")},
    AliasEntry{"classical-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "nylon guitar, nylon-string guitar, spanish guitar, nylon",
                                  "search aliases")},
    AliasEntry{
        "seven-string-guitar",
        QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                           "7 string guitar, seven string guitar, 7-string, extended range guitar",
                           "search aliases")},
    AliasEntry{
        "eight-string-guitar",
        QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                           "8 string guitar, eight string guitar, 8-string, extended range guitar",
                           "search aliases")},
    AliasEntry{"electric-bass", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                   "bass, bass guitar, 4-string bass, finger bass",
                                                   "search aliases")},
    AliasEntry{"five-string-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "5 string bass, five string bass, 5-string", "search aliases")},
    AliasEntry{"six-string-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "6 string bass, six string bass, 6-string", "search aliases")},
    AliasEntry{"fretless-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "fretless, fretless electric bass", "search aliases")},
    AliasEntry{"piano",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "grand piano, acoustic piano, keyboard, keys", "search aliases")},
    AliasEntry{"electric-piano",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "e-piano, ep, rhodes, wurlitzer, keys", "search aliases")},
    AliasEntry{"organ",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "hammond, drawbar organ, rock organ, keys", "search aliases")},
    AliasEntry{"drum-kit",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "drum kit, drum set, kit, percussion", "search aliases")},
    AliasEntry{"violin", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                            "fiddle, bowed strings", "search aliases")},
    AliasEntry{"viola", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "alto strings, bowed strings", "search aliases")},
    AliasEntry{"cello", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "violoncello, bowed strings", "search aliases")},
    AliasEntry{"contrabass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "double bass, upright bass, string bass", "search aliases")},
    AliasEntry{"flute", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "concert flute, woodwind", "search aliases")},
    AliasEntry{"clarinet", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                              "clarinet, bb clarinet, b-flat clarinet, woodwind",
                                              "search aliases")},
    AliasEntry{"alto-sax", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                              "alto sax, eb sax, e-flat sax, saxophone, sax",
                                              "search aliases")},
    AliasEntry{"tenor-sax", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                               "tenor sax, bb sax, b-flat sax, saxophone, sax",
                                               "search aliases")},
    AliasEntry{"trumpet",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "trumpet, bb trumpet, b-flat trumpet, horn", "search aliases")},
    AliasEntry{"french-horn", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                 "french horn, f horn, horn", "search aliases")},
    AliasEntry{"trombone", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                              "tenor trombone, slide trombone", "search aliases")},
    AliasEntry{"tuba", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                          "bass tuba, sousaphone", "search aliases")},
    AliasEntry{"voice",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "vocal, vocals, lead vocal, singer, singing", "search aliases")},
    AliasEntry{"choir",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "chorus, vocal ensemble, backing vocals", "search aliases")},
    AliasEntry{"ukulele", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                             "uke, soprano ukulele", "search aliases")},
    AliasEntry{"mandolin", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "mando",
                                              "search aliases")},
    AliasEntry{"banjo", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "5-string banjo, five-string banjo", "search aliases")},
};

// Canonical Spanish family labels and preset names/aliases kept alongside
// English core names so bilingual alias search works regardless of active UI
// language.
constexpr std::array<const char*, 9> kSpanishFamilyLabels{
    "Guitarras", "Bajos",   "Teclados", "Percusión",          "Cuerdas",
    "Vientos",   "Metales", "Voces",    "Otros instrumentos",
};

constexpr std::array kSpanishPresetTerms{
    LabelEntry{"electric-guitar",
               "Guitarra eléctrica, guitarra, guitarra limpia, guitarra solista, guitarra rítmica, "
               "guitarra de 6 cuerdas"},
    LabelEntry{"distortion-guitar",
               "Guitarra con distorsión, guitarra saturada, guitarra rock, guitarra metal, "
               "distorsión, overdrive"},
    LabelEntry{"acoustic-guitar", "Guitarra acústica, acústica, cuerdas de acero, guitarra folk"},
    LabelEntry{"classical-guitar",
               "Guitarra clásica, guitarra española, guitarra de nailon, nailon, criolla"},
    LabelEntry{
        "seven-string-guitar",
        "Guitarra de 7 cuerdas, guitarra 7 cuerdas, siete cuerdas, 7 cuerdas, rango extendido"},
    LabelEntry{
        "eight-string-guitar",
        "Guitarra de 8 cuerdas, guitarra 8 cuerdas, ocho cuerdas, 8 cuerdas, rango extendido"},
    LabelEntry{"electric-bass", "Bajo eléctrico, bajo, bajo de 4 cuerdas, bajo con dedos"},
    LabelEntry{"five-string-bass", "Bajo de 5 cuerdas, bajo 5 cuerdas, cinco cuerdas, 5 cuerdas"},
    LabelEntry{"six-string-bass", "Bajo de 6 cuerdas, bajo 6 cuerdas, seis cuerdas, 6 cuerdas"},
    LabelEntry{"fretless-bass",
               "Bajo sin trastes, sin trastes, bajo eléctrico sin trastes, fretless"},
    LabelEntry{"piano", "Piano, piano de cola, piano acústico, teclado, teclas"},
    LabelEntry{"electric-piano", "Piano eléctrico, teclado eléctrico, rhodes, wurlitzer, teclas"},
    LabelEntry{"organ", "Órgano, hammond, órgano de tubos, órgano rock, teclas"},
    LabelEntry{"drum-kit", "Batería, kit de batería, set de batería, percusión, tambores"},
    LabelEntry{"violin", "Violín, cuerda frotada, cuerdas frotadas"},
    LabelEntry{"viola", "Viola, cuerda frotada, cuerdas frotadas"},
    LabelEntry{"cello", "Violonchelo, chelo, cello, cuerda frotada, cuerdas frotadas"},
    LabelEntry{"contrabass", "Contrabajo, bajo acústico, contrabajo acústico, cuerda frotada"},
    LabelEntry{"flute", "Flauta, flauta travesera, viento madera"},
    LabelEntry{"clarinet", "Clarinete en si bemol, clarinete, clarinete en sib, viento madera"},
    LabelEntry{"alto-sax", "Saxofón alto, saxo alto, saxo en mib, saxofón, saxo"},
    LabelEntry{"tenor-sax", "Saxofón tenor, saxo tenor, saxo en sib, saxofón, saxo"},
    LabelEntry{"trumpet", "Trompeta en si bemol, trompeta, trompeta en sib, metal"},
    LabelEntry{"french-horn", "Trompa en fa, corno francés, trompa, corno en fa"},
    LabelEntry{"trombone", "Trombón, trombón tenor, trombón de varas"},
    LabelEntry{"tuba", "Tuba, tuba baja, helicón, sousafón"},
    LabelEntry{"voice", "Voz, vocal, voz principal, cantante, canto"},
    LabelEntry{"choir", "Coro, coros, conjunto vocal, voces de acompañamiento"},
    LabelEntry{"ukulele", "Ukelele, uke, ukelele soprano"},
    LabelEntry{"mandolin", "Mandolina, bandurria"},
    LabelEntry{"banjo", "Banjo, banjo de 5 cuerdas, banyo"},
};

QString qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString bilingualKeywords(const core::InstrumentPreset& preset, const QString& familyName,
                          const QStringList& aliases, const QString& soundLabel,
                          const QString& tuningNotes) {
    QStringList parts;
    parts.append(qstring(preset.id));
    parts.append(qstring(preset.name));
    parts.append(qstring(core::instrumentFamilyName(preset.family)));
    parts.append(qstring(core::nameOf(preset.family)));
    if (const auto famIdx = static_cast<std::size_t>(preset.family);
        famIdx < kSpanishFamilyLabels.size()) {
        parts.append(QString::fromUtf8(kSpanishFamilyLabels[famIdx]));
    }
    if (!familyName.isEmpty()) {
        parts.append(familyName);
    }
    for (const std::string_view alias : preset.aliases) {
        parts.append(qstring(alias));
    }
    if (const auto found = std::ranges::find(kPresetAliases, preset.id, &AliasEntry::id);
        found != kPresetAliases.end()) {
        parts.append(QString::fromUtf8(found->aliases.text));
    }
    if (const auto found = std::ranges::find(kSpanishPresetTerms, preset.id, &LabelEntry::id);
        found != kSpanishPresetTerms.end()) {
        parts.append(QString::fromUtf8(found->text));
    }
    parts.append(aliases);
    if (!soundLabel.isEmpty()) {
        parts.append(soundLabel);
    }
    if (!tuningNotes.isEmpty()) {
        parts.append(tuningNotes);
    }
    return parts.join(QLatin1Char(' '));
}

void appendUniqueAlias(QStringList& out, QStringList& foldedSeen, const QString& raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    const QString folded = foldForSearch(trimmed);
    if (folded.isEmpty() || foldedSeen.contains(folded)) {
        return;
    }
    foldedSeen.append(folded);
    out.append(trimmed);
}

QStringList splitWords(const QString& folded) {
    return folded.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool wordMatchesField(const QString& word, const QString& field, bool& exactHit, bool& prefixHit) {
    if (field.isEmpty()) {
        return false;
    }
    if (field == word) {
        exactHit = true;
        return true;
    }
    if (field.startsWith(word) || field.contains(QLatin1Char(' ') + word)) {
        prefixHit = true;
        return true;
    }
    return field.contains(word);
}

int scorePresetMatch(const QStringList& queryWords, const QString& foldedQuery,
                     const core::InstrumentPreset& preset, const QString& localisedName,
                     const QString& familyName, const QStringList& aliases, const QString& keywords,
                     const QString& soundLabel, const QString& tuningNotes) {
    const QString foldedName = foldForSearch(localisedName);
    const QString foldedCoreName = foldForSearch(qstring(preset.name));
    const QString foldedId = foldForSearch(qstring(preset.id));
    const QString foldedFamily = foldForSearch(familyName);
    const QString foldedFamilyId = foldForSearch(qstring(core::nameOf(preset.family)));
    const QString foldedKeywords = foldForSearch(keywords);
    const QString foldedSound = foldForSearch(soundLabel);
    const QString foldedTuning = foldForSearch(tuningNotes);
    QStringList foldedAliases;
    foldedAliases.reserve(aliases.size());
    for (const QString& alias : aliases) {
        foldedAliases.append(foldForSearch(alias));
    }

    int score = 0;
    if (foldedName == foldedQuery || foldedId == foldedQuery || foldedCoreName == foldedQuery) {
        score += 1000;
    } else if (foldedAliases.contains(foldedQuery)) {
        score += 800;
    }

    for (const QString& word : queryWords) {
        int wordBest = 0;
        auto checkField = [&](const QString& field, int exactPts, int prefixPts, int subPts) {
            bool exact = false;
            bool prefix = false;
            if (wordMatchesField(word, field, exact, prefix)) {
                const int pts = exact ? exactPts : (prefix ? prefixPts : subPts);
                wordBest = std::max(wordBest, pts);
            }
        };

        checkField(foldedName, 300, 220, 120);
        checkField(foldedCoreName, 260, 190, 100);
        checkField(foldedId, 260, 180, 90);
        for (const QString& alias : foldedAliases) {
            checkField(alias, 240, 170, 95);
        }
        checkField(foldedKeywords, 210, 150, 85);
        checkField(foldedFamily, 140, 110, 60);
        checkField(foldedFamilyId, 130, 100, 50);
        checkField(foldedSound, 110, 80, 40);
        checkField(foldedTuning, 90, 70, 35);

        if (wordBest == 0) {
            return 0;
        }
        score += wordBest;
    }
    return score;
}

} // namespace

QString instrumentFamilyLabel(core::InstrumentFamily family) {
    const auto index = static_cast<std::size_t>(family);
    if (index >= kFamilyLabels.size()) {
        return {};
    }
    return QCoreApplication::translate(kContext, kFamilyLabels[index]);
}

QString instrumentPresetName(std::string_view id) {
    if (const auto found = std::ranges::find(kPresetNames, id, &LabelEntry::id);
        found != kPresetNames.end()) {
        return QCoreApplication::translate(kContext, found->text);
    }
    if (const core::InstrumentPreset* preset = core::findInstrumentPreset(id)) {
        return qstring(preset->name);
    }
    return qstring(id);
}

QStringList instrumentPresetAliases(std::string_view id) {
    QStringList aliases;
    QStringList foldedSeen;
    if (const auto found = std::ranges::find(kPresetAliases, id, &AliasEntry::id);
        found != kPresetAliases.end()) {
        const QString translated = QCoreApplication::translate(kContext, found->aliases.text,
                                                               found->aliases.disambiguation);
        for (const QString& part : translated.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            appendUniqueAlias(aliases, foldedSeen, part);
        }
    }
    if (const core::InstrumentPreset* preset = core::findInstrumentPreset(id)) {
        for (const std::string_view alias : preset->aliases) {
            appendUniqueAlias(aliases, foldedSeen, qstring(alias));
        }
    }
    return aliases;
}

QVariantMap instrumentCatalogueEntry(const core::InstrumentPreset& preset) {
    const std::optional<core::Tuning> tuning =
        preset.tuningPreset.empty() ? std::nullopt : core::Tuning::preset(preset.tuningPreset);
    const int strings = tuning ? tuning->stringCount() : 0;
    const QString familyId = qstring(core::nameOf(preset.family));
    const QString familyName = instrumentFamilyLabel(preset.family);
    const bool fretted = preset.kind == core::InstrumentKind::Fretted;
    const bool percussion = preset.kind == core::InstrumentKind::Percussion;

    QStringList clefs;
    clefs.reserve(preset.staffCount);
    for (int i = 0; i < preset.staffCount; ++i) {
        clefs.append(qstring(core::nameOf(preset.clefs[static_cast<std::size_t>(i)])));
    }

    const QString soundLabel = percussion ? QString() : soundName(preset.midiProgram);
    const QString tuningPreset = qstring(preset.tuningPreset);
    const QString tuningFamily = tuningPreset.section(QLatin1Char('-'), 0, 0);
    const QString tuningNotes = tuning ? qstring(tuning->toString()) : QString();
    const QStringList aliases = instrumentPresetAliases(preset.id);

    return QVariantMap{
        {QStringLiteral("id"), qstring(preset.id)},
        {QStringLiteral("name"), instrumentPresetName(preset.id)},
        {QStringLiteral("family"), familyId},
        {QStringLiteral("familyName"), familyName},
        {QStringLiteral("group"), familyId},
        {QStringLiteral("kind"), qstring(core::nameOf(preset.kind))},
        {QStringLiteral("icon"),
         instrumentIcon(preset.kind, preset.midiProgram, preset.clefs[0], strings)},
        {QStringLiteral("midiProgram"), preset.midiProgram},
        {QStringLiteral("soundName"), soundLabel},
        {QStringLiteral("writtenOffset"), preset.writtenOffset},
        {QStringLiteral("staffCount"), preset.staffCount},
        {QStringLiteral("clefs"), clefs},
        {QStringLiteral("fretted"), fretted},
        {QStringLiteral("stringCount"), strings},
        {QStringLiteral("tuningPreset"), tuningPreset},
        {QStringLiteral("tuningFamily"), tuningFamily},
        {QStringLiteral("tuningNotes"), tuningNotes},
        {QStringLiteral("defaultView"),
         fretted ? QStringLiteral("both") : QStringLiteral("standard")},
        {QStringLiteral("aliases"), aliases},
        {QStringLiteral("keywords"),
         bilingualKeywords(preset, familyName, aliases, soundLabel, tuningNotes)},
    };
}

QVariantMap instrumentCataloguePreset(QStringView id) {
    const std::string utf8 = id.toUtf8().toStdString();
    const core::InstrumentPreset* preset = core::findInstrumentPreset(utf8);
    return preset != nullptr ? instrumentCatalogueEntry(*preset) : QVariantMap{};
}

QVariantList instrumentCataloguePresets() {
    QVariantList list;
    const auto presets = core::instrumentPresets();
    list.reserve(static_cast<qsizetype>(presets.size()));
    for (const core::InstrumentPreset& preset : presets) {
        list.append(instrumentCatalogueEntry(preset));
    }
    return list;
}

QVariantList instrumentCatalogueFamilies() {
    QVariantList families;
    const auto allFamilies = core::instrumentFamilies();
    families.reserve(static_cast<qsizetype>(allFamilies.size()));
    for (const core::InstrumentFamilyInfo& info : allFamilies) {
        QVariantList presets;
        const auto familyPresets = core::instrumentPresets(info.family);
        presets.reserve(static_cast<qsizetype>(familyPresets.size()));
        for (const core::InstrumentPreset& preset : familyPresets) {
            presets.append(instrumentCatalogueEntry(preset));
        }
        families.append(QVariantMap{
            {QStringLiteral("id"), qstring(info.id)},
            {QStringLiteral("name"), instrumentFamilyLabel(info.family)},
            {QStringLiteral("presets"), presets},
        });
    }
    return families;
}

QVariantList searchInstrumentCatalogue(const QString& query, const QString& familyId) {
    const std::string familyUtf8 = familyId.trimmed().toUtf8().toStdString();
    const core::InstrumentFamilyInfo* filterFamily = nullptr;
    if (!familyUtf8.empty()) {
        filterFamily = core::findInstrumentFamily(familyUtf8);
        if (filterFamily == nullptr) {
            return {};
        }
    }

    const std::span<const core::InstrumentPreset> pool =
        filterFamily != nullptr ? core::instrumentPresets(filterFamily->family)
                                : core::instrumentPresets();

    const QString foldedQuery = foldForSearch(query);
    const QStringList queryWords = splitWords(foldedQuery);
    if (queryWords.isEmpty()) {
        QVariantList all;
        all.reserve(static_cast<qsizetype>(pool.size()));
        for (const core::InstrumentPreset& preset : pool) {
            all.append(instrumentCatalogueEntry(preset));
        }
        return all;
    }

    struct Ranked {
        int score = 0;
        std::size_t order = 0;
        QVariantMap entry;
    };
    std::vector<Ranked> matches;
    matches.reserve(pool.size());

    for (std::size_t i = 0; i < pool.size(); ++i) {
        const core::InstrumentPreset& preset = pool[i];
        const QVariantMap entry = instrumentCatalogueEntry(preset);
        const int score = scorePresetMatch(queryWords, foldedQuery, preset,
                                           entry.value(QStringLiteral("name")).toString(),
                                           entry.value(QStringLiteral("familyName")).toString(),
                                           entry.value(QStringLiteral("aliases")).toStringList(),
                                           entry.value(QStringLiteral("keywords")).toString(),
                                           entry.value(QStringLiteral("soundName")).toString(),
                                           entry.value(QStringLiteral("tuningNotes")).toString());
        if (score > 0) {
            matches.push_back(Ranked{.score = score, .order = i, .entry = entry});
        }
    }

    std::ranges::stable_sort(matches, [](const Ranked& a, const Ranked& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return a.order < b.order;
    });

    QVariantList result;
    result.reserve(static_cast<qsizetype>(matches.size()));
    for (Ranked& match : matches) {
        result.append(std::move(match.entry));
    }
    return result;
}

} // namespace ghostnote::app
