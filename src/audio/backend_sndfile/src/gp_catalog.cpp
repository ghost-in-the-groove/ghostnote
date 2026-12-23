// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/gp_resolver.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/files/file_name.hpp>

#include <yyjson.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <string_view>

namespace ghostnote::audio {
namespace {
namespace fs = std::filesystem;

std::string normal(std::string_view label) {
    std::string result;
    for (char c : label) {
        if (c >= 'A' && c <= 'Z') {
            result += static_cast<char>(c - 'A' + 'a');
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            result += c;
        }
    }
    return result;
}

std::string field(yyjson_val* object, const char* key) {
    auto* node = yyjson_obj_get(object, key);
    if (!yyjson_is_str(node) || yyjson_get_len(node) > 128) {
        return {};
    }
    return {yyjson_get_str(node), yyjson_get_len(node)};
}

// General MIDI programs are zero-based. Leave effects and unusual instruments
// to the original bank rather than replacing them with unrelated pitches.
std::string_view generalMidi(int program) {
    static constexpr std::string_view names[] = {"German-APiano",
                                                 "Eastern-APiano",
                                                 "CP-EPiano",
                                                 "Upright-APiano",
                                                 "MarkI-EPiano",
                                                 "200A-EPiano",
                                                 "Harpsichord-Key",
                                                 "AddClavinet-Key",
                                                 "Celesta-Tuned",
                                                 "",
                                                 "",
                                                 "Vibraphone-Tuned",
                                                 "",
                                                 "Xylophone-Tuned",
                                                 "",
                                                 "",
                                                 "Jazz-Organ",
                                                 "Blues-Organ",
                                                 "Rock-Organ",
                                                 "Full-Organ",
                                                 "Ballad-Organ",
                                                 "Accordion",
                                                 "Harmonica",
                                                 "Bandoneon",
                                                 "Concerto-Nylon",
                                                 "D-Steel",
                                                 "Jazz-Guitar",
                                                 "Strat-Guitar",
                                                 "Tele-Guitar",
                                                 "Classic-Guitar",
                                                 "Metal-Guitar",
                                                 "Strat-Guitar",
                                                 "Acoustic-Bass",
                                                 "Electric-Bass",
                                                 "Pre-Bass",
                                                 "Fretless-Bass",
                                                 "Jazz-Bass",
                                                 "Sting-Bass",
                                                 "FMSyn-Bass",
                                                 "OB-Bass",
                                                 "Violin-Solo",
                                                 "Viola-Solo",
                                                 "Cello-Solo",
                                                 "Contrabass-Solo",
                                                 "Violin1-Ensemble",
                                                 "Violin1-Ensemble-Pizz",
                                                 "Harp-Solo",
                                                 "TimpaniLo-Tuned",
                                                 "Violin1-Ensemble",
                                                 "Violin1-Ensemble",
                                                 "Mellotron-Strings",
                                                 "SolinaString-Pad",
                                                 "Mellotron-Choir",
                                                 "Vocal-Pad",
                                                 "Vox-Pad",
                                                 "",
                                                 "Trumpet-Ensemble",
                                                 "Trombone-Ensemble",
                                                 "BassTuba-Solo",
                                                 "Trumpet-Sordino-Solo",
                                                 "FrenchHorn-Ensemble",
                                                 "Modern-Brass",
                                                 "FM-Brass",
                                                 "Matrix-Brass",
                                                 "Soprano-Sax",
                                                 "Alto-Sax",
                                                 "Tenor-Sax",
                                                 "Baritone-Sax",
                                                 "Oboe-Solo",
                                                 "EnglishHorn-Solo",
                                                 "Bassoon-Solo",
                                                 "Clarinet-Solo",
                                                 "Piccolo-Solo",
                                                 "Flute-Solo",
                                                 "Recorder-Solo",
                                                 "",
                                                 "",
                                                 "",
                                                 "",
                                                 "",
                                                 "Square-Seq",
                                                 "Classic-Lead",
                                                 "Classic-Lead",
                                                 "Flute-Lead",
                                                 "Dist-Lead",
                                                 "Vocal-Pad",
                                                 "Fat-Lead",
                                                 "Fat-Lead",
                                                 "Warm-Pad",
                                                 "Warm-Pad",
                                                 "Vox-Pad",
                                                 "Mellotron-Choir",
                                                 "Bottle-Pad",
                                                 "String-Pad",
                                                 "Moving-Pad",
                                                 "Huge-Pad",
                                                 "",
                                                 "",
                                                 "",
                                                 "",
                                                 "",
                                                 "",
                                                 "",
                                                 "",
                                                 "Electric-Sitar",
                                                 "5-Banjo"};
    if (program < 0 || static_cast<std::size_t>(program) >= std::size(names)) {
        return {};
    }
    return names[static_cast<std::size_t>(program)];
}
struct Alias {
    std::string_view token;
    std::string_view id;
};
constexpr Alias historical[] = {{"stratocaster", "Strat-Guitar"},
                                {"stratguitar", "Strat-Guitar"},
                                {"guitarstrat", "Strat-Guitar"},
                                {"telecaster", "Tele-Guitar"},
                                {"lespaul", "Classic-Guitar"},
                                {"jazzbass", "Jazz-Bass"},
                                {"precisionbass", "Pre-Bass"},
                                {"stingray", "Sting-Bass"},
                                {"fretless", "Fretless-Bass"},
                                {"pbass", "Pre-Bass"},
                                {"jbass", "Jazz-Bass"},
                                {"rickenbackerbass", "Rick-Bass"},
                                {"rickenbacker12", "Rick12-Guitar"},
                                {"rickenbacker", "Rick6-Guitar"},
                                {"semihollow", "ES-Guitar"},
                                {"classicalguitar", "Concerto-Nylon"},
                                {"spanishguitar", "Concerto-Nylon"},
                                {"slapbass", "Jazz-Bass"},
                                {"fivestringbass", "5-Strings-Bass"},
                                {"12string", "12-Steel"},
                                {"7string", "7-Strings"},
                                {"baritoneguitar", "Baritone-Guitar"},
                                {"nylon", "Concerto-Nylon"},
                                {"steel", "D-Steel"},
                                {"flamenco", "Flamenco-Guitar"},
                                {"mandolin", "American-Mandolin"},
                                {"ukulele", "CC-Ukulele"},
                                {"banjo", "5-Banjo"},
                                {"metalguitar", "Metal-Guitar"},
                                {"guitarmetal", "Metal-Guitar"},
                                {"jazzguitar", "Jazz-Guitar"},
                                {"grandpiano", "German-APiano"},
                                {"808", "Drumkit-808"},
                                {"909", "Drumkit-909"},
                                {"707", "Drumkit-707"},
                                {"606", "Drumkit-606"},
                                {"vintagekit", "Drumkit-Vintage"},
                                {"masterkit", "Drumkit-Master"}};
struct DrumKey {
    std::string_view piece;
    int key;
    std::string_view hit = "hit";
};
constexpr DrumKey keys[] = {{"kickdrum", 35},
                            {"kickdrum", 36},
                            {"acoustickickdrum", 35},
                            {"snare", 38},
                            {"snare", 40},
                            {"snare", 37, "sidestick"},
                            {"snare", 31, "sidestick"},
                            {"snare", 91, "rimshot"},
                            {"electricsnare", 40},
                            {"tom", 45},
                            {"crash", 49},
                            {"bongo", 60},
                            {"bongo", 61},
                            {"conga", 62, "mute"},
                            {"conga", 63, "open"},
                            {"conga", 64, "open"},
                            {"cowbell", 56},
                            {"agogo", 67},
                            {"agogo", 68},
                            {"maraca", 70},
                            {"timbale", 65},
                            {"timbale", 66},
                            {"whistle", 71},
                            {"whistle", 72},
                            {"woodblock", 76},
                            {"woodblock", 77},
                            {"tomverylow", 41},
                            {"tomlow", 43},
                            {"tommedium", 45},
                            {"tomhigh", 47},
                            {"tomhigh", 48},
                            {"tomveryhigh", 50},
                            {"hihat", 42, "closed"},
                            {"hihat", 44, "pedal"},
                            {"hihat", 46, "open"},
                            {"hihat", 92, "half"},
                            {"crashhigh", 49},
                            {"crashmedium", 57},
                            {"splash", 55},
                            {"china", 52},
                            {"ride", 51, "mid"},
                            {"ride", 59, "mid"},
                            {"ride", 53, "bell"},
                            {"ride", 93, "edge"},
                            {"ride", 94, "choke"},
                            {"splash", 95, "choke"},
                            {"china", 96, "choke"},
                            {"crashhigh", 97, "choke"},
                            {"crashmedium", 98, "choke"},
                            {"lowcowbell", 99},
                            {"lowcowbell", 100, "tip"},
                            {"midcowbell", 56},
                            {"midcowbell", 101, "tip"},
                            {"highcowbell", 102},
                            {"highcowbell", 103, "tip"},
                            {"lowbongo", 61},
                            {"highbongo", 60},
                            {"highconga", 62, "mute"},
                            {"highconga", 63, "open"},
                            {"lowconga", 64, "open"},
                            {"highbongo", 104, "mute"},
                            {"highbongo", 105, "slap"},
                            {"lowbongo", 106, "mute"},
                            {"lowbongo", 107, "slap"},
                            {"lowconga", 108, "slap"},
                            {"lowconga", 109, "mute"},
                            {"highconga", 110, "slap"},
                            {"hightimbale", 65},
                            {"lowtimbale", 66},
                            {"highagogo", 67},
                            {"lowagogo", 68},
                            {"cabasa", 69},
                            {"shaker", 82},
                            {"leftmaraca", 70},
                            {"rightmaraca", 119},
                            {"highwhistle", 71},
                            {"lowwhistle", 72},
                            {"guiro", 73},
                            {"guiro", 74, "return"},
                            {"claves", 75},
                            {"highwoodblock", 76},
                            {"lowwoodblock", 77},
                            {"cuica", 78, "mute"},
                            {"cuica", 79, "open"},
                            {"triangle", 80, "mute"},
                            {"triangle", 81, "open"},
                            {"tambourine", 54},
                            {"handclap", 39},
                            {"jinglebell", 83},
                            {"belltree", 84},
                            {"castanets", 85},
                            {"surdo", 86},
                            {"surdo", 87, "mute"},
                            {"grancassa", 114},
                            {"piatti", 115},
                            {"vibraslap", 58},
                            {"reversecymbal", 30},
                            {"lowfloortom", 41},
                            {"metronome", 33},
                            {"sticks", 75},
                            {"ridecymbal2", 59},
                            {"ride", 126},
                            {"ride", 127, "bell"}};
} // namespace

GpCatalog::GpCatalog(const LibraryScan& scan) {
    for (const auto& item : scan.entries) {
        if (item.format == "gp7bank") {
            banks_.try_emplace(normal(files::utf8(item.path.stem())), item.path);
        }
    }
    std::size_t remaining = 8 * 1024 * 1024;
    for (const auto& path : scan.sets) {
        std::error_code ec;
        if (!fs::is_regular_file(fs::symlink_status(path, ec))) {
            continue;
        }
        const auto size = fs::file_size(path, ec);
        if (ec || !size || size > 65536 || size > remaining) {
            continue;
        }
        remaining -= static_cast<std::size_t>(size);
        std::string bytes(static_cast<std::size_t>(size), '\0');
        std::ifstream input(path, std::ios::binary);
        if (!input.read(bytes.data(), static_cast<std::streamsize>(size))) {
            continue;
        }
        const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
            yyjson_read(bytes.data(), bytes.size(), 0), yyjson_doc_free);
        if (!doc) {
            continue;
        }
        auto* object = yyjson_doc_get_root(doc.get());
        auto* entries = yyjson_obj_get(object, "soundbanks");
        Set set{field(object, "id"), {}};
        const auto id = normal(set.id);
        if (id.empty() || !yyjson_is_arr(entries) || yyjson_arr_size(entries) > 64) {
            continue;
        }
        auto iterator = yyjson_arr_iter_with(entries);
        while (auto* element = yyjson_arr_iter_next(&iterator)) {
            auto key = normal(field(element, "soundbank"));
            if (banks_.contains(key)) {
                set.pieces.emplace_back(normal(field(element, "element")), std::move(key));
            }
        }
        if (set.pieces.empty()) {
            continue;
        }
        if (auto alias = normal(field(object, "name")); !alias.empty()) {
            aliases_[alias].push_back(id);
        }
        sets_.try_emplace(id, std::move(set));
    }
    // A standalone percussion bank may have a differently named set
    // (cuica) or none at all (the flamenco guitar body tap).
    for (const auto& [id, piece] :
         {std::pair{"Cuica-Percu", "cuica"}, std::pair{"Golpe-Percu", "golpe"}}) {
        const auto key = normal(id);
        if (banks_.contains(key)) {
            sets_.try_emplace(key, Set{id, {{piece, key}}});
        }
    }
    if (banks_.contains("golpepercu") && !aliases_.contains("golpe")) {
        aliases_["golpe"].push_back("golpepercu");
    }
}

GpChoice GpCatalog::choose(const core::Instrument& instrument) const {
    const bool drums = instrument.kind == core::InstrumentKind::Percussion;
    GpChoice result;
    result.voice.brushes = instrument.kit && instrument.kit->brushes;
    std::string patch;
    std::string name;
    if (instrument.gpSounds) {
        for (const auto& ref : *instrument.gpSounds) {
            if (ref.program == instrument.midiProgram || drums) {
                patch = ref.patch;
                name = ref.name;
                break;
            }
        }
    }
    const auto safe = [](std::string_view s) {
        return s.find_first_of("/\\:") == s.npos && s.find("..") == s.npos;
    };
    if (!safe(patch)) {
        patch.clear();
    }
    if (!safe(name)) {
        name.clear();
    }
    const auto description = normal(patch + " " + name);
    if (description.contains("neck")) {
        result.voice.pickup = "neck";
    } else if (description.contains("middle")) {
        result.voice.pickup = "middle";
    } else if (description.contains("bridge")) {
        result.voice.pickup = "bridge";
    }
    if (description.contains("finger")) {
        result.voice.attack = Attack::Finger;
    } else if (description.contains("pickstyle") || description.contains("picked") ||
               instrument.midiProgram == 34) {
        result.voice.attack = Attack::Down;
    }
    if (description.contains("brush")) {
        result.voice.brushes = true;
    }

    const auto select = [&](std::string_view label, std::string_view method) {
        auto key = normal(label);
        if (key.empty()) {
            return false;
        }
        if (!sets_.contains(key) && !banks_.contains(key)) {
            auto found = aliases_.find(key);
            if (found == aliases_.end()) {
                return false;
            }
            const auto& ids = found->second;
            if (ids.size() == 1) {
                key = ids.front();
            } else {
                // Several installed sets have the same display name (Flute,
                // Violin, Jazz). Never let directory order select a synth or
                // a bass for an orchestral part.
                const int program = instrument.midiProgram;
                const auto wanted = normal(generalMidi(program));
                const auto match = std::ranges::find(ids, wanted);
                if (match != ids.end()) {
                    key = *match;
                } else {
                    const auto family = [&](const std::string& id) {
                        return !drums &&
                               ((program >= 32 && program <= 39 && id.ends_with("bass")) ||
                                (program >= 24 && program <= 31 && id.ends_with("guitar")));
                    };
                    if (std::ranges::count_if(ids, family) != 1) {
                        return false;
                    }
                    key = *std::ranges::find_if(ids, family);
                }
            }
        }
        const auto set = sets_.find(key);
        if (set != sets_.end()) {
            const auto& pieces = set->second.pieces;
            if (drums) {
                if (pieces.front().first == "pitched") {
                    return false;
                }
                result.kit = true;
                result.id = set->second.id;
            } else {
                if (pieces.size() != 1) {
                    return false;
                }
                key = pieces.front().second;
            }
        } else if (drums) {
            return false;
        }
        if (!result.kit) {
            auto it = banks_.find(key);
            if (it == banks_.end()) {
                return false;
            }
            result.id = files::utf8(it->second.stem());
        }
        result.method = method;
        return true;
    };
    if (select(patch, "patch")) {
        return result;
    }
    std::string_view fields = patch;
    while (!fields.empty()) {
        const auto pos = fields.find_first_of(";|,");
        auto fieldName = fields.substr(0, pos);
        const auto equals = fieldName.find('=');
        if (equals != fields.npos && select(fieldName.substr(equals + 1), "patch")) {
            return result;
        }
        if (pos == fields.npos) {
            break;
        }
        fields.remove_prefix(pos + 1);
    }
    if (select(name, "name")) {
        return result;
    }
    for (const auto& alias : historical) {
        if (description.contains(alias.token) && select(alias.id, "historical")) {
            return result;
        }
    }
    // GP5 serialises a MIDI instrument and a separate numeric bank slot.
    // The slot has no stable meaning across editions. Use the instrument,
    // leaving the channel program available as the final fallback.
    if (!drums && patch.starts_with("GP5-")) {
        int legacy = -1;
        const auto* end = patch.data() + patch.size();
        const auto read = std::from_chars(patch.data() + 4, end, legacy);
        if (read.ec == std::errc{} && read.ptr != end && *read.ptr == '-' &&
            select(generalMidi(legacy), "legacy-midi")) {
            return result;
        }
    }
    if (safe(instrument.name) && select(instrument.name, "instrument")) {
        return result;
    }
    const auto hint = normal(instrument.name);
    for (const auto& alias : historical) {
        if (hint.contains(alias.token) && select(alias.id, "instrument")) {
            return result;
        }
    }
    if (drums) {
        select("Drumkit-Master", "kit");
    } else if (!select(generalMidi(instrument.midiProgram), "midi")) {
        if (instrument.midiProgram >= 24 && instrument.midiProgram <= 31) {
            select("Strat-Guitar", "family");
        } else if (instrument.midiProgram >= 32 && instrument.midiProgram <= 39) {
            select("Electric-Bass", "family");
        }
    }
    return result;
}

OpenedBank GpCatalog::open(const GpChoice& choice, BankLoader& loader, const StopFlag& stop) const {
    const auto id = normal(choice.id);
    if (choice.kit) {
        const auto found = sets_.find(id);
        if (found == sets_.end()) {
            return std::unexpected("Unknown local kit");
        }
        GpPieces pieces;
        for (const auto& [element, member] : found->second.pieces) {
            if (element == "golpe") {
                // Dedicated single-hit tracks use the score's own key.
                auto& taps = pieces[banks_.at(member)];
                for (int key = 0; key <= core::kMidiMax; ++key) {
                    taps.push_back({key, "body"});
                }
                continue;
            }
            for (const auto& hit : keys) {
                if (hit.piece == element) {
                    pieces[banks_.at(member)].push_back({hit.key, std::string(hit.hit)});
                }
            }
        }
        return openGpKit(pieces, choice.id, choice.voice.brushes, loader, stop);
    }
    auto found = banks_.find(id);
    if (found == banks_.end()) {
        return std::unexpected("Unknown local instrument");
    }
    return openGpInstrument(found->second, choice.voice, loader, stop);
}
} // namespace ghostnote::audio
