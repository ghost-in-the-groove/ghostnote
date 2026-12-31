// SPDX-License-Identifier: AGPL-3.0-or-later
// What each writer cannot hold, checked in one place. kFeatures() lists the
// parts of the model once, a feature each (a song that uses it, and how to see
// it in a song read back). For every writer that has one (the native file,
// MIDI with and without a channel a string, MusicXML) and every feature the
// writer must either bring it back or name it in its warnings: a feature it
// loses without a word fails here, and so does a loss listed in kKnownLosses
// that is no longer one. A part of the model that no feature exercises fails
// too: every member of the model is bound below, so that one added does not
// compile until it is named there and then fails until a feature writes it (as
// must the keys of the rich song of the native tests, "Every part of the model
// survives"). A new value of an enumeration that a feature iterates is covered
// by itself. Each writer decides when a part or value joins.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/layout_settings.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/song_template.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>

#include "rich_song.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// Every member of the model's classes, in order (ADR-0397).
struct ghostnote::core::Members {
    static auto of(const Song& song) {
        const auto& [info, startTempo, headers, tracks, layouts, settings, loops, recording,
                     busEffects] = song;
        return std::make_tuple(info, startTempo, headers, tracks, layouts, settings, loops,
                               recording, busEffects);
    }

    static auto of(const Track& track) {
        const auto& [name, shortName, icon, colour, playingStyle, variedTakes, doubled, humanTouch,
                     smartArticulations, instrument, staves, mix, mixChanges, layouts, effects,
                     sends, rigs, rigChanges] = track;
        return std::make_tuple(name, shortName, icon, colour, playingStyle, variedTakes, doubled,
                               humanTouch, smartArticulations, instrument, staves, mix, mixChanges,
                               layouts, effects, sends, rigs, rigChanges);
    }

    static auto of(const Staff& staff) {
        const auto& [clef, tuning, capo, measures] = staff;
        return std::make_tuple(clef, tuning, capo, measures);
    }
};

namespace core = ghostnote::core;
using core::Beat;
using core::Note;
using core::Song;

namespace {

// ---- The features ---------------------------------------------------------

// One part of the model: a song that uses it, and whether a song has it.
struct Feature {
    std::string name;
    // What a writer's warning says when it drops the feature (any of them,
    // in lower case).
    std::vector<std::string> words;
    std::function<void(Song&)> add;
    std::function<bool(const Song&)> has;
};

// Every song starts as a guitar with two measures of four quarter notes, on
// frets 5 to 8 of the third string.
Song baseSong() {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(2);
    core::Staff& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < 2; ++m) {
        for (int b = 0; b < 4; ++b) {
            staff.measure(m).voices[0].beats.push_back(
                Beat{.duration = core::Duration(core::NoteValue::Quarter),
                     .notes = {Note{.pitch = staff.frettedNoteAt(m, 3, 5 + b).pitch}}});
        }
    }
    return song;
}

core::Staff& staffOf(Song& song, std::size_t track = 0, std::size_t staff = 0) {
    return song.track(track).staff(staff);
}

Beat& beatIn(Song& song, std::size_t measure, std::size_t beat, std::size_t voice = 0) {
    return staffOf(song).measure(measure).voices.at(voice).beats.at(beat);
}

const core::Measure* measureIn(const Song& song, std::size_t measure, std::size_t track = 0,
                               std::size_t staff = 0) {
    if (track >= song.trackCount() || staff >= song.track(track).staffCount() ||
        measure >= song.track(track).staff(staff).measureCount()) {
        return nullptr;
    }
    return &song.track(track).staff(staff).measure(measure);
}

const Beat* beatOf(const Song& song, std::size_t measure, std::size_t beat, std::size_t voice = 0,
                   std::size_t track = 0, std::size_t staff = 0) {
    const core::Measure* found = measureIn(song, measure, track, staff);
    if (found == nullptr || voice >= found->voices.size() ||
        beat >= found->voices[voice].beats.size()) {
        return nullptr;
    }
    return &found->voices[voice].beats[beat];
}

Feature songFeature(std::string name, std::vector<std::string> words,
                    std::function<void(Song&)> add, std::function<bool(const Song&)> has) {
    return {std::move(name), std::move(words), std::move(add), std::move(has)};
}

// A feature of beat `index` of the first measure.
Feature beatFeature(std::string name, std::vector<std::string> words,
                    std::function<void(Beat&)> set, std::function<bool(const Beat&)> test,
                    std::size_t index = 0) {
    return songFeature(
        std::move(name), std::move(words),
        [set = std::move(set), index](Song& song) { set(beatIn(song, 0, index)); },
        [test = std::move(test), index](const Song& song) {
            const Beat* found = beatOf(song, 0, index);
            return found != nullptr && test(*found);
        });
}

// A feature of the first note of beat `index` of the first measure.
Feature noteFeature(std::string name, std::vector<std::string> words,
                    std::function<void(Note&)> set, std::function<bool(const Note&)> test,
                    std::size_t index = 0) {
    return songFeature(
        std::move(name), std::move(words),
        [set = std::move(set), index](Song& song) { set(beatIn(song, 0, index).notes.at(0)); },
        [test = std::move(test), index](const Song& song) {
            const Beat* found = beatOf(song, 0, index);
            return found != nullptr && !found->notes.empty() && test(found->notes.front());
        });
}

// A feature of measure `index`'s header.
Feature headerFeature(std::string name, std::vector<std::string> words,
                      std::function<void(core::MeasureHeader&)> set,
                      std::function<bool(const core::MeasureHeader&)> test, std::size_t index = 1) {
    return songFeature(
        std::move(name), std::move(words),
        [set = std::move(set), index](Song& song) { set(song.measureHeader(index)); },
        [test = std::move(test), index](const Song& song) {
            return index < song.measureCount() && test(song.measureHeader(index));
        });
}

// A feature of the first track.
Feature trackFeature(std::string name, std::vector<std::string> words,
                     std::function<void(Song&)> add, std::function<bool(const core::Track&)> test) {
    return songFeature(std::move(name), std::move(words), std::move(add),
                       [test = std::move(test)](const Song& song) {
                           return song.trackCount() > 0 && test(song.track(0));
                       });
}

// One feature for each value of an enumeration but its neutral one, `ref`
// being a generic function from the beat or note to the field that holds it.
template <core::NamedEnum E, typename Ref>
void noteValues(std::vector<Feature>& out, const std::string& what,
                const std::vector<std::string>& words, E neutral, Ref ref) {
    for (const E value : core::enumValues<E>()) {
        if (value != neutral) {
            out.push_back(noteFeature(
                std::format("{} {}", what, core::nameOf(value)), words,
                [=](Note& note) { ref(note) = value; },
                [=](const Note& note) { return ref(note) == value; }));
        }
    }
}

template <core::NamedEnum E, typename Ref>
void beatValues(std::vector<Feature>& out, const std::string& what,
                const std::vector<std::string>& words, E neutral, Ref ref) {
    for (const E value : core::enumValues<E>()) {
        if (value != neutral) {
            out.push_back(beatFeature(
                std::format("{} {}", what, core::nameOf(value)), words,
                [=](Beat& beat) { ref(beat.effects) = value; },
                [=](const Beat& beat) { return ref(beat.effects) == value; }));
        }
    }
}

core::Effect gain(double decibels) {
    core::Effect effect = core::Effect::of(core::EffectKind::Utility);
    effect.values[core::UtilityParameter::kGain] = decibels;
    return effect;
}

core::Track presetTrack(const char* preset) {
    return core::Track::fromPreset(*core::findInstrumentPreset(preset));
}

core::Track guitarWith(std::string name, std::optional<core::Tuning> tuning, int capo) {
    core::Track track(std::move(name),
                      core::Instrument{.name = "Electric Guitar",
                                       .kind = core::InstrumentKind::Fretted,
                                       .midiProgram = 27,
                                       .writtenOffset = 12},
                      {core::Staff(core::Clef::Treble8vb, std::move(tuning), capo)});
    return track;
}

// Layout settings, a recording and a rig with no member left as it starts.
core::LayoutSettings chosenLayout() {
    return {.paperWidth = 215.9,
            .paperHeight = 279.4,
            .staffSpace = 1.5,
            .margin = 12.0,
            .density = 120,
            .staffDistance = 5.0,
            .staffInkGap = 1.5,
            .systemDistance = 8.0,
            .systemInkGap = 2.5,
            .lastSystemFill = 0.8};
}

core::RecordingAttachment tapedTake() {
    core::RecordingAttachment take{
        .path = "take.wav",
        .volume = 0.5,
        .muted = true,
        .followsPlayOrder = true,
        .referenceA4Hz = 442.0,
        .syncPoints = {{.recordingSeconds = 0.25},
                       {.measure = 1, .recordingSeconds = 2.5, .position = 0.5, .occurrence = 1}}};
    take.sha256.fill(7);
    return take;
}

core::Rig wiredRig() {
    using core::UtilityParameter;
    const core::Effect utility = gain(-3.0);
    return {.id = 1,
            .name = "Wired",
            .blocks = {{.id = 1, .effect = utility, .from = {core::RigCable::ofInput()}},
                       {.id = 2,
                        .effect = utility,
                        .from = {core::RigCable::ofBlock(1)},
                        .at = core::BoardCell{.x = 2, .y = 1},
                        .follows = {{.parameter = UtilityParameter::kWidth,
                                     .source = core::LaneSource::Wah}}}},
            .nextBlock = 3,
            .trim = -3.0,
            .macros = {{.slot = 1,
                        .name = "Level",
                        .value = 0.25,
                        .targets = {{.block = 1,
                                     .parameter = UtilityParameter::kMonoBelow,
                                     .from = 20.0,
                                     .to = 200.0}},
                        .changes = {{.measure = 1, .value = 1.0}}}},
            .snapshots = {{.slot = 1,
                           .name = "Solo",
                           .values = {{.block = 1, .value = 6.0}},
                           .macros = {{.macro = 1, .value = 0.5}},
                           .switches = {{.block = 2, .bypassed = true}}}}};
}

// Adds a track whose first measure has one quarter note, so that writers that
// leave empty tracks out still have it.
void addTrackWithNote(Song& song, core::Track track) {
    song.addTrack(std::move(track));
    core::Staff& staff = song.track(song.trackCount() - 1).staff(0);
    Note note;
    if (staff.isFretted()) {
        note = staff.frettedNote(3, 5);
    } else if (song.track(song.trackCount() - 1).instrument().kind ==
               core::InstrumentKind::Percussion) {
        note = Note{.pitch = core::Pitch::fromMidi(38)};
    } else {
        note = Note{.pitch = core::Pitch::fromMidi(64)};
    }
    staff.measure(0).voices[0].beats = {
        Beat{.duration = core::Duration(core::NoteValue::Whole), .notes = {note}}};
}

// A drum track whose kit `edit` changes, with one hit in its first measure.
void addDrumsWithKit(Song& song, const std::function<void(core::DrumKit&)>& edit) {
    const core::Track preset = presetTrack("drum-kit");
    core::Instrument instrument = preset.instrument();
    core::DrumKit kit;
    edit(kit);
    instrument.kit = core::SharedOptional<core::DrumKit>(std::move(kit));
    addTrackWithNote(song, core::Track("Drums", std::move(instrument), {preset.staff(0)}));
}

// Whether the kit of the second track satisfies `test`.
bool drumKitHas(const Song& song, const std::function<bool(const core::DrumKit&)>& test) {
    return song.trackCount() > 1 &&
           song.track(1).instrument().kind == core::InstrumentKind::Percussion &&
           song.track(1).instrument().kit && test(*song.track(1).instrument().kit);
}

const std::vector<Feature>& kFeatures() {
    static const std::vector<Feature> features = [] {
        using namespace core;
        std::vector<Feature> list;
        const auto push = [&list](Feature feature) {
            list.push_back(std::move(feature));
        };

        // Song info.
        const std::pair<std::string_view, std::string SongInfo::*> fields[] = {
            {"title", &SongInfo::title},         {"subtitle", &SongInfo::subtitle},
            {"artist", &SongInfo::artist},       {"album", &SongInfo::album},
            {"words", &SongInfo::words},         {"music", &SongInfo::music},
            {"copyright", &SongInfo::copyright}, {"transcriber", &SongInfo::transcriber},
            {"notes", &SongInfo::notes}};
        for (const auto& [field, member] : fields) {
            push(songFeature(
                std::format("song info: {}", field), {"song info", std::string(field)},
                [member](Song& song) { song.info().*member = "Tested"; },
                [member](const Song& song) { return song.info().*member == "Tested"; }));
        }

        // Tempo, meter and key.
        push(songFeature(
            "start tempo", {"tempo"}, [](Song& song) { song.setStartTempo(Tempo(90)); },
            [](const Song& song) { return std::abs(song.startTempo().bpm() - 90.0) < 0.01; }));
        push(headerFeature(
            "tempo change", {"tempo"},
            [](MeasureHeader& header) {
                header.tempoChanges = {TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(100)}};
            },
            [](const MeasureHeader& header) {
                return header.tempoChanges.size() == 1 &&
                       std::abs(header.tempoChanges[0].tempo.bpm() - 100.0) < 0.01;
            }));
        push(headerFeature(
            "gradual tempo change", {"tempo", "gradual"},
            [](MeasureHeader& header) {
                // A gradual change runs to the next one.
                header.tempoChanges = {
                    TempoChange{.offset = Fraction(1, 4), .tempo = Tempo(100), .gradual = true},
                    TempoChange{.offset = Fraction(3, 4), .tempo = Tempo(140)}};
            },
            [](const MeasureHeader& header) {
                return !header.tempoChanges.empty() && header.tempoChanges[0].gradual;
            }));
        push(songFeature(
            "tempo beat unit", {"tempo"},
            [](Song& song) { song.setStartTempo(Tempo(60, Duration(NoteValue::Quarter, 1))); },
            // What counts is the speed: a quarter note's 90 is a dotted quarter's 60.
            [](const Song& song) {
                return std::abs(song.startTempo().wholesPerSecond() - 0.375) < 0.001;
            }));
        push(songFeature(
            "time signature", {"time signature", "meter"},
            [](Song& song) {
                song.measureHeader(1).timeSignature = TimeSignature(3, 4);
                staffOf(song).measure(1).voices[0].beats.pop_back();
            },
            [](const Song& song) {
                return song.measureCount() > 1 &&
                       song.measureHeader(1).timeSignature == TimeSignature(3, 4);
            }));
        push(headerFeature(
            "key signature", {"key"},
            [](MeasureHeader& header) { header.keySignature = KeySignature(2, KeyMode::Minor); },
            [](const MeasureHeader& header) {
                return header.keySignature == KeySignature(2, KeyMode::Minor);
            }));
        push(headerFeature(
            "section name", {"section"}, [](MeasureHeader& header) { header.section = "Chorus"; },
            [](const MeasureHeader& header) { return header.section == "Chorus"; }));
        push(headerFeature(
            "double bar", {"double bar"}, [](MeasureHeader& header) { header.doubleBar = true; },
            [](const MeasureHeader& header) { return header.doubleBar; }, 0));
        for (const TripletFeel feel : enumValues<TripletFeel>()) {
            if (feel != TripletFeel::None) {
                push(headerFeature(
                    std::format("triplet feel {}", nameOf(feel)), {"triplet feel", "swing"},
                    [feel](MeasureHeader& header) { header.tripletFeel = feel; },
                    [feel](const MeasureHeader& header) { return header.tripletFeel == feel; }, 0));
            }
        }

        // Repeats, jumps and signs.
        push(headerFeature(
            "repeat start", {"repeat"}, [](MeasureHeader& header) { header.repeatStart = true; },
            [](const MeasureHeader& header) { return header.repeatStart; }, 0));
        push(headerFeature(
            "repeat end", {"repeat"}, [](MeasureHeader& header) { header.repeatTimes = 3; },
            [](const MeasureHeader& header) { return header.repeatTimes == 3; }));
        push(songFeature(
            "alternate endings", {"repeat", "ending"},
            [](Song& song) {
                song.measureHeader(0).alternateEndings = 0b01;
                song.measureHeader(1).alternateEndings = 0b10;
                song.measureHeader(1).repeatTimes = 2;
            },
            [](const Song& song) {
                return song.measureCount() > 1 && song.measureHeader(0).alternateEndings == 0b01 &&
                       song.measureHeader(1).alternateEndings == 0b10;
            }));
        for (const NavigationSign sign : enumValues<NavigationSign>()) {
            push(headerFeature(
                std::format("sign {}", nameOf(sign)), {"sign", "jump", "repeats", "segno", "coda"},
                [sign](MeasureHeader& header) { header.*signFlag(sign) = true; },
                [sign](const MeasureHeader& header) { return header.*signFlag(sign); }, 0));
        }
        for (const JumpTo jump : enumValues<JumpTo>()) {
            if (jump != JumpTo::None) {
                push(songFeature(
                    std::format("jump {}", nameOf(jump)), {"jump", "repeats"},
                    [jump](Song& song) {
                        song.measureHeader(0).segno = true;
                        song.measureHeader(0).segnoSegno = true;
                        song.measureHeader(1).jump = jump;
                    },
                    [jump](const Song& song) {
                        return song.measureCount() > 1 && song.measureHeader(1).jump == jump;
                    }));
            }
        }
        for (const JumpThen then : enumValues<JumpThen>()) {
            if (then != JumpThen::End) {
                push(songFeature(
                    std::format("jump {}", nameOf(then)), {"jump", "repeats"},
                    [then](Song& song) {
                        song.measureHeader(0).fine = true;
                        song.measureHeader(0).toCoda = true;
                        song.measureHeader(0).toDoubleCoda = true;
                        song.measureHeader(0).coda = true;
                        song.measureHeader(0).doubleCoda = true;
                        song.measureHeader(1).jump = JumpTo::Start;
                        song.measureHeader(1).jumpThen = then;
                    },
                    [then](const Song& song) {
                        return song.measureCount() > 1 && song.measureHeader(1).jumpThen == then;
                    }));
            }
        }
        push(songFeature(
            "named loop", {"loop"},
            [](Song& song) { song.setLoops({NamedLoop{.name = "Verse", .first = 1, .last = 1}}); },
            [](const Song& song) {
                return song.loops().size() == 1 &&
                       song.loops()[0] == NamedLoop{.name = "Verse", .first = 1, .last = 1};
            }));

        // Layout.
        push(songFeature(
            "layout settings", {"layout", "page"},
            [](Song& song) { song.setLayoutSettings(chosenLayout()); },
            [](const Song& song) { return song.layoutSettings() == chosenLayout(); }));
        push(songFeature(
            "system break", {"break", "layout"},
            [](Song& song) {
                std::vector<MeasureLayout> layouts(2);
                layouts[1].breakBefore = Break::System;
                song.setMeasureLayouts(LayoutScope::song(), MeasureLayouts(layouts));
            },
            [](const Song& song) {
                const MeasureLayouts& layouts = song.measureLayouts(LayoutScope::song());
                return layouts && layouts->size() > 1 && (*layouts)[1].breakBefore == Break::System;
            }));
        push(songFeature(
            "measure spacing", {"spacing", "layout"},
            [](Song& song) {
                std::vector<MeasureLayout> layouts(2);
                layouts[1].spacing = 120;
                song.setMeasureLayouts(LayoutScope::song(), MeasureLayouts(layouts));
            },
            [](const Song& song) {
                const MeasureLayouts& layouts = song.measureLayouts(LayoutScope::song());
                return layouts && layouts->size() > 1 && (*layouts)[1].spacing == 120;
            }));
        push(songFeature(
            "track layout", {"break", "layout"},
            [](Song& song) {
                std::vector<MeasureLayout> layouts(2);
                layouts[1].breakBefore = Break::Page;
                song.setMeasureLayouts(LayoutScope::ofTrack(0), MeasureLayouts(layouts));
            },
            [](const Song& song) {
                const MeasureLayouts& layouts = song.measureLayouts(LayoutScope::ofTrack(0));
                return layouts && layouts->size() > 1 && (*layouts)[1].breakBefore == Break::Page;
            }));

        // Tracks and their mix.
        push(trackFeature(
            "track name", {"name"}, [](Song& song) { song.track(0).setName("Rhythm"); },
            [](const Track& track) { return track.name() == "Rhythm"; }));
        push(trackFeature(
            "track program", {"program", "instrument"},
            [](Song& song) { song.track(0).setMidiProgram(30); },
            [](const Track& track) { return track.instrument().midiProgram == 30; }));
        push(trackFeature(
            "track volume", {"volume"},
            [](Song& song) { song.track(0).setMix(TrackMix{.volume = 0.5}); },
            [](const Track& track) { return std::abs(track.mix().volume - 0.5) < 0.01; }));
        push(trackFeature(
            "track pan", {"pan"}, [](Song& song) { song.track(0).setMix(TrackMix{.pan = -0.5}); },
            [](const Track& track) { return std::abs(track.mix().pan + 0.5) < 0.02; }));
        push(trackFeature(
            "track mute", {"mute"},
            [](Song& song) { song.track(0).setMix(TrackMix{.mute = true}); },
            [](const Track& track) { return track.mix().mute; }));
        push(trackFeature(
            "track solo", {"solo"},
            [](Song& song) { song.track(0).setMix(TrackMix{.solo = true}); },
            [](const Track& track) { return track.mix().solo; }));
        push(trackFeature(
            "track mono", {"mono"},
            [](Song& song) { song.track(0).setMix(TrackMix{.mono = true}); },
            [](const Track& track) { return track.mix().mono; }));
        for (const MixParameter parameter : enumValues<MixParameter>()) {
            const bool send =
                parameter == MixParameter::ReverbSend || parameter == MixParameter::DelaySend;
            std::string spaced(nameOf(parameter));
            std::ranges::replace(spaced, '-', ' ');
            // A send that moves is named as a send that stands still is.
            push(trackFeature(
                std::format("{} change", nameOf(parameter)),
                send ? std::vector<std::string>{spaced}
                     : std::vector<std::string>{std::string(nameOf(parameter)), "mix"},
                [parameter](Song& song) {
                    const double value = parameter == MixParameter::Program ? 30.0 : 0.25;
                    song.setMixChanges(
                        0, {MixChange{.measure = 1,
                                      .parameter = parameter,
                                      .value = parameter == MixParameter::Pan ? -0.5 : value}});
                },
                [parameter](const Track& track) {
                    return std::ranges::any_of(track.mixChanges(), [&](const MixChange& change) {
                        return change.parameter == parameter;
                    });
                }));
        }
        push(trackFeature(
            "gradual volume change", {"gradual", "volume"},
            [](Song& song) {
                song.setMixChanges(0, {MixChange{.measure = 1,
                                                 .offset = Fraction(1, 2),
                                                 .parameter = MixParameter::Volume,
                                                 .value = 0.25,
                                                 .gradual = true}});
            },
            [](const Track& track) {
                return std::ranges::any_of(track.mixChanges(), [](const MixChange& change) {
                    return change.gradual && change.offset == Fraction(1, 2);
                });
            }));
        push(trackFeature(
            "track effects", {"effects dropped"},
            [](Song& song) {
                Effect reverb = Effect::of(EffectKind::Reverb);
                reverb.bypassed = true;
                song.setEffects(ChainPlace::ofTrack(0), {gain(-6.0), reverb});
            },
            [](const Track& track) {
                return track.effects().size() == 2 && !track.effects()[0].bypassed &&
                       track.effects()[1].kind == EffectKind::Reverb && track.effects()[1].bypassed;
            }));
        push(trackFeature(
            "effect changes", {"effects dropped"},
            [](Song& song) {
                Effect effect = gain(0.0);
                effect.changes = {{.parameter = UtilityParameter::kWidth, .value = 50.0},
                                  {.measure = 1,
                                   .offset = Fraction(1, 2),
                                   .parameter = UtilityParameter::kWidth,
                                   .value = 150.0,
                                   .gradual = true}};
                song.setEffects(ChainPlace::ofTrack(0), {effect});
            },
            [](const Track& track) {
                return track.effects().size() == 1 && track.effects()[0].changes.size() == 2 &&
                       track.effects()[0].changes[1] ==
                           EffectChange{.measure = 1,
                                        .offset = Fraction(1, 2),
                                        .parameter = UtilityParameter::kWidth,
                                        .value = 150.0,
                                        .gradual = true};
            }));
        push(trackFeature(
            "track rig", {"rig dropped"},
            [](Song& song) {
                core::Rig rig = core::builtinRigs().front().rig;
                rig.id = 1;
                song.setRigs(0, {rig});
            },
            [](const Track& track) { return !track.rigs().empty(); }));
        push(trackFeature(
            "rig wired by hand", {"rig dropped"}, [](Song& song) { song.setRigs(0, {wiredRig()}); },
            [](const Track& track) {
                return track.rigs().size() == 1 && track.rigs()[0] == wiredRig();
            }));
        push(trackFeature(
            "rig change", {"rig dropped"},
            [](Song& song) {
                core::Rig first = core::builtinRigs()[0].rig;
                first.id = 2;
                song.setRigs(0, {first, wiredRig()});
                song.setRigChanges(0, {core::RigChange{.measure = 1,
                                                       .offset = Fraction(1, 2),
                                                       .rig = 1,
                                                       .snapshot = std::uint8_t{1}}});
            },
            [](const Track& track) {
                return track.rigChanges().size() == 1 &&
                       track.rigChanges()[0].offset == Fraction(1, 2) &&
                       track.rigChanges()[0].snapshot == std::uint8_t{1};
            }));
        push(trackFeature(
            "track short name", {"short name"},
            [](Song& song) { song.track(0).setShortName("Gtr"); },
            [](const Track& track) { return track.shortName() == "Gtr"; }));
        push(trackFeature(
            "track icon", {"icon"}, [](Song& song) { song.track(0).setIcon("guitar-acoustic"); },
            [](const Track& track) { return track.icon() == "guitar-acoustic"; }));
        push(trackFeature(
            "playing style", {"playing style"},
            [](Song& song) { song.track(0).setPlayingStyle(core::PlayingStyle::PickDown); },
            [](const Track& track) {
                return track.playingStyle() == core::PlayingStyle::PickDown;
            }));
        push(trackFeature(
            "steady takes", {"playing style"},
            [](Song& song) { song.track(0).setVariedTakes(false); },
            [](const Track& track) { return !track.variedTakes(); }));
        push(trackFeature(
            "doubled track", {"playing style"}, [](Song& song) { song.track(0).setDoubled(true); },
            [](const Track& track) { return track.doubled(); }));
        push(trackFeature(
            "human touch", {"playing style"}, [](Song& song) { song.track(0).setHumanTouch(true); },
            [](const Track& track) { return track.humanTouch(); }));
        push(trackFeature(
            "smart articulations", {"playing style"},
            [](Song& song) { song.track(0).setSmartArticulations(true); },
            [](const Track& track) { return track.smartArticulations(); }));
        push(trackFeature(
            "track colour", {"colour"},
            [](Song& song) { song.track(0).setColour(*core::Colour::parse("#123456")); },
            [](const Track& track) { return track.colour().hex() == "#123456"; }));
        push(songFeature(
            "attached recording", {"recording"}, [](Song& song) { song.setRecording(tapedTake()); },
            [](const Song& song) { return song.recording() == tapedTake(); }));
        push(trackFeature(
            "reverb send", {"reverb send"},
            [](Song& song) { song.track(0).setSends(TrackSends{.reverb = 0.5}); },
            [](const Track& track) { return track.sends().reverb > 0.0; }));
        push(trackFeature(
            "delay send", {"delay send"},
            [](Song& song) { song.track(0).setSends(TrackSends{.delay = 0.5}); },
            [](const Track& track) { return track.sends().delay > 0.0; }));
        for (const Bus bus : enumValues<Bus>()) {
            push(songFeature(
                std::format("{} bus effects", nameOf(bus)),
                {std::format("{} effects dropped", nameOf(bus))},
                [bus](Song& song) { song.setEffects(ChainPlace::ofBus(bus), {gain(-6.0)}); },
                [bus](const Song& song) {
                    return !song.effects(ChainPlace::ofBus(bus)).empty() &&
                           song.effects(ChainPlace::ofBus(bus))[0].kind == EffectKind::Utility;
                }));
        }

        // Instruments and staves.
        push(songFeature(
            "Guitar Pro sounds", {"guitar pro sounds"},
            [](Song& song) {
                const core::Track preset = presetTrack("electric-guitar");
                core::Instrument instrument = preset.instrument();
                instrument.gpSounds = core::SharedOptional<core::GpSounds>(
                    core::GpSounds{{.program = 27, .patch = "Patch", .name = "Sound"}});
                addTrackWithNote(song,
                                 core::Track("Sounds", std::move(instrument), {preset.staff(0)}));
            },
            [](const Song& song) {
                return song.trackCount() > 1 && song.track(1).instrument().gpSounds.hasValue();
            }));
        push(songFeature(
            "drum note source", {"sources"},
            [](Song& song) {
                addDrumsWithKit(song, [](core::DrumKit& kit) {
                    kit.sources = {
                        {.piece = "Snare", .technique = "Hit", .midi = 38, .line = 3, .id = 38}};
                });
                song.track(1).staff(0).measure(0).voices[0].beats[0].notes[0].drumSource = 1;
            },
            [](const Song& song) {
                const Beat* beat = beatOf(song, 0, 0, 0, 1);
                return beat != nullptr && !beat->notes.empty() && beat->notes[0].drumSource == 1;
            }));
        push(songFeature(
            "sticking", {"sticking"},
            [](Song& song) {
                addTrackWithNote(song, presetTrack("drum-kit"));
                song.track(1).staff(0).measure(0).voices[0].beats[0].notes[0].effects.sticking =
                    core::Sticking::Right;
            },
            [](const Song& song) {
                const Beat* beat = beatOf(song, 0, 0, 0, 1);
                return beat != nullptr && !beat->notes.empty() &&
                       beat->notes[0].effects.sticking == core::Sticking::Right;
            }));
        push(songFeature(
            "hi-hat opening", {"hi-hat"},
            [](Song& song) {
                addTrackWithNote(song, presetTrack("drum-kit"));
                Note& hat = song.track(1).staff(0).measure(0).voices[0].beats[0].notes[0];
                hat = core::drumNote(42);
                core::setHatPedal(hat, {70});
            },
            [](const Song& song) {
                const Beat* beat = beatOf(song, 0, 0, 0, 1);
                return beat != nullptr && !beat->notes.empty() &&
                       beat->notes[0].effects.hatPedal == core::HatPedal{70};
            }));
        push(songFeature(
            "hi-hat that closes while it rings", {"hi-hat"},
            [](Song& song) {
                addTrackWithNote(song, presetTrack("drum-kit"));
                Note& hat = song.track(1).staff(0).measure(0).voices[0].beats[0].notes[0];
                hat = core::drumNote(46);
                core::setHatPedal(hat, {.value = 10, .to = 120});
            },
            [](const Song& song) {
                const Beat* beat = beatOf(song, 0, 0, 0, 1);
                return beat != nullptr && !beat->notes.empty() &&
                       beat->notes[0].effects.hatPedal == core::HatPedal{.value = 10, .to = 120};
            }));
        push(songFeature(
            "drum track", {"drum", "percussion"},
            [](Song& song) { addTrackWithNote(song, presetTrack("drum-kit")); },
            [](const Song& song) {
                return song.trackCount() > 1 &&
                       song.track(1).instrument().kind == InstrumentKind::Percussion;
            }));
        push(songFeature(
            "drum kit mixer", {"mixer"},
            [](Song& song) {
                addDrumsWithKit(song, [](core::DrumKit& kit) {
                    kit.levels[static_cast<std::size_t>(core::DrumGroup::Snare)] = {
                        .volume = 60, .pan = -20, .mute = true, .solo = true};
                });
            },
            [](const Song& song) {
                return drumKitHas(song, [](const core::DrumKit& kit) {
                    return kit.levels[static_cast<std::size_t>(core::DrumGroup::Snare)] ==
                           core::DrumLevel{.volume = 60, .pan = -20, .mute = true, .solo = true};
                });
            }));
        push(songFeature(
            "drum microphones", {"mixer"},
            [](Song& song) {
                addDrumsWithKit(song, [](core::DrumKit& kit) {
                    kit.microphones = {{.controller = 23, .level = 0},
                                       {.controller = 25, .level = 126}};
                });
            },
            [](const Song& song) {
                return drumKitHas(song, [](const core::DrumKit& kit) {
                    return kit.microphones ==
                           std::vector<core::DrumMicrophone>{{.controller = 23, .level = 0},
                                                             {.controller = 25, .level = 126}};
                });
            }));
        push(songFeature(
            "drum brushes", {"brushes"},
            [](Song& song) {
                addDrumsWithKit(song, [](core::DrumKit& kit) { kit.brushes = true; });
            },
            [](const Song& song) {
                return drumKitHas(song, [](const core::DrumKit& kit) { return kit.brushes; });
            }));
        push(songFeature(
            "drum kit sources", {"sources"},
            [](Song& song) {
                addDrumsWithKit(song, [](core::DrumKit& kit) {
                    kit.sources = {
                        {.piece = "Snare", .technique = "Rim", .midi = 37, .line = 3, .id = 37}};
                });
            },
            [](const Song& song) {
                return drumKitHas(song, [](const core::DrumKit& kit) {
                    return kit.sources.size() == 1 && kit.sources[0].midi == 37 &&
                           kit.sources[0].id == 37;
                });
            }));
        push(songFeature(
            "drum stroke of its own", {"strokes"},
            [](Song& song) {
                addTrackWithNote(song, presetTrack("drum-kit"));
                // A rimshot sounds key 40 and is told from the electric snare by its id.
                Note& hit = song.track(1).staff(0).measure(0).voices[0].beats[0].notes[0];
                hit = core::drumNote(91);
            },
            [](const Song& song) {
                const Beat* beat = beatOf(song, 0, 0, 0, 1);
                return beat != nullptr && !beat->notes.empty() &&
                       beat->notes[0].drumArticulation == 91;
            }));
        push(songFeature(
            "keyboard track with two staves", {"staff", "staves", "keyboard"},
            [](Song& song) {
                addTrackWithNote(song, presetTrack("piano"));
                song.track(1).staff(1).measure(0).voices[0].beats = {
                    Beat{.duration = Duration(NoteValue::Whole),
                         .notes = {Note{.pitch = Pitch::fromMidi(48)}}}};
            },
            [](const Song& song) {
                return song.trackCount() > 1 && song.track(1).staffCount() == 2 &&
                       beatOf(song, 0, 0, 0, 1, 1) != nullptr;
            }));
        push(songFeature(
            "pitched track", {"instrument", "pitched"},
            [](Song& song) { addTrackWithNote(song, presetTrack("violin")); },
            [](const Song& song) {
                return song.trackCount() > 1 &&
                       song.track(1).instrument().kind == InstrumentKind::Pitched;
            }));
        push(songFeature(
            "written offset", {"offset", "transpos"},
            [](Song& song) { addTrackWithNote(song, presetTrack("trumpet")); },
            [](const Song& song) {
                return song.trackCount() > 1 && song.track(1).instrument().writtenOffset == 2;
            }));
        push(songFeature(
            "alternate tuning", {"tuning"},
            [](Song& song) {
                addTrackWithNote(song, guitarWith("Low", Tuning::preset("guitar-drop-d"), 0));
            },
            [](const Song& song) {
                return song.trackCount() > 1 &&
                       song.track(1).staff(0).tuning() == Tuning::preset("guitar-drop-d");
            }));
        push(songFeature(
            "capo", {"capo"},
            [](Song& song) {
                addTrackWithNote(song, guitarWith("Capo", Tuning::preset("guitar"), 2));
            },
            [](const Song& song) {
                return song.trackCount() > 1 && song.track(1).staff(0).capo() == 2;
            }));
        push(songFeature(
            "staff clef", {"clef"}, [](Song& song) { staffOf(song).setClef(Clef::Bass); },
            [](const Song& song) { return song.track(0).staff(0).clef() == Clef::Bass; }));
        push(songFeature(
            "clef change", {"clef"}, [](Song& song) { staffOf(song).measure(1).clef = Clef::Alto; },
            [](const Song& song) {
                return song.track(0).staff(0).measureCount() > 1 &&
                       song.track(0).staff(0).clefAt(1) == Clef::Alto;
            }));
        push(songFeature(
            "tuning change", {"tuning"},
            [](Song& song) {
                core::Staff& staff = staffOf(song);
                staff.measure(1).tuning = SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
                for (std::size_t b = 0; b < 4; ++b) {
                    staff.measure(1).voices[0].beats[b].notes = {
                        staff.frettedNoteAt(1, 3, 5 + static_cast<int>(b))};
                }
            },
            [](const Song& song) {
                const core::Measure* found = measureIn(song, 1);
                return found != nullptr && found->tuning.hasValue();
            }));
        push(songFeature(
            "measure repeat", {"measure repeat", "repeats"},
            [](Song& song) {
                core::Staff& staff = staffOf(song);
                staff.measure(1).voices[0].beats = staff.measure(0).voices[0].beats;
                staff.measure(1).repeat = MeasureRepeat::One;
            },
            [](const Song& song) {
                const core::Measure* found = measureIn(song, 1);
                return found != nullptr && found->repeat == MeasureRepeat::One;
            }));

        // Rhythm and what stands on a beat.
        push(songFeature(
            "tuplet", {"tuplet", "durations"},
            [](Song& song) {
                auto& beats = staffOf(song).measure(0).voices[0].beats;
                Beat triplet = beats[0];
                triplet.duration = *Duration::parse("8*3:2");
                beats.insert(beats.begin(), {triplet, triplet});
                beats[2].duration = triplet.duration;
            },
            [](const Song& song) {
                const Beat* found = beatOf(song, 0, 0);
                return found != nullptr && found->duration == *Duration::parse("8*3:2");
            }));
        push(songFeature(
            "dotted note", {"dotted", "durations"},
            [](Song& song) {
                auto& beats = staffOf(song).measure(0).voices[0].beats;
                beats[0].duration = *Duration::parse("4.");
                beats[1].duration = *Duration::parse("8");
            },
            [](const Song& song) {
                const Beat* found = beatOf(song, 0, 0);
                return found != nullptr && found->duration == *Duration::parse("4.");
            }));
        push(beatFeature(
            "rest", {"rest"}, [](Beat& beat) { beat.notes.clear(); },
            [](const Beat& beat) { return beat.isRest(); }, 1));
        push(beatFeature(
            "chord", {"chord"},
            [](Beat& beat) { beat.notes.push_back(Note{.pitch = Pitch::fromMidi(76)}); },
            [](const Beat& beat) { return beat.notes.size() == 2; }));
        push(songFeature(
            "second voice", {"voice"},
            [](Song& song) {
                staffOf(song).measure(0).voices[1].beats = {
                    Beat{.duration = Duration(NoteValue::Whole),
                         .notes = {Note{.pitch = Pitch::fromMidi(40)}}}};
            },
            [](const Song& song) { return beatOf(song, 0, 0, 1) != nullptr; }));
        push(beatFeature(
            "room before a beat", {"room", "spacing", "layout"}, [](Beat& beat) { beat.room = 6; },
            [](const Beat& beat) { return beat.room == 6; }));
        push(beatFeature(
            "beat text", {"text"},
            [](Beat& beat) { beat.text = SharedOptional<std::string>("let ring"); },
            [](const Beat& beat) { return beat.text.hasValue() && *beat.text == "let ring"; }));
        push(beatFeature(
            "chord symbol", {"chord"},
            [](Beat& beat) {
                beat.chord = SharedOptional<ChordSymbol>(ChordSymbol{.name = "E7", .diagram = {}});
            },
            [](const Beat& beat) { return beat.chord.hasValue() && beat.chord->name == "E7"; }));
        push(beatFeature(
            "chord diagram", {"chord", "diagram"},
            [](Beat& beat) {
                beat.chord = SharedOptional<ChordSymbol>(ChordSymbol{
                    .name = "E7",
                    .diagram = ChordDiagram{.firstFret = 1, .frets = {0, 3, 1, 0, 2, 0}}});
            },
            [](const Beat& beat) {
                return beat.chord.hasValue() && beat.chord->diagram.has_value();
            }));
        push(beatFeature(
            "lyrics", {"lyric"},
            [](Beat& beat) {
                beat.lyrics = SharedOptional<std::vector<Syllable>>(
                    std::vector<Syllable>{{.text = "la", .hyphen = false}});
            },
            [](const Beat& beat) {
                return beat.lyrics.hasValue() && !beat.lyrics->empty() &&
                       (*beat.lyrics)[0].text == "la";
            }));
        const std::pair<const char*, bool Syllable::*> sung[] = {
            {"hyphen", &Syllable::hyphen},
            {"extender", &Syllable::extend},
            {"end of line", &Syllable::lineEnd}};
        for (const auto& [mark, member] : sung) {
            push(beatFeature(
                std::format("lyric {}", mark), {"lyric"},
                [member](Beat& beat) {
                    Syllable syllable{.text = "la"};
                    syllable.*member = true;
                    beat.lyrics = SharedOptional(std::vector<Syllable>{syllable});
                },
                [member](const Beat& beat) {
                    return beat.lyrics.hasValue() && !beat.lyrics->empty() &&
                           (*beat.lyrics)[0].*member;
                }));
        }
        push(beatFeature(
            "grace note", {"grace"},
            [](Beat& beat) {
                beat.graces = {Grace{.duration = Duration(NoteValue::Sixteenth),
                                     .notes = {Note{.pitch = Pitch::fromMidi(70)}}}};
            },
            [](const Beat& beat) { return !beat.graces.empty(); }));
        push(beatFeature(
            "grace note on the beat", {"grace"},
            [](Beat& beat) {
                beat.graces = {Grace{.duration = Duration(NoteValue::Sixteenth),
                                     .notes = {Note{.pitch = Pitch::fromMidi(70)}},
                                     .onBeat = true}};
            },
            [](const Beat& beat) { return !beat.graces.empty() && beat.graces[0].onBeat; }));

        // What a beat carries.
        push(beatFeature(
            "whammy bar", {"whammy"},
            [](Beat& beat) { beat.effects.whammyBar = BendCurve({{0, 0}, {100, -1200}}); },
            [](const Beat& beat) { return !beat.effects.whammyBar.isEmpty(); }));
        beatValues<PickStroke>(list, "pick stroke", {"pick stroke"}, PickStroke::None,
                               [](auto& e) -> auto& { return e.pickStroke; });
        beatValues<Strum>(list, "strum", {"strum"}, Strum::None,
                          [](auto& e) -> auto& { return e.strum; });
        push(beatFeature(
            "tremolo picking", {"tremolo"},
            [](Beat& beat) { beat.effects.tremoloPicking = NoteValue::ThirtySecond; },
            [](const Beat& beat) { return beat.effects.tremoloPicking.has_value(); }));
        beatValues<BassTechnique>(list, "bass technique", {"bass technique", "slap"},
                                  BassTechnique::None,
                                  [](auto& e) -> auto& { return e.bassTechnique; });
        beatValues<Hairpin>(list, "hairpin", {"hairpin", "crescendo", "diminuendo"}, Hairpin::None,
                            [](auto& e) -> auto& { return e.hairpin; });
        beatValues<Fermata>(list, "fermata", {"fermata"}, Fermata::None,
                            [](auto& e) -> auto& { return e.fermata; });
        push(beatFeature(
            "slur", {"slur"}, [](Beat& beat) { beat.effects.slur = true; },
            [](const Beat& beat) { return beat.effects.slur; }));
        beatValues<Ottava>(list, "octave line", {"octave", "ottava", "8va"}, Ottava::None,
                           [](auto& e) -> auto& { return e.ottava; });
        for (const Pedal pedal : enumValues<Pedal>()) {
            if (pedal != Pedal::None) {
                // A change needs a pedal down before it.
                const std::size_t at = pedal == Pedal::Change ? 1 : 0;
                push(songFeature(
                    std::format("pedal {}", nameOf(pedal)), {"pedal"},
                    [pedal, at](Song& song) {
                        beatIn(song, 0, 0).effects.pedal = Pedal::Down;
                        beatIn(song, 0, at).effects.pedal = pedal;
                    },
                    [pedal, at](const Song& song) {
                        const Beat* found = beatOf(song, 0, at);
                        return found != nullptr && found->effects.pedal == pedal;
                    }));
            }
        }
        beatValues<Breath>(list, "breath", {"breath", "caesura"}, Breath::None,
                           [](auto& e) -> auto& { return e.breath; });
        beatValues<Wah>(list, "wah pedal", {"wah"}, Wah::None,
                        [](auto& e) -> auto& { return e.wah; });
        beatValues<core::Fade>(list, "fade", {"fade"}, core::Fade::None,
                               [](auto& e) -> auto& { return e.fade; });
        beatValues<core::Stress>(list, "stress", {"sforzando", "fortepiano"}, core::Stress::None,
                                 [](auto& e) -> auto& { return e.stress; });
        beatValues<core::PickScrape>(list, "pick scrape", {"pick scrape"}, core::PickScrape::None,
                                     [](auto& e) -> auto& { return e.pickScrape; });
        for (const auto mark : {core::Pizzicato::Pizzicato, core::Pizzicato::Arco}) {
            // Only bowed strings go from one to the other.
            push(songFeature(
                std::format("pizzicato {}", nameOf(mark)), {"pizzicato"},
                [mark](Song& song) {
                    addTrackWithNote(song, presetTrack("violin"));
                    song.track(1).staff(0).measure(0).voices[0].beats[0].effects.pizzicato = mark;
                },
                [mark](const Song& song) {
                    const Beat* beat = beatOf(song, 0, 0, 0, 1);
                    return beat != nullptr && beat->effects.pizzicato == mark;
                }));
        }
        beatValues<Vibrato>(list, "bar vibrato", {"whammy"}, Vibrato::None,
                            [](auto& e) -> auto& { return e.barVibrato; });
        push(beatFeature(
            "golpe", {"golpe"}, [](Beat& beat) { beat.effects.golpe = true; },
            [](const Beat& beat) { return beat.effects.golpe; }));
        push(beatFeature(
            "buzz roll", {"buzz roll"}, [](Beat& beat) { beat.effects.buzzRoll = true; },
            [](const Beat& beat) { return beat.effects.buzzRoll; }));
        for (const core::StrumStyle style : enumValues<core::StrumStyle>()) {
            if (style != core::StrumStyle::Brush) {
                push(beatFeature(
                    std::format("strum style {}", nameOf(style)), {"strum"},
                    [style](Beat& beat) {
                        beat.effects.strum = Strum::Down;
                        beat.effects.strumStyle = style;
                    },
                    [style](const Beat& beat) {
                        return beat.effects.strum != Strum::None &&
                               beat.effects.strumStyle == style;
                    }));
            }
        }
        push(beatFeature(
            "strum timing", {"strum"},
            [](Beat& beat) {
                beat.effects.strum = Strum::Down;
                beat.effects.strumTiming = core::StrumTiming{.ticks = 120, .before = 0};
            },
            [](const Beat& beat) { return beat.effects.strumTiming != core::StrumTiming{}; }));

        // What a note carries.
        push(songFeature(
            "fret position", {"fret"},
            [](Song& song) { beatIn(song, 0, 0).notes[0] = staffOf(song).frettedNote(3, 5); },
            [](const Song& song) {
                const Beat* found = beatOf(song, 0, 0);
                return found != nullptr && !found->notes.empty() &&
                       found->notes[0].position.has_value();
            }));
        push(songFeature(
            "tied note", {"tie"},
            [](Song& song) {
                Note tied = beatIn(song, 0, 0).notes[0];
                tied.effects.tiedFromPrevious = true;
                beatIn(song, 0, 1).notes[0] = tied;
            },
            // MIDI joins the two into one note of two beats' length.
            [](const Song& song) {
                const Beat* first = beatOf(song, 0, 0);
                const Beat* second = beatOf(song, 0, 1);
                return (second != nullptr && !second->notes.empty() &&
                        second->notes[0].effects.tiedFromPrevious) ||
                       (first != nullptr && first->duration == Duration(NoteValue::Half));
            }));
        push(noteFeature(
            "hammer-on and pull-off", {"hammer", "legato"},
            [](Note& note) { note.effects.legatoFromPrevious = true; },
            [](const Note& note) { return note.effects.legatoFromPrevious; }, 1));
        noteValues<SlideIn>(list, "slide in", {"slide"}, SlideIn::None,
                            [](auto& n) -> auto& { return n.effects.slideIn; });
        noteValues<SlideOut>(list, "slide out", {"slide"}, SlideOut::None,
                             [](auto& n) -> auto& { return n.effects.slideOut; });
        noteValues<Vibrato>(list, "vibrato", {"vibrato"}, Vibrato::None,
                            [](auto& n) -> auto& { return n.effects.vibrato; });
        const std::pair<std::string_view, BendCurve> bends[] = {
            {"bend", BendCurve::bend(200)},
            {"bend and release", BendCurve::bendRelease(200)},
            {"pre-bend", BendCurve::preBend(100)},
            {"pre-bend and release", BendCurve::preBendRelease(100)}};
        for (const auto& [name, curve] : bends) {
            push(noteFeature(
                std::string(name), {"bend"}, [curve](Note& note) { note.effects.bend = curve; },
                [](const Note& note) { return !note.effects.bend.isEmpty(); }));
        }
        push(noteFeature(
            "palm mute", {"palm mute"}, [](Note& note) { note.effects.palmMute = true; },
            [](const Note& note) { return note.effects.palmMute; }));
        push(noteFeature(
            "dead note", {"dead note"}, [](Note& note) { note.effects.deadNote = true; },
            [](const Note& note) { return note.effects.deadNote; }));
        push(noteFeature(
            "ghost note", {"ghost"}, [](Note& note) { note.effects.ghost = true; },
            [](const Note& note) { return note.effects.ghost; }));
        push(noteFeature(
            "let ring", {"let ring"}, [](Note& note) { note.effects.letRing = true; },
            [](const Note& note) { return note.effects.letRing; }));
        push(noteFeature(
            "staccato", {"staccato"}, [](Note& note) { note.effects.staccato = true; },
            [](const Note& note) { return note.effects.staccato; }));
        push(noteFeature(
            "staccatissimo", {"staccatissimo"},
            [](Note& note) { note.effects.staccatissimo = true; },
            [](const Note& note) { return note.effects.staccatissimo; }));
        push(noteFeature(
            "tenuto", {"tenuto"}, [](Note& note) { note.effects.tenuto = true; },
            [](const Note& note) { return note.effects.tenuto; }));
        noteValues<Accent>(list, "accent", {"accent"}, Accent::None,
                           [](auto& n) -> auto& { return n.effects.accent; });
        noteValues<Dynamic>(list, "dynamic", {"dynamic", "velocity"}, Dynamic::MF,
                            [](auto& n) -> auto& { return n.effects.dynamic; });
        noteValues<Ornament>(list, "ornament", {"ornament", "mordent", "turn"}, Ornament::None,
                             [](auto& n) -> auto& { return n.effects.ornament; });
        push(noteFeature(
            "fingering", {"finger"}, [](Note& note) { note.effects.fingering = Finger::Index; },
            [](const Note& note) { return note.effects.fingering == Finger::Index; }));
        push(noteFeature(
            "plucking finger", {"pluck", "finger"},
            [](Note& note) { note.effects.pluck = Finger::Ring; },
            [](const Note& note) { return note.effects.pluck == Finger::Ring; }));
        push(noteFeature(
            "trill", {"trill"},
            [](Note& note) {
                note.effects.trill = Trill{.semitones = 2, .speed = NoteValue::Sixteenth};
            },
            [](const Note& note) { return note.effects.trill.isTrill(); }));
        for (const HarmonicKind kind : enumValues<HarmonicKind>()) {
            if (kind != HarmonicKind::None) {
                push(noteFeature(
                    std::format("harmonic {}", nameOf(kind)), {"harmonic"},
                    [kind](Note& note) {
                        note.effects.harmonic = Harmonic{.kind = kind, .fretTenths = 120};
                    },
                    [kind](const Note& note) { return note.effects.harmonic.kind == kind; }));
            }
        }
        for (const VelocityMode mode : enumValues<VelocityMode>()) {
            if (mode != VelocityMode::Dynamic) {
                push(noteFeature(
                    std::format("velocity {}", nameOf(mode)), {"velocity", "dynamic"},
                    [mode](Note& note) {
                        note.effects.velocity =
                            NoteVelocity{.mode = mode,
                                         .value = static_cast<std::int8_t>(
                                             mode == VelocityMode::Offset ? 15 : 110)};
                    },
                    // An offset from the dynamic comes back as the velocity it made.
                    [mode](const Note& note) {
                        return mode == VelocityMode::Offset ? note.effects.velocity.isCustom()
                                                            : note.effects.velocity.mode == mode;
                    }));
            }
        }
        push(noteFeature(
            "played start offset", {"played timing", "timing"},
            [](Note& note) { note.effects.timing.startOffset = 30; },
            [](const Note& note) { return note.effects.timing.startOffset != 0; }));
        push(noteFeature(
            "played length", {"played timing", "timing"},
            [](Note& note) { note.effects.timing.playedLength = 200; },
            [](const Note& note) { return note.effects.timing.playedLength != 0; }));
        return list;
    }();
    return features;
}

// ---- The writers ----------------------------------------------------------

struct RoundTrip {
    std::optional<Song> back;
    std::vector<std::string> warnings;
    std::string failure;
};

struct Writer {
    std::string name;
    std::function<RoundTrip(const Song&)> roundTrip;
};

std::span<const std::uint8_t> bytesOf(const std::string& data) {
    return {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()};
}

RoundTrip viaNative(const Song& song) {
    auto back = ghostnote::io::songFromJson(ghostnote::io::songToJson(song));
    if (!back) {
        return {.back = std::nullopt, .warnings = {}, .failure = back.error().message};
    }
    return {.back = std::move(*back), .warnings = {}, .failure = {}};
}

RoundTrip viaMidi(const Song& song, bool stringChannels) {
    const ghostnote::io::MidiOptions options{.threads = 1, .stringChannels = stringChannels};
    ghostnote::io::ExportResult exported = ghostnote::io::exportMidi(song, options);
    auto back = ghostnote::io::importMidi(bytesOf(exported.data), options);
    if (!back) {
        return {.back = std::nullopt,
                .warnings = ghostnote::core::toStrings(exported.warnings),
                .failure = back.error().message};
    }
    return {.back = std::move(back->song),
            .warnings = ghostnote::core::toStrings(exported.warnings),
            .failure = {}};
}

RoundTrip viaMusicXml(const Song& song) {
    ghostnote::io::ExportResult exported = ghostnote::io::exportMusicXml(song, {.threads = 1});
    auto back = ghostnote::io::importMusicXmlBytes(bytesOf(exported.data));
    if (!back) {
        return {.back = std::nullopt,
                .warnings = ghostnote::core::toStrings(exported.warnings),
                .failure = back.error().message};
    }
    return {.back = std::move(back->song),
            .warnings = ghostnote::core::toStrings(exported.warnings),
            .failure = {}};
}

RoundTrip viaMidiChannels(const Song& song) {
    return viaMidi(song, false);
}

RoundTrip viaMidiStringChannels(const Song& song) {
    return viaMidi(song, true);
}

const std::vector<Writer>& kWriters() {
    static const std::vector<Writer> writers = {
        {"native", viaNative},
        {"midi", viaMidiChannels},
        {"midi strings", viaMidiStringChannels},
        {"musicxml", viaMusicXml},
    };
    return writers;
}

// ---- What each writer is known to lose without a word ----------------------

struct KnownLosses {
    std::string_view writer;
    std::vector<std::string_view> features;
};

// Losses nobody has fixed yet, each to be removed from here with its fix: a
// loss that is no longer one fails the suite.
//
// MIDI export (src/io/src/midi_export.cpp, reportDropped()) names none of
// these. It is being changed by an open pull request (#552, played timing and
// the MIDI export's other fixes), so they wait for it: once it is merged, each
// is either written (played timing, ties, tempo) or named in reportDropped(),
// and its entry goes. Played timing, hairpins, fermatas, slurs, octave lines,
// breaths, fingering, beat text, chord symbols, repeats and signs, triplet
// feels, clefs and tunings, grace notes (they sound, but as notes of their own)
// and the loops are notation MIDI holds no place for; the gradual changes of
// tempo and volume come back as steps.
//
// The Guitar Pro sounds say where an instrument's sound came from, to match it
// with a local library (ADR-0472): no other format is expected to mention them.
const std::vector<KnownLosses>& kKnownLosses() {
    static const std::vector<KnownLosses> losses = {
        {"midi",
         {"Guitar Pro sounds",
          "gradual tempo change",
          "double bar",
          "triplet feel eighth",
          "triplet feel sixteenth",
          "triplet feel dotted-eighth",
          "triplet feel dotted-sixteenth",
          "triplet feel scottish-eighth",
          "triplet feel scottish-sixteenth",
          "repeat start",
          "sign segno",
          "sign segno-segno",
          "sign coda",
          "sign double-coda",
          "sign fine",
          "sign to-coda",
          "sign to-double-coda",
          "named loop",
          "gradual volume change",
          "alternate tuning",
          "staff clef",
          "clef change",
          "tuning change",
          "measure repeat",
          "room before a beat",
          "beat text",
          "chord symbol",
          "chord diagram",
          "grace note",
          "grace note on the beat",
          "hairpin crescendo",
          "hairpin diminuendo",
          "fermata short",
          "fermata normal",
          "fermata long",
          "slur",
          "octave line 8va",
          "octave line 8vb",
          "octave line 15ma",
          "octave line 15mb",
          "breath comma",
          "breath caesura",
          "fingering",
          "plucking finger",
          "played start offset",
          "played length"}},
        {"midi strings",
         {"Guitar Pro sounds",
          "gradual tempo change",
          "double bar",
          "triplet feel eighth",
          "triplet feel sixteenth",
          "triplet feel dotted-eighth",
          "triplet feel dotted-sixteenth",
          "triplet feel scottish-eighth",
          "triplet feel scottish-sixteenth",
          "repeat start",
          "sign segno",
          "sign segno-segno",
          "sign coda",
          "sign double-coda",
          "sign fine",
          "sign to-coda",
          "sign to-double-coda",
          "named loop",
          "gradual volume change",
          "staff clef",
          "clef change",
          "measure repeat",
          "room before a beat",
          "beat text",
          "chord symbol",
          "chord diagram",
          "grace note",
          "grace note on the beat",
          "whammy bar",
          "bar vibrato slight",
          "bar vibrato wide",
          "hairpin crescendo",
          "hairpin diminuendo",
          "fermata short",
          "fermata normal",
          "fermata long",
          "slur",
          "octave line 8va",
          "octave line 8vb",
          "octave line 15ma",
          "octave line 15mb",
          "pedal change",
          "breath comma",
          "breath caesura",
          "slide in from-below",
          "slide in from-above",
          "slide out shift",
          "slide out legato",
          "slide out downwards",
          "slide out upwards",
          "vibrato slight",
          "vibrato wide",
          "bend",
          "bend and release",
          "pre-bend",
          "pre-bend and release",
          "fingering",
          "plucking finger",
          "played start offset",
          "played length"}},
        {"musicxml", {"Guitar Pro sounds"}},
    };
    return losses;
}

bool isKnown(std::string_view writer, std::string_view feature) {
    return std::ranges::any_of(kKnownLosses(), [&](const KnownLosses& known) {
        return known.writer == writer &&
               std::ranges::find(known.features, feature) != known.features.end();
    });
}

std::string lower(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    return result;
}

bool says(const std::vector<std::string>& warnings, const std::vector<std::string>& words) {
    return std::ranges::any_of(warnings, [&](const std::string& warning) {
        const std::string text = lower(warning);
        return std::ranges::any_of(words, [&](const std::string& word) {
            return text.find(lower(word)) != std::string::npos;
        });
    });
}

// The names of the features `writer` loses without a word, with why.
std::vector<std::string> silentLosses(const Writer& writer) {
    std::vector<std::string> lost;
    for (const Feature& feature : kFeatures()) {
        Song song = baseSong();
        feature.add(song);
        const RoundTrip result = writer.roundTrip(song);
        const bool kept = result.back.has_value() && feature.has(*result.back);
        if (!kept && !says(result.warnings, feature.words)) {
            lost.push_back(feature.name);
        }
    }
    return lost;
}

std::string joined(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) {
        text += (text.empty() ? "" : "\n  ") + name;
    }
    return text;
}

} // namespace

TEST_CASE("Conformance features: each is in a song that uses it and in no other",
          "[io][conformance]") {
    const Song base = baseSong();
    std::set<std::string> names;
    for (const Feature& feature : kFeatures()) {
        INFO(feature.name);
        CHECK(names.insert(feature.name).second);
        CHECK_FALSE(feature.words.empty());
        CHECK_FALSE(feature.has(base));
        Song song = baseSong();
        feature.add(song);
        CHECK(feature.has(song));
    }
}

TEST_CASE("Conformance: a song with none of the features is written without a warning",
          "[io][conformance]") {
    for (const Writer& writer : kWriters()) {
        INFO(writer.name);
        const RoundTrip result = writer.roundTrip(baseSong());
        CHECK(result.failure.empty());
        CHECK(result.warnings.empty());
    }
}

TEST_CASE("Conformance: the native file keeps every feature", "[io][conformance]") {
    const std::vector<std::string> lost = silentLosses(kWriters().front());
    INFO("lost by the native file:\n  " << joined(lost));
    CHECK(lost.empty());
}

// The template extractor builds its song part by part, so it can lose one as a
// writer can.
TEST_CASE("Conformance: a template with everything in keeps every feature", "[io][conformance]") {
    constexpr core::SongTemplateOptions kEverything{.includeSound = true, .includeMusic = true};
    for (const Feature& feature : kFeatures()) {
        INFO(feature.name);
        Song song = baseSong();
        feature.add(song);
        const Song kept = core::extractSongTemplate(song, kEverything).song;
        // What a template leaves out (ADR-0439): whose song it is, its recording.
        song.info() = core::SongInfo{};
        song.setRecording(std::nullopt);
        CHECK(kept == song);
    }
}

TEST_CASE("Conformance: every writer keeps each feature or names it in its warnings",
          "[io][conformance]") {
    for (const Writer& writer : kWriters()) {
        const std::vector<std::string> lost = silentLosses(writer);
        std::vector<std::string> unexpected;
        std::vector<std::string> stale;
        for (const std::string& name : lost) {
            if (!isKnown(writer.name, name)) {
                unexpected.push_back(name);
            }
        }
        for (const KnownLosses& known : kKnownLosses()) {
            for (const std::string_view feature : known.features) {
                if (known.writer == writer.name &&
                    std::ranges::find(lost, std::string(feature)) == lost.end()) {
                    stale.emplace_back(feature);
                }
            }
        }
        INFO(writer.name << " loses without a word:\n  " << joined(unexpected));
        CHECK(unexpected.empty());
        INFO(writer.name << " no longer loses (remove from kKnownLosses):\n  " << joined(stale));
        CHECK(stale.empty());
    }
}

namespace {

// Which members of a kind, by their place in its list, some song holds with a
// value other than the one they start with.
struct Seen {
    std::vector<bool> members;

    template <typename... T>
    void note(const std::tuple<T...>& value, const std::tuple<T...>& start) {
        members.resize(sizeof...(T));
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            ((members[I] = members[I] || !(std::get<I>(value) == std::get<I>(start))), ...);
        }(std::index_sequence_for<T...>{});
    }

    [[nodiscard]] std::string missing() const {
        std::string text;
        for (std::size_t i = 0; i < members.size(); ++i) {
            if (!members[i]) {
                text += std::format(" {}", i + 1);
            }
        }
        return text;
    }
};

auto partsOf(const core::SongInfo& info) {
    const auto& [title, subtitle, artist, album, words, music, copyright, transcriber, notes] =
        info;
    return std::make_tuple(title, subtitle, artist, album, words, music, copyright, transcriber,
                           notes);
}

auto partsOf(const core::MeasureHeader& header) {
    const auto& [time, key, tempos, repeatStart, repeatTimes, endings, doubleBar, feel, segno,
                 segnoSegno, coda, doubleCoda, fine, toCoda, toDoubleCoda, jump, jumpThen,
                 section] = header;
    return std::make_tuple(time, key, tempos, repeatStart, repeatTimes, endings, doubleBar, feel,
                           segno, segnoSegno, coda, doubleCoda, fine, toCoda, toDoubleCoda, jump,
                           jumpThen, section);
}

auto partsOf(const core::Instrument& instrument) {
    const auto& [name, kind, program, offset, kit, gpSounds] = instrument;
    return std::make_tuple(name, kind, program, offset, kit, gpSounds);
}

auto partsOf(const core::DrumKit& kit) {
    const auto& [sources, levels, brushes, microphones] = kit;
    return std::make_tuple(sources, levels, brushes, microphones);
}

auto partsOf(const core::Measure& measure) {
    const auto& [voices, tuning, clef, repeat] = measure;
    return std::make_tuple(voices, tuning, clef, repeat);
}

auto partsOf(const Beat& beat) {
    const auto& [duration, room, notes, effects, graces, chord, text, lyrics] = beat;
    return std::make_tuple(duration, room, notes, effects, graces, chord, text, lyrics);
}

auto partsOf(const core::Grace& grace) {
    const auto& [duration, notes, onBeat] = grace;
    return std::make_tuple(duration, notes, onBeat);
}

auto partsOf(const Note& note) {
    const auto& [pitch, position, articulation, source, effects] = note;
    return std::make_tuple(pitch, position, articulation, source, effects);
}

auto partsOf(const core::BeatEffects& effects) {
    const auto& [whammyBar, pickStroke, strum, tremolo, bass, hairpin, fermata, slur, ottava, pedal,
                 breath, wah, strumTiming, strumStyle, fade, stress, pickScrape, pizzicato,
                 barVibrato, golpe, buzzRoll] = effects;
    return std::make_tuple(whammyBar, pickStroke, strum, tremolo, bass, hairpin, fermata, slur,
                           ottava, pedal, breath, wah, strumTiming, strumStyle, fade, stress,
                           pickScrape, pizzicato, barVibrato, golpe, buzzRoll);
}

auto partsOf(const core::NoteEffects& effects) {
    const auto& [bend, harmonic, timing, trill, velocity, tied, legato, slideIn, slideOut, vibrato,
                 palmMute, deadNote, ghost, letRing, staccato, staccatissimo, tenuto, accent,
                 dynamic, ornament, fingering, pluck, sticking, hatPedal] = effects;
    return std::make_tuple(bend, harmonic, timing, trill, velocity, bool{tied}, bool{legato},
                           slideIn, slideOut, vibrato, bool{palmMute}, bool{deadNote}, bool{ghost},
                           bool{letRing}, bool{staccato}, bool{staccatissimo}, bool{tenuto}, accent,
                           dynamic, ornament, fingering, pluck, sticking, hatPedal);
}

// What the lists of a song, a track and a measure hold.
auto partsOf(const core::LayoutSettings& settings) {
    const auto& [width, height, space, margin, density, staves, staffInk, systems, systemInk,
                 fill] = settings;
    return std::make_tuple(width, height, space, margin, density, staves, staffInk, systems,
                           systemInk, fill);
}

auto partsOf(const core::RecordingAttachment& recording) {
    const auto& [path, sha256, volume, muted, playOrder, reference, points] = recording;
    return std::make_tuple(path, sha256, volume, muted, playOrder, reference, points);
}

auto partsOf(const core::RecordingSyncAnchor& anchor) {
    const auto& [measure, seconds, position, occurrence] = anchor;
    return std::make_tuple(measure, seconds, position, occurrence);
}

auto partsOf(const core::NamedLoop& loop) {
    const auto& [name, first, last] = loop;
    return std::make_tuple(name, first, last);
}

auto partsOf(const core::TempoChange& change) {
    const auto& [offset, tempo, gradual] = change;
    return std::make_tuple(offset, tempo, gradual);
}

auto partsOf(const core::TrackMix& mix) {
    const auto& [volume, pan, mute, solo, mono] = mix;
    return std::make_tuple(volume, pan, mute, solo, mono);
}

auto partsOf(const core::MixChange& change) {
    const auto& [measure, offset, parameter, value, gradual] = change;
    return std::make_tuple(measure, offset, parameter, value, gradual);
}

auto partsOf(const core::TrackSends& sends) {
    const auto& [reverb, delay] = sends;
    return std::make_tuple(reverb, delay);
}

auto partsOf(const core::Effect& effect) {
    const auto& [kind, bypassed, id, values, changes] = effect;
    return std::make_tuple(kind, bypassed, id, values, changes);
}

auto partsOf(const core::EffectChange& change) {
    const auto& [measure, offset, parameter, value, gradual] = change;
    return std::make_tuple(measure, offset, parameter, value, gradual);
}

auto partsOf(const core::Rig& rig) {
    const auto& [id, name, blocks, nextBlock, trim, macros, snapshots] = rig;
    return std::make_tuple(id, name, blocks, nextBlock, trim, macros, snapshots);
}

auto partsOf(const core::RigBlock& block) {
    const auto& [id, effect, from, at, follows, files, circuit] = block;
    return std::make_tuple(id, effect, from, at, follows, files, circuit);
}

auto partsOf(const core::RigMacro& macro) {
    const auto& [slot, name, value, targets, changes] = macro;
    return std::make_tuple(slot, name, value, targets, changes);
}

auto partsOf(const core::MacroTarget& target) {
    const auto& [block, parameter, from, to] = target;
    return std::make_tuple(block, parameter, from, to);
}

auto partsOf(const core::RigSnapshot& snapshot) {
    const auto& [slot, name, values, macros, switches] = snapshot;
    return std::make_tuple(slot, name, values, macros, switches);
}

auto partsOf(const core::RigChange& change) {
    const auto& [measure, offset, rig, snapshot] = change;
    return std::make_tuple(measure, offset, rig, snapshot);
}

auto partsOf(const core::DrumSource& source) {
    const auto& [piece, technique, midi, line, id] = source;
    return std::make_tuple(piece, technique, midi, line, id);
}

auto partsOf(const core::DrumLevel& level) {
    const auto& [volume, pan, mute, solo] = level;
    return std::make_tuple(volume, pan, mute, solo);
}

auto partsOf(const core::DrumMicrophone& microphone) {
    const auto& [controller, level] = microphone;
    return std::make_tuple(controller, level);
}

auto partsOf(const core::ChordSymbol& chord) {
    const auto& [name, diagram] = chord;
    return std::make_tuple(name, diagram);
}

auto partsOf(const core::Syllable& syllable) {
    const auto& [text, hyphen, extend, lineEnd] = syllable;
    return std::make_tuple(text, hyphen, extend, lineEnd);
}

// The members some feature's song gives a value of its own, kind by kind.
struct Coverage {
    Seen song, track, staff, info, header, instrument, kit, measure, beat, grace, note, beatEffects,
        noteEffects;
    std::map<std::string_view, Seen> listed; // what the lists hold

    template <typename T>
    void list(std::string_view kind, const T& value) {
        listed[kind].note(partsOf(value), partsOf(T{}));
    }

    void addEffects(const std::vector<core::Effect>& effects) {
        for (const core::Effect& effect : effects) {
            list("Effect", effect);
            for (const core::EffectChange& change : effect.changes) {
                list("EffectChange", change);
            }
        }
    }

    void addLists(const Song& value) {
        list("LayoutSettings", value.layoutSettings());
        std::ranges::for_each(value.loops(), [this](const auto& each) { list("NamedLoop", each); });
        if (value.recording()) {
            list("RecordingAttachment", *value.recording());
            for (const core::RecordingSyncAnchor& anchor : value.recording()->syncPoints) {
                list("RecordingSyncAnchor", anchor);
            }
        }
        for (std::size_t m = 0; m < value.measureCount(); ++m) {
            for (const core::TempoChange& change : value.measureHeader(m).tempoChanges) {
                list("TempoChange", change);
            }
        }
        for (const core::Bus bus : core::enumValues<core::Bus>()) {
            addEffects(value.effects(core::ChainPlace::ofBus(bus)));
        }
        for (std::size_t t = 0; t < value.trackCount(); ++t) {
            const core::Track& found = value.track(t);
            list("TrackMix", found.mix());
            list("TrackSends", found.sends());
            addEffects(found.effects());
            for (const core::MixChange& change : found.mixChanges()) {
                list("MixChange", change);
            }
            for (const core::RigChange& change : found.rigChanges()) {
                list("RigChange", change);
            }
            for (const core::Rig& rig : found.rigs()) {
                list("Rig", rig);
                for (const core::RigBlock& block : rig.blocks) {
                    list("RigBlock", block);
                }
                for (const core::RigMacro& macro : rig.macros) {
                    list("RigMacro", macro);
                    for (const core::MacroTarget& target : macro.targets) {
                        list("MacroTarget", target);
                    }
                }
                for (const core::RigSnapshot& snapshot : rig.snapshots) {
                    list("RigSnapshot", snapshot);
                }
            }
            if (const auto& drums = found.instrument().kit) {
                for (const core::DrumSource& source : drums->sources) {
                    list("DrumSource", source);
                }
                for (const core::DrumLevel& level : drums->levels) {
                    list("DrumLevel", level);
                }
                for (const core::DrumMicrophone& microphone : drums->microphones) {
                    list("DrumMicrophone", microphone);
                }
            }
        }
    }

    void add(const Note& value) {
        note.note(partsOf(value), partsOf(Note{}));
        noteEffects.note(partsOf(value.effects), partsOf(core::NoteEffects{}));
    }

    void add(const Beat& value) {
        beat.note(partsOf(value), partsOf(Beat{}));
        beatEffects.note(partsOf(value.effects), partsOf(core::BeatEffects{}));
        std::ranges::for_each(value.notes, [this](const Note& found) { add(found); });
        for (const core::Grace& found : value.graces) {
            grace.note(partsOf(found), partsOf(core::Grace{}));
        }
        if (value.chord) {
            list("ChordSymbol", *value.chord);
        }
        if (value.lyrics) {
            for (const core::Syllable& syllable : *value.lyrics) {
                list("Syllable", syllable);
            }
        }
    }

    // `value` against `start`, the song a feature starts from.
    void add(const Song& value, const Song& start) {
        using core::Members;
        song.note(Members::of(value), Members::of(start));
        info.note(partsOf(value.info()), partsOf(core::SongInfo{}));
        addLists(value);
        for (std::size_t m = 0; m < value.measureCount(); ++m) {
            header.note(partsOf(value.measureHeader(m)), partsOf(core::MeasureHeader{}));
        }
        for (std::size_t t = 0; t < value.trackCount(); ++t) {
            const core::Track& found = value.track(t);
            track.note(Members::of(found), Members::of(start.track(0)));
            instrument.note(partsOf(found.instrument()), partsOf(core::Instrument{}));
            if (found.instrument().kit) {
                kit.note(partsOf(*found.instrument().kit), partsOf(core::DrumKit{}));
            }
            for (std::size_t s = 0; s < found.staffCount(); ++s) {
                const core::Staff& lines = found.staff(s);
                staff.note(Members::of(lines), Members::of(start.track(0).staff(0)));
                for (std::size_t m = 0; m < lines.measureCount(); ++m) {
                    measure.note(partsOf(lines.measure(m)), partsOf(core::Measure{}));
                    for (const core::Voice& voice : lines.measure(m).voices) {
                        std::ranges::for_each(voice.beats, [this](const Beat& b) { add(b); });
                    }
                }
            }
        }
    }
};

} // namespace

TEST_CASE("Conformance: every member of the model belongs to a feature", "[io][conformance]") {
    const Song base = baseSong();
    Coverage coverage;
    coverage.add(base, base);
    for (const Feature& feature : kFeatures()) {
        Song song = baseSong();
        feature.add(song);
        coverage.add(song, base);
    }
    const std::pair<const char*, const Seen*> kinds[] = {{"Song", &coverage.song},
                                                         {"Track", &coverage.track},
                                                         {"Staff", &coverage.staff},
                                                         {"SongInfo", &coverage.info},
                                                         {"MeasureHeader", &coverage.header},
                                                         {"Instrument", &coverage.instrument},
                                                         {"DrumKit", &coverage.kit},
                                                         {"Measure", &coverage.measure},
                                                         {"Beat", &coverage.beat},
                                                         {"Grace", &coverage.grace},
                                                         {"Note", &coverage.note},
                                                         {"BeatEffects", &coverage.beatEffects},
                                                         {"NoteEffects", &coverage.noteEffects}};
    for (const auto& [kind, seen] : kinds) {
        INFO(kind << " members no feature writes (counted from 1, as bound above):"
                  << seen->missing());
        CHECK(seen->missing().empty());
    }
    for (const auto& [kind, seen] : coverage.listed) {
        INFO(kind << " members no feature writes (counted from 1, as bound above):"
                  << seen.missing());
        CHECK(seen.missing().empty());
    }
    CHECK(coverage.listed.size() == 21); // a kind no feature has is not here at all
}

namespace {

// The names of the keys of a JSON text, wherever they are.
std::set<std::string> keysOf(const std::string& json) {
    std::set<std::string> keys;
    for (std::size_t at = 0; at < json.size(); ++at) {
        if (json[at] != '"') {
            continue;
        }
        std::string text;
        for (++at; at < json.size() && json[at] != '"'; ++at) {
            if (json[at] == '\\' && at + 1 < json.size()) {
                ++at;
            }
            text += json[at];
        }
        std::size_t next = at + 1;
        while (next < json.size() && (json[next] == ' ' || json[next] == '\n')) {
            ++next;
        }
        if (next < json.size() && json[next] == ':') {
            keys.insert(text);
        }
    }
    return keys;
}

} // namespace

TEST_CASE("Conformance: every part of the rich song belongs to a feature", "[io][conformance]") {
    const std::set<std::string> base = keysOf(ghostnote::io::songToJson(baseSong()));
    std::set<std::string> claimed = base;
    for (const Feature& feature : kFeatures()) {
        Song song = baseSong();
        feature.add(song);
        const std::set<std::string> keys = keysOf(ghostnote::io::songToJson(song));
        claimed.insert(keys.begin(), keys.end());
    }
    std::vector<std::string> unclaimed;
    for (const std::string& key :
         keysOf(ghostnote::io::songToJson(ghostnote::testing::richSong()))) {
        if (!claimed.contains(key)) {
            unclaimed.push_back(key);
        }
    }
    INFO("keys of the native file that no feature writes (add the feature for each):\n  "
         << joined(unclaimed));
    CHECK(unclaimed.empty());
}
