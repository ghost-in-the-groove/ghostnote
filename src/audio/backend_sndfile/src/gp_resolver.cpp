// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/gp_resolver.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <optional>
#include <tuple>

namespace ghostnote::audio {
namespace {
using Bank = std::shared_ptr<const SoundBank>;
using Local = std::shared_ptr<const SfzBank>;
struct Route {
    core::Instrument instrument;
    std::array<Local, core::kMaxRigs + 1> banks{};
    std::bitset<core::kMaxRigs + 1> selected{};
};

// Retain the source of each held key. A change only affects new attacks.
// A kit delegates unmapped hits to the previous bank.
class Switching final : public TrackSound {
public:
    using Sound = std::unique_ptr<TrackSound>;
    std::vector<Sound> voices;
    std::array<std::uint8_t, core::kMaxRigs + 1> presets{};
    std::array<std::uint8_t, 128> held{};
    std::vector<std::bitset<128>> mapped;
    std::uint8_t fallback = 0;
    bool kit = false;
    void noteOn(int key, int velocity, Touch touch) noexcept override {
        noteOnAttack(key, velocity, touch, 0, {});
    }
    void noteOnString(int key, int velocity, Touch touch, int string) noexcept override {
        noteOnAttack(key, velocity, touch, string, {});
    }
    void noteOnAttack(int key, int velocity, Touch touch, int string,
                      Stroke stroke) noexcept override {
        if (!core::isMidi(key)) {
            return;
        }
        const auto k = static_cast<std::size_t>(key);
        const auto index = presets[stroke.preset() < presets.size() ? stroke.preset() : 0];
        held[k] = kit && !mapped[index][k] ? fallback : index;
        voices[held[k]]->noteOnAttack(key, velocity, touch, string, stroke);
    }
    void noteOff(int key) noexcept override {
        if (core::isMidi(key)) {
            voices[held[static_cast<std::size_t>(key)]]->noteOff(key);
        }
    }
    void glide(int key, double cents, double seconds) noexcept override {
        if (core::isMidi(key)) {
            voices[held[static_cast<std::size_t>(key)]]->glide(key, cents, seconds);
        }
    }
    void legato(int key, double cents, int velocity) noexcept override {
        if (core::isMidi(key)) {
            voices[held[static_cast<std::size_t>(key)]]->legato(key, cents, velocity);
        }
    }
    void reset() noexcept override {
        for (auto& part : voices) {
            part->reset();
        }
        held.fill(0);
    }
    void releaseAll() noexcept override {
        for (auto& part : voices) {
            part->releaseAll();
        }
    }
    void render(std::span<float> out) noexcept override {
        for (auto& part : voices) {
            part->render(out);
        }
    }
    bool stereo() const noexcept override { return kit; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        for (auto& part : voices) {
            part->renderStereo(left, right);
        }
    }
    std::size_t activeVoices() const noexcept override {
        std::size_t count = 0;
        for (const auto& part : voices) {
            count += part->activeVoices();
        }
        return count;
    }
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
    std::vector<Route> sources;
    const Route* lookup(const core::Instrument& inst) const noexcept {
        // Two tracks can have equal labels but different tunings or attacks.
        // Copies of a score share the original list. Value equality also
        // covers a reconstructed instrument.
        const Route* match = nullptr;
        for (const auto& route : sources) {
            if (route.instrument == inst) {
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
    const SoundBank& forTrack(const core::Instrument& inst) const noexcept {
        if (auto* route = lookup(inst); route && route->banks[0]) {
            return *route->banks[0];
        }
        return *base_;
    }
    std::unique_ptr<TrackSound> make(const core::Instrument& inst, double rate, bool dry) const {
        const auto create = [&](const SoundBank& from) {
            return dry ? from.undrivenSound(inst, rate) : from.sound(inst, rate);
        };
        const auto* route = lookup(inst);
        if (!route) {
            return create(*base_);
        }
        const bool kit = inst.kind == core::InstrumentKind::Percussion;
        if (!kit && route->selected.count() == 1) {
            return create(route->banks[0] ? static_cast<const SoundBank&>(*route->banks[0])
                                          : *base_);
        }
        auto sound = std::make_unique<Switching>();
        sound->kit = kit;
        std::vector<const SfzBank*> unique;
        const auto add = [&](const SfzBank* bank) {
            const auto found = std::ranges::find(unique, bank);
            const auto n = static_cast<std::uint8_t>(found - unique.begin());
            if (found == unique.end()) {
                unique.push_back(bank);
                sound->voices.push_back(bank ? create(*bank) : create(*base_));
                if (kit) {
                    auto& keys = sound->mapped.emplace_back();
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
                sound->presets[i] = add(route->banks[i].get());
            }
        }
        if (kit) {
            sound->fallback = add(nullptr);
        }
        return sound;
    }
    std::unique_ptr<TrackSound> sound(const core::Instrument& i, double rate) const override {
        return make(i, rate, false);
    }
    std::unique_ptr<TrackSound> undrivenSound(const core::Instrument& i,
                                              double rate) const override {
        return make(i, rate, true);
    }
    std::string soundName(const core::Instrument& i) const override {
        return forTrack(i).soundName(i);
    }
    std::string undrivenSoundName(const core::Instrument& i) const override {
        return forTrack(i).undrivenSoundName(i);
    }
    const void* source(const core::Instrument& i) const noexcept override {
        return forTrack(i).source(i);
    }

private:
    Bank base_;
};
} // namespace
GpResolution resolveGpSounds(const core::Song& song, const LibraryScan& scan, Bank fallback) {
    const GpCatalog catalog(scan);
    auto resolved = std::make_shared<Resolved>(fallback ? std::move(fallback) : builtinBank());
    GpResolution result{.bank = resolved, .routes = {}};
    using Key = std::tuple<std::string, std::string, Attack, bool, bool>;
    std::map<Key, Local> loaded;
    std::map<Key, std::string> unavailable;
    constexpr std::size_t limit = 768U * 1024U * 1024U;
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
                auto it = loaded.find(key);
                if (it == loaded.end()) {
                    if (auto previous = unavailable.find(key); previous != unavailable.end()) {
                        route.error = previous->second;
                    } else if (loaded.size() + unavailable.size() >= 32 ||
                               result.sampleBytes >= limit) {
                        route.error = "Local instrument budget reached";
                    } else if (auto instrument = catalog.open(choice); !instrument) {
                        route.error = instrument.error();
                    } else if ((*instrument)->sampleBytes() > limit - result.sampleBytes) {
                        route.error = "Local instrument budget reached";
                    } else {
                        result.sampleBytes += (*instrument)->sampleBytes();
                        it = loaded.emplace(std::move(key), *instrument).first;
                    }
                }
                if (it != loaded.end()) {
                    source.banks[preset] = it->second;
                } else {
                    route.choice.method = "fallback";
                    unavailable.try_emplace(std::move(key), route.error);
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
            if (std::ranges::any_of(source.banks, [](const auto& b) { return b != nullptr; })) {
                resolved->sources.push_back(std::move(source));
            }
        }
    }
    return result;
}
} // namespace ghostnote::audio
