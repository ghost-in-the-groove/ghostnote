// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song_templates.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

namespace {

struct SectionSpec {
    std::string_view name;
    std::size_t measures;
};

struct TrackSpec {
    std::string_view presetId;
    std::string_view trackName;
    std::string_view tuningOverride{};
};

struct TemplateSpec {
    std::string_view id;
    std::string_view name;
    std::string_view description;
    TimeSignature time;
    KeySignature key;
    int tempoBpm;
    TripletFeel tripletFeel;
    std::size_t measures;
    std::span<const TrackSpec> tracks;
    std::span<const SectionSpec> sections;
};

constexpr std::array<TrackSpec, 1> kBlankTracks{{
    {"electric-guitar", "Electric Guitar"},
}};

constexpr std::array<TrackSpec, 1> kSoloGuitarTracks{{
    {"acoustic-guitar", "Solo Guitar"},
}};
constexpr std::array<SectionSpec, 3> kSoloGuitarSections{{
    {"Intro", 4},
    {"Verse", 8},
    {"Chorus", 4},
}};

constexpr std::array<TrackSpec, 1> kClassicalGuitarTracks{{
    {"classical-guitar", "Classical Guitar"},
}};
constexpr std::array<SectionSpec, 2> kClassicalGuitarSections{{
    {"Exposition", 8},
    {"Development", 8},
}};

constexpr std::array<TrackSpec, 2> kGuitarAndVoiceTracks{{
    {"voice", "Voice"},
    {"acoustic-guitar", "Acoustic Guitar"},
}};
constexpr std::array<SectionSpec, 4> kGuitarAndVoiceSections{{
    {"Intro", 4},
    {"Verse", 8},
    {"Chorus", 8},
    {"Outro", 4},
}};

constexpr std::array<TrackSpec, 1> kBassTracks{{
    {"electric-bass", "Bass"},
}};
constexpr std::array<SectionSpec, 2> kBassSections{{
    {"Groove A", 8},
    {"Groove B", 8},
}};

constexpr std::array<TrackSpec, 1> kPianoTracks{{
    {"piano", "Piano"},
}};
constexpr std::array<SectionSpec, 2> kPianoSections{{
    {"Theme A", 8},
    {"Theme B", 8},
}};

constexpr std::array<TrackSpec, 2> kGuitarDuoTracks{{
    {"electric-guitar", "Lead Guitar"},
    {"acoustic-guitar", "Rhythm Guitar"},
}};
constexpr std::array<SectionSpec, 4> kGuitarDuoSections{{
    {"Intro", 4},
    {"Verse", 8},
    {"Chorus", 8},
    {"Bridge", 4},
}};

constexpr std::array<TrackSpec, 4> kRockBandTracks{{
    {"electric-guitar", "Lead Guitar"},
    {"distortion-guitar", "Rhythm Guitar"},
    {"electric-bass", "Bass"},
    {"drum-kit", "Drums"},
}};
constexpr std::array<SectionSpec, 5> kRockBandSections{{
    {"Intro", 4},
    {"Verse", 8},
    {"Chorus", 8},
    {"Bridge", 8},
    {"Outro", 4},
}};

constexpr std::array<TrackSpec, 4> kMetalBandTracks{{
    {"distortion-guitar", "Lead Guitar", "guitar-drop-d"},
    {"distortion-guitar", "Rhythm Guitar", "guitar-drop-d"},
    {"five-string-bass", "Bass"},
    {"drum-kit", "Drums"},
}};
constexpr std::array<SectionSpec, 5> kMetalBandSections{{
    {"Intro", 4},
    {"Main Riff", 8},
    {"Verse", 8},
    {"Chorus", 8},
    {"Breakdown", 4},
}};

constexpr std::array<TrackSpec, 3> kJazzTrioTracks{{
    {"piano", "Piano"},
    {"contrabass", "Upright Bass"},
    {"drum-kit", "Drums"},
}};
constexpr std::array<SectionSpec, 4> kJazzTrioSections{{
    {"Head A", 8},
    {"Head A2", 8},
    {"Bridge B", 8},
    {"Head A3", 8},
}};

constexpr std::array<TrackSpec, 4> kStringQuartetTracks{{
    {"violin", "Violin I"},
    {"violin", "Violin II"},
    {"viola", "Viola"},
    {"cello", "Cello"},
}};
constexpr std::array<SectionSpec, 3> kStringQuartetSections{{
    {"Exposition", 12},
    {"Development", 12},
    {"Recapitulation", 8},
}};

constexpr std::array<TemplateSpec, 11> kTemplateSpecs{{
    {
        "blank-score",
        "Blank Score",
        "Single blank electric guitar score in 4/4, C major.",
        TimeSignature(4, 4),
        KeySignature(0, KeyMode::Major),
        120,
        TripletFeel::None,
        8,
        kBlankTracks,
        {},
    },
    {
        "solo-guitar",
        "Solo Guitar",
        "Acoustic steel-string guitar with Intro, Verse and Chorus.",
        TimeSignature(4, 4),
        KeySignature(1, KeyMode::Major),
        108,
        TripletFeel::None,
        16,
        kSoloGuitarTracks,
        kSoloGuitarSections,
    },
    {
        "classical-guitar",
        "Classical Guitar",
        "Nylon-string guitar in 3/4 with Exposition and Development.",
        TimeSignature(3, 4),
        KeySignature(0, KeyMode::Minor),
        92,
        TripletFeel::None,
        16,
        kClassicalGuitarTracks,
        kClassicalGuitarSections,
    },
    {
        "guitar-and-voice",
        "Guitar and Voice",
        "Lead vocal staff paired with acoustic guitar accompaniment.",
        TimeSignature(4, 4),
        KeySignature(1, KeyMode::Major),
        96,
        TripletFeel::None,
        24,
        kGuitarAndVoiceTracks,
        kGuitarAndVoiceSections,
    },
    {
        "bass",
        "Bass",
        "Four-string electric bass in E minor with two groove sections.",
        TimeSignature(4, 4),
        KeySignature(1, KeyMode::Minor),
        100,
        TripletFeel::None,
        16,
        kBassTracks,
        kBassSections,
    },
    {
        "piano",
        "Piano",
        "Grand staff piano score with Theme A and Theme B.",
        TimeSignature(4, 4),
        KeySignature(0, KeyMode::Major),
        104,
        TripletFeel::None,
        16,
        kPianoTracks,
        kPianoSections,
    },
    {
        "guitar-duo",
        "Guitar Duo",
        "Lead electric guitar and rhythm acoustic guitar in D major.",
        TimeSignature(4, 4),
        KeySignature(2, KeyMode::Major),
        116,
        TripletFeel::None,
        24,
        kGuitarDuoTracks,
        kGuitarDuoSections,
    },
    {
        "rock-band",
        "Rock Band",
        "Lead and rhythm guitars, bass and drums with verse/chorus/bridge form.",
        TimeSignature(4, 4),
        KeySignature(1, KeyMode::Minor),
        124,
        TripletFeel::None,
        32,
        kRockBandTracks,
        kRockBandSections,
    },
    {
        "metal-band",
        "Metal Band",
        "Drop-D twin guitars, 5-string bass and drums in D minor.",
        TimeSignature(4, 4),
        KeySignature(-1, KeyMode::Minor),
        160,
        TripletFeel::None,
        32,
        kMetalBandTracks,
        kMetalBandSections,
    },
    {
        "jazz-trio",
        "Jazz Trio",
        "Piano, upright bass and drums with eighth-note swing feel.",
        TimeSignature(4, 4),
        KeySignature(-2, KeyMode::Major),
        132,
        TripletFeel::Eighth,
        32,
        kJazzTrioTracks,
        kJazzTrioSections,
    },
    {
        "string-quartet",
        "String Quartet",
        "Two violins, viola and cello in G major.",
        TimeSignature(4, 4),
        KeySignature(1, KeyMode::Major),
        96,
        TripletFeel::None,
        32,
        kStringQuartetTracks,
        kStringQuartetSections,
    },
}};

constexpr std::array<std::string_view, kTemplateSpecs.size()> kTemplateIds = [] {
    std::array<std::string_view, kTemplateSpecs.size()> ids{};
    for (std::size_t i = 0; i < kTemplateSpecs.size(); ++i) {
        ids[i] = kTemplateSpecs[i].id;
    }
    return ids;
}();

SongTemplate buildTemplate(const TemplateSpec& spec) {
    Song song;
    song.setStartTempo(Tempo(spec.tempoBpm));
    for (const TrackSpec& trackSpec : spec.tracks) {
        const InstrumentPreset* preset = findInstrumentPreset(trackSpec.presetId);
        if (preset == nullptr) {
            throw std::logic_error("Built-in template references unknown instrument preset");
        }
        Track track = Track::fromPreset(*preset);
        track.setName(std::string(trackSpec.trackName));
        if (!trackSpec.tuningOverride.empty() && track.staffCount() > 0 &&
            track.staff(0).isFretted()) {
            track.staff(0).setTuning(Tuning::preset(trackSpec.tuningOverride), 0);
        }
        song.addTrack(std::move(track));
    }

    song.appendMeasures(spec.measures);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        MeasureHeader& header = song.measureHeader(m);
        header.timeSignature = spec.time;
        header.keySignature = spec.key;
        header.tripletFeel = spec.tripletFeel;
    }

    std::size_t cursor = 0;
    for (const SectionSpec& sec : spec.sections) {
        if (cursor < song.measureCount()) {
            song.measureHeader(cursor).section = std::string(sec.name);
        }
        cursor += sec.measures;
    }

    TemplateViewHints hints{};
    hints.showNotation = true;
    hints.showTablature = std::ranges::any_of(spec.tracks, [](const TrackSpec& specItem) {
        const InstrumentPreset* preset = findInstrumentPreset(specItem.presetId);
        return preset != nullptr && preset->kind == InstrumentKind::Fretted;
    });

    SongTemplate tmpl = extractSongTemplate(song, SongTemplateOptions{}, hints,
                                            std::string(spec.name), std::string(spec.description));
    tmpl.id = std::string(spec.id);
    return tmpl;
}

} // namespace

std::span<const std::string_view> builtInSongTemplateIds() noexcept {
    return kTemplateIds;
}

bool isBuiltInSongTemplateId(std::string_view id) noexcept {
    return std::ranges::find(kTemplateIds, id) != kTemplateIds.end();
}

std::optional<SongTemplate> builtInSongTemplate(std::string_view id) {
    const auto it = std::ranges::find(kTemplateSpecs, id, &TemplateSpec::id);
    if (it == kTemplateSpecs.end()) {
        return std::nullopt;
    }
    return buildTemplate(*it);
}

BuiltInTemplateSummary summarizeSongTemplate(const SongTemplate& tmpl) {
    BuiltInTemplateSummary summary;
    summary.id = tmpl.id;
    summary.name = tmpl.name;
    summary.description = tmpl.description;
    summary.trackCount = tmpl.song.trackCount();
    summary.measureCount = tmpl.song.measureCount();
    summary.tempoBpm = static_cast<int>(std::lround(tmpl.song.startTempo().bpm()));
    summary.builtIn = isBuiltInSongTemplateId(tmpl.id);
    summary.included = tmpl.included;
    summary.viewHints = tmpl.viewHints;
    summary.missingSounds = tmpl.missingSounds;

    summary.trackNames.reserve(tmpl.song.trackCount());
    for (std::size_t t = 0; t < tmpl.song.trackCount(); ++t) {
        summary.trackNames.push_back(tmpl.song.track(t).name());
    }

    if (tmpl.song.measureCount() > 0) {
        const MeasureHeader& first = tmpl.song.measureHeader(0);
        summary.timeSignature = first.timeSignature.toString();
        summary.keySignature = first.keySignature.toString();

        for (std::size_t m = 0; m < tmpl.song.measureCount(); ++m) {
            const std::string& label = tmpl.song.measureHeader(m).section;
            if (!label.empty()) {
                if (!summary.sections.empty()) {
                    summary.sections.back().measureCount = m - summary.sections.back().startMeasure;
                }
                BuiltInTemplateSection section;
                section.name = label;
                section.startMeasure = m;
                section.measureCount = 0;
                summary.sections.push_back(std::move(section));
            }
        }
        if (!summary.sections.empty()) {
            summary.sections.back().measureCount =
                tmpl.song.measureCount() - summary.sections.back().startMeasure;
        }
    } else {
        summary.timeSignature = TimeSignature{}.toString();
        summary.keySignature = KeySignature{}.toString();
    }

    return summary;
}

std::vector<BuiltInTemplateSummary> builtInSongTemplateSummaries() {
    std::vector<BuiltInTemplateSummary> out;
    out.reserve(kTemplateSpecs.size());
    for (const TemplateSpec& spec : kTemplateSpecs) {
        out.push_back(summarizeSongTemplate(buildTemplate(spec)));
    }
    return out;
}

std::optional<Song> createSongFromBuiltInTemplate(std::string_view id) {
    const std::optional<SongTemplate> tmpl = builtInSongTemplate(id);
    if (!tmpl) {
        return std::nullopt;
    }
    return instantiateSongTemplate(*tmpl);
}

} // namespace ghostnote::core
