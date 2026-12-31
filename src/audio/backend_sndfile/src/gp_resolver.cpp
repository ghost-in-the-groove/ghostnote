// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/gp_resolver.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::audio {
namespace {
using Bank = std::shared_ptr<const SoundBank>;
using Local = std::shared_ptr<const SfzBank>;
struct Route {
    core::Instrument instrument;
    std::array<Local, core::kMaxRigs + 1> banks{};
    std::bitset<core::kMaxRigs + 1> selected{};
    std::string unavailable{}; // what is wrong with the first of them, if it did not open
};

// The instruments of one part and program. A preset only affects new attacks:
// a held key stays with the instrument that struck it. A kit leaves the hits
// it has no recording of to the previous bank.
class Switching final : public SoundSet {
public:
    struct Parts {
        std::vector<std::unique_ptr<TrackSound>> sounds{};
        std::array<std::uint8_t, core::kMaxRigs + 1> presets{};
        std::vector<std::bitset<core::kMidiValues>> mapped{}; // a kit's: the keys each sound has
        std::uint8_t fallback = 0;
    };
    explicit Switching(Parts parts)
        : SoundSet(std::move(parts.sounds)), presets_(parts.presets),
          mapped_(std::move(parts.mapped)), fallback_(parts.fallback) {}

    void noteOn(NoteStrike note) noexcept override {
        if (!core::isMidi(note.key)) {
            return;
        }
        const std::size_t preset = note.attack.preset();
        const std::uint8_t index = presets_[preset < presets_.size() ? preset : 0];
        const bool has = mapped_.empty() || mapped_[index][static_cast<std::size_t>(note.key)];
        strikeOn(has ? index : fallback_, note);
    }

    // Its instruments are those of one program.
    void changeProgram(int /*program*/) noexcept override {}

private:
    std::array<std::uint8_t, core::kMaxRigs + 1> presets_;
    std::vector<std::bitset<core::kMidiValues>> mapped_;
    std::uint8_t fallback_;
};
// Only on the preparation worker and only for a generic bass. A named
// instrument always wins. Search beats once, stopping on the first slap.
bool needsSlap(const core::Track& track) {
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        const auto& staff = track.staff(s);
        for (std::size_t m = 0; m < staff.measureCount(); ++m) {
            for (const auto& voice : staff.measure(m).voices) {
                for (const auto& beat : voice.beats) {
                    if (beat.effects.bassTechnique == core::BassTechnique::Slap ||
                        beat.effects.bassTechnique == core::BassTechnique::Pop) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}
class Resolved final : public SoundBank {
public:
    explicit Resolved(Bank base) : base_(std::move(base)) {}
    std::vector<Route> routes;
    // The levels a track gives its drums and their microphones choose no sound.
    static bool sameButLevels(const core::Instrument& a, const core::Instrument& b) {
        if (!a.kit || !b.kit ||
            (a.kit->levels == b.kit->levels && a.kit->microphones == b.kit->microphones)) {
            return a == b;
        }
        core::DrumKit kit = *b.kit;
        kit.levels = a.kit->levels;
        kit.microphones = a.kit->microphones;
        core::Instrument levelled = b;
        levelled.kit = core::SharedOptional(std::move(kit));
        return a == levelled;
    }
    const Route* lookup(const core::Instrument& inst) const {
        // Two tracks can have equal labels but different tunings or attacks.
        // Copies of a score share the original list. Value equality also
        // covers a reconstructed instrument.
        const Route* match = nullptr;
        for (const auto& route : routes) {
            if (sameButLevels(route.instrument, inst)) {
                if (!inst.gpSounds || &*route.instrument.gpSounds == &*inst.gpSounds) {
                    return &route;
                }
                if (!match) {
                    match = &route;
                }
            }
        }
        return match;
    }
    SoundChoice choose(const core::Instrument& inst) const override {
        const auto* route = lookup(inst);
        if (!route || !plays(*route)) {
            SoundChoice choice = base_->choose(inst);
            if (route) {
                choice.reason = SoundReason::Unavailable;
                choice.detail = route->unavailable;
            }
            return choice;
        }
        SoundChoice choice = bankOf(*route, 0).choose(inst);
        if (!route->unavailable.empty()) {
            choice.reason = SoundReason::Unavailable;
            choice.detail = route->unavailable;
        }
        // What each preset plays, in order, then what a kit leaves its hits to.
        choice.sources.clear();
        const auto from = [&](const SoundBank& bank) {
            const SoundChoice made = bank.choose(inst);
            choice.sources.insert(choice.sources.end(), made.sources.begin(), made.sources.end());
            choice.asPlayed = choice.asPlayed || made.asPlayed;
            choice.stereo = choice.stereo || made.stereo;
        };
        for (std::size_t i = 0; i < route->banks.size(); ++i) {
            if (route->selected[i]) {
                from(bankOf(*route, i));
            } else {
                choice.sources.push_back(nullptr);
            }
        }
        if (inst.kind == core::InstrumentKind::Percussion) {
            from(*base_);
        }
        return choice;
    }
    std::unique_ptr<TrackSound> make(const core::Instrument& inst, double rate,
                                     bool driven) const override {
        const auto create = [&](const SoundBank& from) {
            return from.make(inst, rate, driven);
        };
        const auto* route = lookup(inst);
        if (!route || !plays(*route)) {
            return create(*base_);
        }
        const bool kit = inst.kind == core::InstrumentKind::Percussion;
        if (!kit && route->selected.count() == 1) {
            return create(bankOf(*route, 0));
        }
        Switching::Parts parts;
        std::vector<const SfzBank*> unique;
        const auto add = [&](const SfzBank* bank) {
            const auto found = std::ranges::find(unique, bank);
            const auto n = static_cast<std::uint8_t>(found - unique.begin());
            if (found == unique.end()) {
                unique.push_back(bank);
                parts.sounds.push_back(bank ? create(*bank) : create(*base_));
                if (kit) {
                    auto& keys = parts.mapped.emplace_back();
                    if (bank) {
                        for (const auto& region : bank->program().regions) {
                            if (core::isMidi(region.loKey)) {
                                keys.set(static_cast<std::size_t>(region.loKey));
                            }
                        }
                    }
                }
            }
            return n;
        };
        for (std::size_t i = 0; i < route->banks.size(); ++i) {
            if (route->selected[i]) {
                parts.presets[i] = add(route->banks[i].get());
            }
        }
        if (kit) {
            parts.fallback = add(nullptr);
        }
        return std::make_unique<Switching>(std::move(parts));
    }

private:
    // Whether any instrument of the route opened.
    static bool plays(const Route& route) noexcept {
        return std::ranges::any_of(route.banks, [](const Local& bank) { return bank != nullptr; });
    }
    // What preset `i` of the route plays through.
    const SoundBank& bankOf(const Route& route, std::size_t i) const noexcept {
        return route.banks[i] ? static_cast<const SoundBank&>(*route.banks[i]) : *base_;
    }

    Bank base_;
};
} // namespace
GpResolution resolveGpSounds(const core::Song& song, const LibraryScan& scan, Bank fallback,
                             BankLoader& loader, const StopFlag& stop) {
    const GpCatalog catalog(scan);
    auto resolved = std::make_shared<Resolved>(fallback ? std::move(fallback) : builtinBank());
    GpResolution result{.bank = resolved, .routes = {}};
    using Key = std::tuple<std::string, std::string, Attack, bool, bool>;
    std::map<Key, OpenedBank> opened; // each tried once
    constexpr std::size_t kMostInstruments = 32;
    const auto open = [&](const GpChoice& choice) {
        // Looked at before: what goes meanwhile may go too late for it.
        std::vector<std::weak_ptr<const void>> held = loader.held();
        const std::size_t refused = loader.memory().refused();
        OpenedBank instrument = catalog.open(choice, loader, stop);
        if (!instrument && loader.memory().refused() != refused && result.crowdedBy.empty()) {
            result.crowdedBy = std::move(held);
        }
        return instrument;
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const auto& track = song.track(t);
        auto inst = track.instrument();
        std::vector<int> programs{inst.midiProgram};
        for (const auto& change : track.mixChanges()) {
            if (change.parameter != core::MixParameter::Program) {
                continue;
            }
            const auto program = static_cast<int>(change.value);
            if (std::ranges::find(programs, program) == programs.end()) {
                programs.push_back(program);
            }
        }
        std::optional<bool> slap;
        for (const int program : programs) {
            inst.midiProgram = program;
            Route source{inst};
            const auto prepare = [&](GpChoice selected, std::uint8_t preset) {
                source.selected.set(preset);
                auto& route = result.routes.emplace_back(GpRoute{t, program, std::move(selected)});
                const auto& choice = route.choice;
                if (choice.id.empty()) {
                    return;
                }
                const auto& voice = choice.voice;
                Key key{choice.id, voice.pickup, voice.attack, voice.brushes, choice.kit};
                auto it = opened.find(key);
                if (it == opened.end()) {
                    OpenedBank instrument =
                        opened.size() < kMostInstruments
                            ? open(choice)
                            : OpenedBank(std::unexpected("too many local instruments in one song"));
                    if (instrument) {
                        result.sampleBytes += (*instrument)->sampleBytes();
                        result.instruments.push_back(*instrument);
                    }
                    it = opened.emplace(std::move(key), std::move(instrument)).first;
                }
                if (it->second) {
                    source.banks[preset] = *it->second;
                } else {
                    route.error = it->second.error();
                    route.choice.method = "fallback";
                    if (preset == 0) {
                        source.unavailable = route.error;
                    }
                }
            };
            auto choice = catalog.choose(inst);
            if (inst.kind == core::InstrumentKind::Fretted && track.staffCount() &&
                track.staff(0).tuning() &&
                (choice.method == "midi" || choice.method == "family" ||
                 choice.method == "instrument" ||
                 (choice.method == "name" && choice.id == "Electric-Bass"))) {
                const int strings = track.staff(0).tuning()->stringCount();
                std::string id;
                if (program >= 32 && program <= 37) {
                    if (!slap) {
                        slap = needsSlap(track);
                    }
                    if (*slap) {
                        id = strings >= 5 ? "Modern-Bass" : "Jazz-Bass";
                    } else if (strings == 5) {
                        id = "5-Strings-Bass";
                    }
                } else if (program >= 24 && program <= 31 && strings == 7) {
                    id = program == 25 ? "7-Strings" : "Metal-Guitar";
                }
                if (!id.empty()) {
                    auto alternative = inst;
                    alternative.gpSounds =
                        core::SharedOptional<core::GpSounds>(core::GpSounds{{program, id, {}}});
                    auto match = catalog.choose(alternative);
                    if (match.method == "patch") {
                        choice.id = match.id;
                        choice.method = slap.value_or(false) ? "articulation" : "tuning";
                    }
                }
            }
            prepare(std::move(choice), 0);
            if (inst.gpSounds && !track.rigChanges().empty()) {
                bool first = true;
                for (std::size_t n = 0; n < inst.gpSounds->size() && n < core::kMaxRigs; ++n) {
                    const auto& ref = (*inst.gpSounds)[n];
                    if (ref.program != program) {
                        continue;
                    }
                    if (first) {
                        first = false;
                        continue;
                    }
                    if (std::ranges::none_of(
                            track.rigs(), [&](const auto& rig) { return rig.name == ref.name; })) {
                        continue;
                    }
                    auto variant = inst;
                    variant.gpSounds = core::SharedOptional<core::GpSounds>(core::GpSounds{ref});
                    prepare(catalog.choose(variant), static_cast<std::uint8_t>(n + 1));
                }
            }
            if (!source.unavailable.empty() ||
                std::ranges::any_of(source.banks, [](const auto& b) { return b != nullptr; })) {
                resolved->routes.push_back(std::move(source));
            }
        }
    }
    return result;
}
} // namespace ghostnote::audio
