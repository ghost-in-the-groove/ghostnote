// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_report.hpp"

#include <ghostnote/core/names.hpp>

#include "common.hpp"

#include <cstddef>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::cli {

namespace {

// `"name":3`, or `"name":null` without a value.
void writeOptional(JsonWriter& json, std::string_view name,
                   const std::optional<std::size_t>& value) {
    json.key(name);
    if (value) {
        json.value(*value);
    } else {
        json.null();
    }
}

// A track's own measure layouts (ADR-0152): its breaks as `"breaks":[...]` and
// the measures spaced otherwise as `"spacing":[...]`; nothing when it holds none.
void writeMeasureLayouts(JsonWriter& json, const core::MeasureLayouts& layouts) {
    if (!layouts) {
        return;
    }
    const auto list = [&](std::string_view name, auto shown, auto write) {
        bool any = false;
        for (std::size_t m = 0; m < layouts->size(); ++m) {
            if (!shown((*layouts)[m])) {
                continue;
            }
            if (!any) {
                json.key(name).beginArray();
                any = true;
            }
            json.beginObject().field("measure", m);
            write((*layouts)[m]);
            json.endObject();
        }
        if (any) {
            json.endArray();
        }
    };
    list(
        "breaks",
        [](const core::MeasureLayout& layout) { return layout.breakBefore != core::Break::Auto; },
        [&](const core::MeasureLayout& layout) {
            json.field("break", core::nameOf(layout.breakBefore));
        });
    list(
        "spacing",
        [](const core::MeasureLayout& layout) {
            return layout.spacing != core::MeasureLayout::kDefaultSpacing;
        },
        [&](const core::MeasureLayout& layout) {
            json.field("spacing", static_cast<unsigned>(layout.spacing));
        });
}

} // namespace

void writeTracks(JsonWriter& json, const core::Song& song) {
    json.beginArray();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const auto& track = song.track(t);
        std::size_t beats = 0;
        std::size_t notes = 0;
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            for (std::size_t m = 0; m < song.measureCount(); ++m) {
                for (const auto& voice : track.staff(s).measure(m).voices) {
                    beats += voice.beats.size();
                    for (const auto& beat : voice.beats) {
                        notes += beat.notes.size();
                    }
                }
            }
        }
        const core::TrackMix& mix = track.mix();
        const core::Staff& first = track.staff(0);
        const core::Instrument& instrument = track.instrument();
        json.beginObject().field("name", track.name()).field("kind", core::nameOf(instrument.kind));
        if (instrument.kind == core::InstrumentKind::Percussion) {
            json.key("program").null().key("sound").null(); // the kit, whatever the program
        } else {
            json.field("program", instrument.midiProgram)
                .field("sound", core::generalMidiName(instrument.midiProgram)); // ADR-0206
        }
        json.key("mix")
            .beginObject()
            .field("volume", mix.volume)
            .field("pan", mix.pan)
            .field("mute", mix.mute)
            .field("solo", mix.solo)
            .endObject()
            .field("mixChanges", track.mixChanges().size()) // ADR-0191
            .field("colour", track.colour().hex())          // ADR-0419
            .key("tuning");
        if (first.tuning()) {
            json.string(first.tuning()->toString());
        } else {
            json.null();
        }
        json.field("capo", first.capo()).key("tuningChanges").beginArray(); // ADR-0201
        for (std::size_t m = 0; first.tuning() && m < first.measureCount(); ++m) {
            if (const core::SharedOptional<core::Tuning>& tuning = first.measure(m).tuning) {
                json.beginObject()
                    .field("measure", m)
                    .field("tuning", tuning->toString())
                    .endObject();
            }
        }
        json.endArray()
            .field("staves", track.staffCount())
            .field("beats", beats)
            .field("notes", notes);
        writeMeasureLayouts(json, track.measureLayouts());
        json.endObject();
    }
    json.endArray();
}

void writeLoops(JsonWriter& json, const core::Song& song) {
    json.beginArray();
    for (const core::NamedLoop& loop : song.loops()) {
        json.beginObject()
            .field("name", loop.name)
            .field("first", loop.first)
            .field("last", loop.last)
            .endObject();
    }
    json.endArray();
}

void writeHandMoves(JsonWriter& json, const core::HandMoves& moves) {
    json.beginObject()
        .field("shifts", moves.shifts)
        .field("frets", moves.frets)
        .field("stretches", moves.stretches)
        .endObject();
}

std::string handMovesText(const core::HandMoves& moves) {
    return std::format("{} shift{} over {} fret{}, {} stretch{}", moves.shifts,
                       moves.shifts == 1 ? "" : "s", moves.frets, moves.frets == 1 ? "" : "s",
                       moves.stretches, moves.stretches == 1 ? "" : "es");
}

void writeMeasures(JsonWriter& json, const core::Song& song) {
    json.beginArray();
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const auto& header = song.measureHeader(m);
        json.beginObject()
            .field("time", header.timeSignature.toString())
            .field("key", header.keySignature.toString());
        if (header.repeatStart) {
            json.field("repeatStart", true);
        }
        if (header.repeatEnd()) {
            json.field("repeatTimes", header.repeatTimes);
        }
        if (header.alternateEndings != 0) {
            json.key("endings").beginArray();
            for (int time = 1; time <= core::MeasureHeader::kMaxEnding; ++time) {
                if (((header.alternateEndings >> (time - 1)) & 1U) != 0) {
                    json.value(time);
                }
            }
            json.endArray();
        }
        if (header.doubleBar) {
            json.field("doubleBar", true);
        }
        if (header.tripletFeel != core::TripletFeel::None) {
            json.field("tripletFeel", core::nameOf(header.tripletFeel));
        }
        bool signs = false;
        for (const core::NavigationSign sign : core::enumValues<core::NavigationSign>()) {
            if (header.*core::signFlag(sign)) {
                if (!signs) {
                    json.key("signs").beginArray();
                    signs = true;
                }
                json.value(core::nameOf(sign));
            }
        }
        if (signs) {
            json.endArray();
        }
        if (header.jump != core::JumpTo::None) {
            json.field("jump", core::nameOf(header.jump));
            if (header.jumpThen != core::JumpThen::End) {
                json.field("jumpThen", core::nameOf(header.jumpThen));
            }
        }
        // A tempo that starts the measure (ADR-0042); changes inside it are
        // kept but not listed here.
        for (const core::TempoChange& change : header.tempoChanges) {
            if (change.offset == core::Fraction{}) {
                json.field("tempo", change.tempo.bpm());
                if (change.gradual) {
                    json.field("gradual", true); // ADR-0082
                }
            }
        }
        if (!header.section.empty()) {
            json.field("section", header.section);
        }
        // The song's break before the measure and its spacing (ADR-0152); the
        // tracks list their own.
        const core::MeasureLayout layout = song.measureLayout(core::LayoutScope::song(), m);
        if (layout.breakBefore != core::Break::Auto) {
            json.field("break", core::nameOf(layout.breakBefore));
        }
        if (layout.spacing != core::MeasureLayout::kDefaultSpacing) {
            json.field("spacing", static_cast<unsigned>(layout.spacing));
        }
        json.endObject();
    }
    json.endArray();
}

namespace {

bool isVoiceLength(core::IssueKind kind) {
    return kind == core::IssueKind::VoiceIncomplete || kind == core::IssueKind::VoiceOverfull;
}

// The voice an issue of its length is about, and its measure's time signature.
std::pair<const core::Voice&, core::TimeSignature> voiceOf(const core::Song& song,
                                                           const core::Issue& issue) {
    return {song.track(issue.track).staff(issue.staff).measure(issue.measure).voices[issue.voice],
            song.measureHeader(issue.measure).timeSignature};
}

} // namespace

void writeIssues(JsonWriter& json, const core::Song& song, std::span<const core::Issue> issues) {
    json.beginArray();
    for (const auto& issue : issues) {
        json.beginObject()
            .field("kind", core::issueName(issue.kind))
            .field("track", issue.track)
            .field("staff", issue.staff)
            .field("measure", issue.measure)
            .field("voice", issue.voice);
        writeOptional(json, "beat", issue.beat);
        writeOptional(json, "note", issue.note);
        // How much a voice is short (positive) or long (negative), and the
        // rests that would fill a short one (null when none can).
        if (isVoiceLength(issue.kind)) {
            const auto [voice, time] = voiceOf(song, issue);
            json.field("gap", core::voiceGap(voice, time).toString()).key("rests");
            if (const auto rests = core::restsToFill(voice, time)) {
                json.beginArray();
                for (const core::Duration& rest : *rests) {
                    json.value(rest.toString());
                }
                json.endArray();
            } else {
                json.null();
            }
        }
        json.endObject();
    }
    json.endArray();
}

void printSongText(const core::Song& song) {
    const auto& info = song.info();
    const double seconds = song.durationSeconds();
    std::cout << std::format("{}{}: {} track(s), {} measure(s), {}:{:04.1f} at {} bpm\n",
                             info.title.empty() ? "Untitled" : info.title,
                             info.artist.empty() ? "" : " - " + info.artist, song.trackCount(),
                             song.measureCount(), static_cast<int>(seconds) / 60,
                             seconds - (static_cast<int>(seconds) / 60) * 60.0,
                             song.tempoAt(0).bpm());
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const auto& track = song.track(t);
        std::cout << std::format("  track {}: {} ({} {})", t, track.name(), track.staffCount(),
                                 track.staffCount() == 1 ? "staff" : "staves");
        const auto& tuning = track.staff(0).tuning();
        if (tuning) {
            std::cout << std::format(", tuning {}", tuning->toString());
        }
        if (track.staff(0).capo() != 0) {
            std::cout << std::format(", capo {}", track.staff(0).capo());
        }
        for (std::size_t m = 0; tuning && m < track.staff(0).measureCount(); ++m) {
            if (const auto& change = track.staff(0).measure(m).tuning) {
                std::cout << std::format(", {} from measure {}", change->toString(), m);
            }
        }
        if (const core::TrackMix& mix = track.mix(); mix != core::TrackMix{}) {
            std::cout << std::format(", volume {}, pan {}{}{}", jsonNumber(mix.volume),
                                     jsonNumber(mix.pan), mix.mute ? ", muted" : "",
                                     mix.solo ? ", solo" : "");
        }
        if (const std::size_t changes = track.mixChanges().size(); changes > 0) {
            std::cout << std::format(", {} mix {}", changes, changes == 1 ? "change" : "changes");
        }
        std::cout << '\n';
    }
    for (const core::NamedLoop& loop : song.loops()) {
        std::cout << std::format("  loop {}: measures {} to {}\n", loop.name, loop.first,
                                 loop.last);
    }
    const auto issues = core::validate(song);
    if (issues.empty()) {
        std::cout << "  no issues\n";
    }
    for (const auto& issue : issues) {
        std::cout << "  issue: " << issueText(song, issue) << '\n';
    }
}

std::string issueText(const core::Song& song, const core::Issue& issue) {
    std::string text =
        std::format("{} (track {}, staff {}, measure {}, voice {})", core::issueName(issue.kind),
                    issue.track, issue.staff, issue.measure, issue.voice);
    if (isVoiceLength(issue.kind)) {
        const auto [voice, time] = voiceOf(song, issue);
        const core::Fraction gap = core::voiceGap(voice, time);
        if (gap > core::Fraction(0)) {
            text += std::format(": {} short", gap.toString());
            if (const auto rests = core::restsToFill(voice, time)) {
                text += ", rests";
                for (const core::Duration& rest : *rests) {
                    (text += ' ') += rest.toString();
                }
            }
        } else {
            text += std::format(": {} long", (core::Fraction(0) - gap).toString());
        }
    }
    return text;
}

} // namespace ghostnote::cli
