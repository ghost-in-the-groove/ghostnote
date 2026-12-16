// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters subcommand (ADR-0386): a song played as the app plays it, its
// master, buses or tracks metered through the same rings the app's meters
// read, every frame and the readings worked out as a meter would.
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/steps/values.hpp>

#include "common.hpp"
#include "json_writer.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ghostnote::cli {

namespace {

using audio::kSpectrumBands;
using audio::MeterPoint;
using audio::MeterReading;

constexpr double kInfinity = std::numeric_limits<double>::infinity();

// The bands' nominal centres (IEC 61260), as a reply names them.
constexpr std::array<double, kSpectrumBands> kBandNames{
    20,  25,   31.5, 40,   50,   63,   80,   100,  125,  160,  200,  250,   315,   400,   500,  630,
    800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};

struct MeterOptions {
    std::string file;
    std::vector<std::string> at;
    double from = 0.0;
    std::optional<double> length;
    double every = 0.05;
    std::size_t block = 512;
    bool timeline = false;
    bool spectrum = false;
};

// What a meter read over the whole window.
struct Metered {
    MeterPoint point;
    std::string name;
    std::optional<audio::Meter> meter;
    MeterReading last{};
    double momentaryMax = -kInfinity;
    double shortTermMax = -kInfinity;
    std::array<float, audio::kMeteredEffects> reductionMax{};
    std::size_t effects = 0;
    std::array<core::RigBlockId, audio::kMeteredEffects> blocks{}; // at a rig's output
    // Band by band (multiband dynamics, ADR-0389), and how many bands.
    std::array<std::array<float, audio::kMeteredBands>, audio::kMeteredEffects> bandMax{};
    std::array<std::size_t, audio::kMeteredEffects> bands{};
    std::array<double, kSpectrumBands> power{}; // summed over the reads
    std::size_t spectra = 0;
};

// `--at`'s chain: master, reverb, delay or a track's number.
std::expected<MeterPoint, Failure> chainOf(std::string_view text, const core::Song& song) {
    if (text == "master") {
        return MeterPoint::master();
    }
    if (text == "reverb") {
        return MeterPoint::ofBus(core::Bus::Reverb);
    }
    if (text == "delay") {
        return MeterPoint::ofBus(core::Bus::Delay);
    }
    std::size_t track = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), track);
    if (error != std::errc{} || end != text.data() + text.size() || track >= song.trackCount()) {
        return std::unexpected(Failure{
            .message = std::format("--at: not a point of the mix: {}", text),
            .hint = std::format("--at master|reverb|delay|<track>[:before|after:<effect id>] or "
                                "<track>:rig:<rig id>:in|out|before:<block id>|after:<block id>, "
                                "the tracks from 0 to {}",
                                song.trackCount() == 0 ? 0 : song.trackCount() - 1),
            .valid = {"master", "reverb", "delay"}});
    }
    return MeterPoint::ofTrack(track);
}

// An identifier written out in full, from 1.
std::optional<std::uint32_t> idOf(std::string_view text) {
    std::uint32_t id = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
    return error == std::errc{} && end == text.data() + text.size() && id != 0 ? std::optional(id)
                                                                               : std::nullopt;
}

// `--at`'s point in a rig of track `track` (ADR-0448), `inside` what follows
// "<track>:rig:": "1:in", "1:out", "1:before:3" or "1:after:3".
std::expected<MeterPoint, Failure> rigPointOf(std::string_view text, std::string_view inside,
                                              std::size_t track, const core::Song& song) {
    const auto cut = [&inside]() {
        const std::size_t colon = inside.find(':');
        const std::string_view part = inside.substr(0, colon);
        inside = colon == std::string_view::npos ? std::string_view{} : inside.substr(colon + 1);
        return part;
    };
    const std::optional<std::uint32_t> rigId = idOf(cut());
    const std::string_view side = cut();
    const bool whole = (side == "in" || side == "out") && inside.empty();
    const std::optional<std::uint32_t> blockId =
        side == "before" || side == "after" ? idOf(inside) : std::nullopt;
    if (!rigId || (!whole && !blockId)) {
        return std::unexpected(
            Failure{.message = std::format("--at: not a point in a rig: {}", text),
                    .hint = "--at <track>:rig:<rig id>:in, :out, :before:<block id> or "
                            ":after:<block id>, the identifiers as rigs lists them",
                    .valid = {"in", "out", "before", "after"}});
    }
    const std::vector<core::Rig>& rigs = song.track(track).rigs();
    const core::Rig* rig = core::findRig(rigs, *rigId);
    std::vector<std::string> ids;
    if (rig == nullptr) {
        for (const core::Rig& each : rigs) {
            ids.push_back(std::to_string(each.id));
        }
        return std::unexpected(
            Failure{.message = std::format("--at: track {} has no rig {}", track, *rigId),
                    .hint = "the identifiers are those rigs lists",
                    .valid = std::move(ids)});
    }
    if (whole) {
        return side == "in" ? MeterPoint::rigInput(track, *rigId)
                            : MeterPoint::rigOutput(track, *rigId);
    }
    if (rig->find(*blockId) == nullptr) {
        for (const core::RigBlock& block : rig->blocks) {
            ids.push_back(std::to_string(block.id));
        }
        return std::unexpected(
            Failure{.message = std::format("--at: rig {} of track {} has no block {}", *rigId,
                                           track, *blockId),
                    .hint = "the identifiers are those rigs lists",
                    .valid = std::move(ids)});
    }
    return side == "before" ? MeterPoint::beforeBlock(track, *rigId, *blockId)
                            : MeterPoint::afterBlock(track, *rigId, *blockId);
}

// `--at`'s point: a chain's end, or inside it before or after an effect
// named by its identifier (ADR-0424): "0:before:3", "master:after:1".
std::expected<MeterPoint, Failure> pointOf(std::string_view text, const core::Song& song) {
    const std::size_t colon = text.find(':');
    const auto chain = chainOf(text.substr(0, colon), song);
    if (!chain || colon == std::string_view::npos) {
        return chain;
    }
    const std::string_view inside = text.substr(colon + 1);
    const std::size_t second = inside.find(':');
    const std::string_view side = inside.substr(0, second);
    if (side == "rig" && chain->kind == MeterPoint::Kind::Track) {
        return rigPointOf(
            text, second == std::string_view::npos ? std::string_view{} : inside.substr(second + 1),
            chain->track, song);
    }
    const std::string_view idText =
        second == std::string_view::npos ? std::string_view{} : inside.substr(second + 1);
    core::EffectId id = 0;
    const auto [end, error] = std::from_chars(idText.data(), idText.data() + idText.size(), id);
    const bool sided = side == "before" || side == "after";
    if (!sided || error != std::errc{} || end != idText.data() + idText.size() || id == 0) {
        return std::unexpected(
            Failure{.message = std::format("--at: not a point inside a chain: {}", text),
                    .hint = "--at <chain>:before:<effect id> or <chain>:after:<effect id>, the "
                            "identifiers as effects lists them",
                    .valid = {"before", "after"}});
    }
    const core::ChainPlace place = chain->place();
    const std::vector<core::Effect>& effects = song.effects(place);
    if (std::ranges::none_of(effects, [id](const core::Effect& e) { return e.id == id; })) {
        std::vector<std::string> ids;
        for (const core::Effect& e : effects) {
            ids.push_back(std::to_string(e.id));
        }
        return std::unexpected(
            Failure{.message = std::format("--at: the chain of {} has no effect {}",
                                           text.substr(0, colon), id),
                    .hint = "the identifiers are those effects lists",
                    .valid = std::move(ids)});
    }
    return side == "before" ? MeterPoint::before(place, id) : MeterPoint::after(place, id);
}

// A level, or "-" when there is none.
std::string level(double db) {
    return std::isfinite(db) ? std::format("{:.1f}", db) : std::string("-");
}

void writeReading(JsonWriter& out, const MeterReading& reading) {
    out.field("momentary", reading.momentary)
        .field("shortTerm", reading.shortTerm)
        .field("integrated", reading.integrated)
        .field("peak", reading.peak)
        .field("leftPeak", reading.leftPeak)
        .field("rightPeak", reading.rightPeak)
        .field("truePeak", reading.truePeak)
        .field("correlation", reading.correlation);
}

int runMeters(bool json, const MeterOptions& options) {
    auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const double rate = audio::kDefaultSampleRate;
    std::vector<Metered> metered;
    for (const std::string& at :
         options.at.empty() ? std::vector<std::string>{"master"} : options.at) {
        const auto point = pointOf(at, song);
        if (!point) {
            return usageError(point.error());
        }
        metered.push_back({.point = *point, .name = at, .meter = std::nullopt});
    }
    if (metered.size() > 16) {
        return usageError("--at: at most 16 points at once");
    }

    const audio::Sequence sequence(song);
    audio::Player player(rate, options.block);
    player.setCaptureSource(audio::namCaptures());
    player.load(song, sequence);
    const double from = std::min(options.from, player.duration());
    // To the end of the song and a second of what rings on, unless asked.
    const double length = options.length.value_or(player.duration() - from + 1.0);
    for (Metered& m : metered) {
        m.meter = player.meter(m.point);
    }
    player.seek(from);
    // Playback at the end restarts the song; metering this position measures silence.
    if (from < player.duration()) {
        player.play();
    }

    const auto frames = static_cast<std::size_t>(std::llround(length * rate));
    const auto readEvery =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::llround(options.every * rate)));
    std::vector<float> left(options.block);
    std::vector<float> right(options.block);
    std::array<float, kSpectrumBands> bands{};
    JsonWriter timeline;
    timeline.beginArray();
    std::size_t reads = 0;
    std::size_t sinceRead = 0;
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min({options.block, frames - done, readEvery - sinceRead});
        player.render(std::span(left).first(n), std::span(right).first(n));
        done += n;
        sinceRead += n;
        if (sinceRead < readEvery && done < frames) {
            continue;
        }
        sinceRead = 0;
        ++reads;
        const double seconds = from + (static_cast<double>(done) / rate);
        if (options.timeline && json) {
            timeline.beginObject().field("seconds", seconds).key("meters").beginArray();
        }
        for (Metered& m : metered) {
            m.last = m.meter->read();
            m.momentaryMax = std::max(m.momentaryMax, m.last.momentary);
            m.shortTermMax = std::max(m.shortTermMax, m.last.shortTerm);
            m.effects = std::max(m.effects, m.last.effects);
            for (std::size_t e = 0; e < m.last.effects; ++e) {
                m.reductionMax[e] = std::max(m.reductionMax[e], m.last.gainReduction[e]);
                m.bands[e] = std::max(m.bands[e], m.last.bands[e]);
                m.blocks[e] = m.last.blocks[e];
                for (std::size_t b = 0; b < m.last.bands[e]; ++b) {
                    m.bandMax[e][b] = std::max(m.bandMax[e][b], m.last.bandReduction[e][b]);
                }
            }
            if (options.spectrum) {
                m.meter->spectrum(bands);
                for (std::size_t b = 0; b < kSpectrumBands; ++b) {
                    m.power[b] += std::pow(10.0, static_cast<double>(bands[b]) / 10.0);
                }
                ++m.spectra;
            }
            if (!options.timeline) {
                continue;
            }
            if (json) {
                timeline.beginObject().field("at", m.name);
                writeReading(timeline, m.last);
                timeline.endObject();
            } else {
                std::cout << std::format("{:7.2f} s {:<7} M {:>6} S {:>6} peak {:>6} corr {:.2f}\n",
                                         seconds, m.name, level(m.last.momentary),
                                         level(m.last.shortTerm), level(m.last.peak),
                                         m.last.correlation);
            }
        }
        if (options.timeline && json) {
            timeline.endArray().endObject();
        }
    }
    timeline.endArray();

    const auto spectrumOf = [](const Metered& m, std::size_t b) {
        const double mean = m.power[b] / static_cast<double>(std::max<std::size_t>(1, m.spectra));
        return mean > 0.0 ? 10.0 * std::log10(mean) : -kInfinity;
    };
    if (!json) {
        for (const Metered& m : metered) {
            const MeterReading& r = m.last;
            std::cout << std::format(
                "{}: integrated {} LUFS, momentary max {}, short-term max {}, peak {} dBFS, true "
                "peak {} dBTP, correlation {:.2f}\n",
                m.name, level(r.integrated), level(m.momentaryMax), level(m.shortTermMax),
                level(r.peakHeld), level(r.truePeakHeld), r.correlation);
            std::cout << std::format("  frames {}, missed {}\n", r.frames, r.dropped);
            for (std::size_t e = 0; e < m.effects; ++e) {
                if (m.blocks[e] != 0 && m.reductionMax[e] == 0.0f) {
                    continue; // a rig holds many blocks that take nothing off
                }
                std::cout << std::format(
                    "  {} {} took off up to {:.1f} dB", m.blocks[e] != 0 ? "block" : "effect",
                    m.blocks[e] != 0 ? m.blocks[e] : static_cast<std::uint32_t>(e),
                    m.reductionMax[e]);
                if (m.bands[e] > 1) {
                    std::cout << ", by band";
                    for (std::size_t b = 0; b < m.bands[e]; ++b) {
                        std::cout << std::format(" {:.1f}", m.bandMax[e][b]);
                    }
                }
                std::cout << '\n';
            }
            if (options.spectrum) {
                std::cout << "  spectrum";
                for (std::size_t b = 0; b < kSpectrumBands; ++b) {
                    std::cout << std::format(" {}:{}", kBandNames[b], level(spectrumOf(m, b)));
                }
                std::cout << '\n';
            }
        }
        return kExitOk;
    }
    JsonWriter out;
    out.beginObject()
        .field("file", options.file)
        .field("from", from)
        .field("length", length)
        .field("rate", rate)
        .field("every", options.every)
        .field("reads", reads)
        .key("meters")
        .beginArray();
    for (const Metered& m : metered) {
        const MeterReading& r = m.last;
        out.beginObject()
            .field("at", m.name)
            .field("integrated", r.integrated)
            .field("momentaryMax", m.momentaryMax)
            .field("shortTermMax", m.shortTermMax)
            .field("peak", r.peakHeld)
            .field("truePeak", r.truePeakHeld)
            .field("correlation", r.correlation)
            .field("frames", r.frames)
            .field("missed", r.dropped)
            .key("gainReduction")
            .beginArray();
        for (std::size_t e = 0; e < m.effects; ++e) {
            out.value(m.reductionMax[e]);
        }
        out.endArray();
        if (m.point.insideRig()) {
            // Whose each is, at the rig's output.
            out.key("blocks").beginArray();
            for (std::size_t e = 0; e < m.effects; ++e) {
                out.value(m.blocks[e]);
            }
            out.endArray();
        }
        out.key("bandReduction").beginArray();
        for (std::size_t e = 0; e < m.effects; ++e) {
            out.beginArray();
            for (std::size_t b = 0; b < m.bands[e]; ++b) {
                out.value(m.bandMax[e][b]);
            }
            out.endArray();
        }
        out.endArray();
        if (options.spectrum) {
            out.key("spectrum").beginArray();
            for (std::size_t b = 0; b < kSpectrumBands; ++b) {
                out.beginObject()
                    .field("hz", kBandNames[b])
                    .field("db", spectrumOf(m, b))
                    .endObject();
            }
            out.endArray();
        }
        out.endObject();
    }
    out.endArray();
    if (options.timeline) {
        out.key("timeline").raw(timeline.text());
    }
    out.endObject();
    std::cout << out.text() << '\n';
    return kExitOk;
}

} // namespace

void addMeterCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<MeterOptions>();
    auto* command = app.add_subcommand(
        "meters", "Play a song as the app does and meter its master, buses or tracks: loudness, "
                  "peaks, stereo correlation, spectrum");
    addSongFile(*command, options->file);
    command->add_option("--at", options->at,
                        "What to meter, again for more: master (the default), reverb, delay or a "
                        "track's number (before its fader); inside a chain, before or after an "
                        "effect by its identifier: 0:before:3, master:after:1; in a rig: "
                        "0:rig:1:in, 0:rig:1:out, 0:rig:1:before:3, 0:rig:1:after:3");
    command->add_option("--from", options->from, "Seconds into the song to start from (0)")
        ->check(CLI::Range(0.0, 86400.0));
    command
        ->add_option("--length", options->length,
                     "Seconds to play (the rest of the song and 1 s more)")
        ->check(CLI::Range(0.01, 3600.0));
    command
        ->add_option("--every", options->every,
                     "Seconds of sound between two reads of the meters, as a display would "
                     "(0.05); over 0.17 s the meters miss frames and count them")
        ->check(CLI::Range(0.001, 60.0));
    command->add_option("--block", options->block, "Frames the audio thread plays at a time (512)")
        ->check(CLI::Range(16, 8192));
    command->add_flag("--timeline", options->timeline, "Every read's readings, in order");
    command->add_flag("--spectrum", options->spectrum,
                      "The spectrum in third octaves, the mean of every read's");
    command->callback(
        [&context, options] { context.exitCode = runMeters(context.json, *options); });
}

} // namespace ghostnote::cli
