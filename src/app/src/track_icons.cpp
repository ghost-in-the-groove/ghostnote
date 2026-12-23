// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_icons.hpp"

#include <ghostnote/core/song.hpp>

#include "general_midi.hpp"
#include <QFile>
#include <QHash>
#include <QXmlStreamReader>

#include <utility>

namespace ghostnote::app {
namespace {
using namespace Qt::StringLiterals;

// The first silhouette in each group is the automatic choice. Only keys
// from this catalogue can resolve to packaged resources.
struct Catalogue {
    QHash<QString, QString> resources;
    QHash<QString, QStringList> alternatives;

    void add(const QString& instrument, const QString& folder, QStringList keys) {
        const auto first = keys.takeFirst();
        resources.insert(instrument, folder + first);
        for (const auto& key : keys) {
            resources.insert(key, folder + key);
        }
        alternatives.insert(instrument, std::move(keys));
    }

    Catalogue() {
        const QStringList bodies{u"guitar_body_es335"_s,
                                 u"guitar_body_explorer"_s,
                                 u"guitar_body_flying_v"_s,
                                 u"guitar_body_iceman"_s,
                                 u"guitar_body_jaguar"_s,
                                 u"guitar_body_les_paul"_s,
                                 u"guitar_body_prs"_s,
                                 u"guitar_body_sg"_s,
                                 u"guitar_body_silhouette_les_paul"_s,
                                 u"guitar_body_silhouette_strat"_s,
                                 u"guitar_body_silhouette_superstrat"_s,
                                 u"guitar_body_silhouette_warlock"_s,
                                 u"guitar_body_stratocaster"_s,
                                 u"guitar_body_superstrat"_s,
                                 u"guitar_body_telecaster"_s,
                                 u"guitar_body_v_modern"_s,
                                 u"guitar_body_warlock"_s};
        const QStringList electric =
            bodies + QStringList{u"guitar_full_les_paul"_s,
                                 u"guitar_full_strat"_s,
                                 u"guitar_headstock_ernie_ball_4x2"_s,
                                 u"guitar_headstock_gibson_3x3_a"_s,
                                 u"guitar_headstock_gibson_3x3_b"_s,
                                 u"guitar_headstock_headless_steinberger"_s,
                                 u"guitar_headstock_jackson_6"_s,
                                 u"guitar_headstock_les_paul_3x3"_s,
                                 u"guitar_headstock_pointy_6_inline"_s,
                                 u"guitar_headstock_prs_3x3"_s,
                                 u"guitar_headstock_reverse_6"_s,
                                 u"guitar_headstock_sharp_6_inline"_s,
                                 u"guitar_headstock_strat_6_inline"_s,
                                 u"guitar_headstock_tele_6_inline"_s,
                                 u"guitar_duo"_s,
                                 u"guitar_twin_neck"_s};
        const QStringList bassBodies{u"bass_body_jazz"_s, u"bass_body_longhorn"_s,
                                     u"bass_body_precision"_s, u"bass_body_rickenbacker"_s,
                                     u"bass_body_violin_hofner"_s};
        const QStringList bass =
            bassBodies + QStringList{u"bass_headstock_2x2_angled"_s, u"bass_headstock_2x2_modern"_s,
                                     u"bass_headstock_2x2_wide"_s, u"bass_headstock_4_inline"_s,
                                     u"bass_full"_s};
        auto preferred = [](const QString& key, QStringList group) {
            group.removeAll(key);
            group.prepend(key);
            return group;
        };
        add(u"electric-guitar"_s, u"guitars_electric/"_s,
            preferred(u"guitar_headstock_strat_6_inline"_s, electric));
        add(u"distortion-guitar"_s, u"guitars_electric/"_s,
            preferred(u"guitar_headstock_pointy_6_inline"_s, electric));
        add(u"jazz-guitar"_s, u"guitars_electric/"_s, preferred(u"guitar_body_es335"_s, electric));
        add(u"acoustic-guitar"_s, u"guitars_acoustic/"_s,
            {u"acoustic_guitar_dreadnought"_s, u"guitar_headstock_acoustic_3x3"_s,
             u"acoustic_guitar_electro"_s, u"acoustic_guitar_parlor"_s,
             u"acoustic_guitar_small"_s});
        add(u"classical-guitar"_s, u"guitars_acoustic/"_s,
            {u"guitar_headstock_classical_slotted"_s, u"acoustic_guitar_classical"_s});
        add(u"twelve-string-guitar"_s, u"guitars_acoustic/"_s,
            {u"acoustic_guitar_12_string"_s, u"guitar_headstock_12_string_slotted"_s});
        add(u"seven-string-guitar"_s, u"guitars_electric/"_s,
            QStringList{u"guitar_headstock_7_inline"_s, u"guitar_headstock_7_3x4"_s,
                        u"guitar_headstock_7_4x3"_s, u"guitar_headstock_7_curved"_s} +
                bodies);
        add(u"eight-string-guitar"_s, u"guitars_electric/"_s,
            QStringList{u"guitar_headstock_8_4x4"_s, u"guitar_headstock_8_5x3"_s,
                        u"guitar_headstock_8_inline"_s} +
                bodies);
        add(u"bass"_s, u"basses/"_s, preferred(u"bass_headstock_4_inline"_s, bass));
        add(u"five-string-bass"_s, u"basses/"_s,
            {u"bass_headstock_5_inline"_s, u"bass_headstock_3x2"_s, u"bass_headstock_5_reverse"_s,
             u"bass_body_modern_5"_s});
        add(u"six-string-bass"_s, u"basses/"_s,
            QStringList{u"bass_headstock_6_3x3"_s} + bassBodies);
        add(u"fretless-bass"_s, u"basses/"_s, preferred(u"bass_headstock_2x2_modern"_s, bass));
        add(u"ukulele"_s, u"strings_folk/"_s, {u"ukulele_headstock_2x2"_s, u"ukulele_body"_s});
        add(u"mandolin"_s, u"strings_folk/"_s, {u"mandolin"_s, u"bouzouki"_s, u"balalaika"_s});
        add(u"banjo"_s, u"strings_folk/"_s, {u"banjo"_s});
        add(u"lute"_s, u"strings_folk/"_s, {u"lute"_s});
        add(u"shamisen"_s, u"strings_folk/"_s, {u"shamisen"_s});
        add(u"lyre"_s, u"strings_folk/"_s, {u"lyre"_s});
        add(u"harp"_s, u"strings_folk/"_s, {u"harp"_s});
        add(u"drums"_s, u"drums/"_s,
            {u"drum_kit_acoustic"_s, u"drum_kit_compact"_s, u"drum_kit_electronic"_s});
        add(u"cymbal"_s, u"drums/"_s,
            {u"cymbal_crash"_s, u"cymbal_hihat_closed"_s, u"cymbal_hihat_stand"_s,
             u"cymbal_ride"_s});
        add(u"tom"_s, u"drums/"_s, {u"tom_floor"_s, u"tom_rack"_s, u"tom_octagonal_stand"_s});
        add(u"drum-machine"_s, u"drums/"_s, {u"drum_machine"_s});
        add(u"bell"_s, u"percussion/"_s, {u"handbell"_s});
        add(u"chimes"_s, u"percussion/"_s, {u"chimes"_s});
        add(u"claves"_s, u"percussion/"_s, {u"claves"_s});
        add(u"cowbell"_s, u"percussion/"_s, {u"cowbell"_s});
        add(u"chromatic-percussion"_s, u"percussion/"_s, {u"xylophone"_s});
        add(u"glockenspiel"_s, u"percussion/"_s, {u"glockenspiel"_s});
        add(u"vibraphone"_s, u"percussion/"_s, {u"vibraphone"_s});
        add(u"taiko"_s, u"percussion/"_s, {u"taiko_drum"_s});
        add(u"timpani"_s, u"percussion/"_s, {u"timpani"_s});
        add(u"kalimba"_s, u"percussion/"_s, {u"kalimba"_s});
        add(u"piano"_s, u"keys_synths/"_s,
            {u"piano_grand_top"_s, u"piano_grand_side"_s, u"piano_keys"_s, u"piano_upright"_s});
        add(u"harpsichord"_s, u"keys_synths/"_s, {u"piano_grand_side"_s, u"piano_keys"_s});
        add(u"electric-piano"_s, u"keys_synths/"_s, {u"electric_piano"_s, u"piano_keys"_s});
        add(u"organ"_s, u"keys_synths/"_s, {u"organ"_s});
        add(u"harmonica"_s, u"woodwinds/"_s, {u"harmonica"_s});
        add(u"accordion"_s, u"keys_synths/"_s, {u"accordion"_s});
        add(u"synth"_s, u"keys_synths/"_s,
            {u"synthesizer"_s, u"synth_modular"_s, u"synth_workstation"_s, u"midi_keyboard"_s});
        add(u"voice"_s, u"amps_mics/"_s,
            {u"mic_handheld"_s, u"mic_condenser"_s, u"mic_vintage"_s, u"mic_dynamic_pill"_s,
             u"mic_boom"_s});
        add(u"choir"_s, u"vocals/"_s, {u"choir"_s});
        add(u"violin"_s, u"strings_bowed/"_s,
            {u"violin"_s, u"violin_labeled"_s, u"violin_upright"_s, u"violin_wide_labeled"_s});
        add(u"viola"_s, u"strings_bowed/"_s, {u"viola_labeled"_s, u"viola_wide_labeled"_s});
        add(u"cello"_s, u"strings_bowed/"_s, {u"cello"_s});
        add(u"contrabass"_s, u"strings_bowed/"_s, {u"contrabass"_s});
        add(u"string-ensemble"_s, u"strings_bowed/"_s, {u"string_ensemble"_s});
        add(u"french-horn"_s, u"brass/"_s, {u"french_horn"_s});
        add(u"trumpet"_s, u"brass/"_s, {u"trumpet"_s});
        add(u"cornet"_s, u"brass/"_s, {u"cornet"_s, u"bugle"_s});
        add(u"tuba"_s, u"brass/"_s, {u"tuba"_s});
        add(u"trombone"_s, u"brass/"_s, {u"trombone"_s});
        add(u"brass-section"_s, u"brass/"_s,
            {u"brass_section_trumpet_trombone"_s, u"brass_section_sax_trombone"_s});
        add(u"flute"_s, u"woodwinds/"_s, {u"flute_keyed"_s, u"flute_transverse"_s});
        add(u"piccolo"_s, u"woodwinds/"_s, {u"flute_transverse"_s, u"flute_keyed"_s});
        add(u"clarinet"_s, u"woodwinds/"_s, {u"clarinet"_s});
        add(u"bassoon"_s, u"woodwinds/"_s, {u"bassoon"_s});
        add(u"oboe"_s, u"woodwinds/"_s, {u"oboe"_s});
        add(u"recorder"_s, u"woodwinds/"_s, {u"recorder"_s});
        add(u"pan-flute"_s, u"woodwinds/"_s, {u"pan_flute"_s});
        add(u"ocarina"_s, u"woodwinds/"_s, {u"ocarina"_s});
        add(u"saxophone"_s, u"woodwinds/"_s, {u"saxophone_alto"_s});
        add(u"tenor-sax"_s, u"woodwinds/"_s, {u"saxophone_tenor"_s});
        add(u"baritone-sax"_s, u"woodwinds/"_s, {u"saxophone_baritone"_s});
        add(u"soprano-sax"_s, u"woodwinds/"_s, {u"saxophone_soprano"_s});
        alternatives[u"voice"_s] << u"singer_female"_s << u"singer_male"_s;
        resources.insert(u"singer_female"_s, u"vocals/singer_female"_s);
        resources.insert(u"singer_male"_s, u"vocals/singer_male"_s);
    }
};

const Catalogue& catalogue() {
    static const Catalogue data;
    return data;
}

} // namespace

QString automaticIcon(const core::Track& track) {
    const auto& staff = track.staff(0);
    const int strings = staff.tuning() ? static_cast<int>(staff.tuning()->stringCount()) : 0;
    return instrumentIcon(track.instrument().kind, track.instrument().midiProgram, staff.clef(),
                          strings);
}

const QStringList& iconAlternatives(const QString& instrument) {
    const auto& groups = catalogue().alternatives;
    const auto found = groups.constFind(instrument);
    static const QStringList empty;
    return found == groups.cend() ? empty : found.value();
}

bool isInstrumentIcon(const QString& key) {
    return catalogue().alternatives.contains(key);
}

QString trackIcon(const core::Track& track, const QString& automatic) {
    if (!track.icon().empty()) {
        const auto chosen = QString::fromStdString(track.icon());
        if (iconAlternatives(automatic).contains(chosen) ||
            catalogue().alternatives.contains(chosen)) {
            return chosen;
        }
    }
    return automatic;
}

QString instrumentPath(const QString& key) {
    const auto& files = catalogue().resources;
    const auto name = files.value(key, files.value(u"electric-guitar"_s));
    QFile file(u":/instruments/"_s + name + u".svg"_s);
    if (file.open(QIODevice::ReadOnly)) {
        QXmlStreamReader xml(&file);
        if (xml.readNextStartElement() && xml.readNextStartElement() && xml.name() == u"path") {
            return xml.attributes().value(u"d").toString();
        }
    }
    return {};
}

} // namespace ghostnote::app
