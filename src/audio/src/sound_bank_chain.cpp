// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/library_scan.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/instrument.hpp>

#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

bool plays(const SfzLayer& layer, const core::Instrument& instrument) noexcept {
    // A kit, made of the recordings of drums, plays the percussion alone.
    return layer.bank->program().percussion ? instrument.kind == core::InstrumentKind::Percussion
                                            : sfzPlays(layer.tracks, instrument);
}

bool plays(const SfzLibrary& library, const core::Instrument& instrument) noexcept {
    return sfzPlays(library.tracks, instrument);
}

// The one of `layers` that plays `instrument`: the last that does, as later
// layers take precedence. Null when none does.
template <typename Layer>
const Layer* playing(std::span<const Layer> layers, const core::Instrument& instrument) noexcept {
    for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer) {
        if (plays(*layer, instrument)) {
            return &*layer;
        }
    }
    return nullptr;
}

// A bank with instruments over it, each for the tracks it claims.
class SoundBankStack final : public SoundBank {
public:
    SoundBankStack(std::shared_ptr<const SoundBank> base, std::vector<SfzLayer> layers)
        : base_(std::move(base)), layers_(std::move(layers)) {}

    [[nodiscard]] SoundChoice choose(const core::Instrument& instrument) const override {
        return bankOf(instrument).choose(instrument);
    }
    [[nodiscard]] std::unique_ptr<TrackSound> make(const core::Instrument& instrument,
                                                   double sampleRate, bool driven) const override {
        return bankOf(instrument).make(instrument, sampleRate, driven);
    }

private:
    [[nodiscard]] const SoundBank& bankOf(const core::Instrument& instrument) const noexcept {
        const SfzLayer* layer = playing(std::span<const SfzLayer>(layers_), instrument);
        return layer != nullptr ? static_cast<const SoundBank&>(*layer->bank) : *base_;
    }

    std::shared_ptr<const SoundBank> base_;
    std::vector<SfzLayer> layers_; // none without a bank
};

} // namespace

std::shared_ptr<const SoundBank> stackSoundBanks(std::shared_ptr<const SoundBank> base,
                                                 std::span<const SfzLayer> layers) {
    std::vector<SfzLayer> held;
    std::ranges::copy_if(layers, std::back_inserter(held),
                         [](const SfzLayer& layer) { return layer.bank != nullptr; });
    if (held.empty()) {
        return base;
    }
    return std::make_shared<SoundBankStack>(base ? std::move(base) : builtinBank(),
                                            std::move(held));
}

std::expected<std::shared_ptr<const SoundBank>, std::string>
openSoundBankChain(std::shared_ptr<const SoundBank> base, std::span<const SfzLayerSpec> specs,
                   const std::function<OpenedBank(const std::filesystem::path&)>& open) {
    std::vector<SfzLayer> layers;
    layers.reserve(specs.size());
    for (const SfzLayerSpec& spec : specs) {
        auto opened = open(spec.path);
        if (!opened) {
            return std::unexpected(std::move(opened.error()));
        }
        layers.push_back({.bank = *std::move(opened), .tracks = spec.tracks});
    }
    return stackSoundBanks(base ? std::move(base) : builtinBank(), layers);
}

std::expected<std::vector<SfzLibrary>, std::string>
readSfzLibraries(std::span<const SfzLayerSpec> specs) {
    std::vector<SfzLibrary> libraries;
    libraries.reserve(specs.size());
    for (std::size_t i = 0; i < specs.size(); ++i) {
        // GP instruments have no SFZ keyswitches. Keep their place in the
        // stack so they still mask earlier layers during MIDI export.
        if (isGpBank(specs[i].path)) {
            libraries.push_back({.tracks = specs[i].tracks, .techniques = {}});
            continue;
        }
        const SfzLibrary* same = nullptr;
        for (std::size_t j = 0; j < i && same == nullptr; ++j) {
            if (specs[j].path == specs[i].path) {
                same = &libraries[j];
            }
        }
        if (same != nullptr) {
            libraries.push_back({.tracks = specs[i].tracks, .techniques = same->techniques});
            continue;
        }
        auto techniques = readSfzTechniques(specs[i].path);
        if (!techniques) {
            return std::unexpected(techniques.error());
        }
        libraries.push_back({.tracks = specs[i].tracks, .techniques = *std::move(techniques)});
    }
    return libraries;
}

std::vector<core::TrackTechniques> trackTechniques(const core::Song& song,
                                                   std::span<const SfzLibrary> libraries) {
    std::vector<core::TrackTechniques> tables(song.trackCount());
    for (std::size_t t = 0; t < tables.size(); ++t) {
        if (const SfzLibrary* library = playing(libraries, song.track(t).instrument())) {
            tables[t] = library->techniques.controls();
        }
    }
    return tables;
}

std::vector<core::TrackTechniques> trackTechniques(const core::Song& song, const SoundBank& bank) {
    std::vector<core::TrackTechniques> tables(song.trackCount());
    for (std::size_t t = 0; t < tables.size(); ++t) {
        tables[t] = bank.choose(song.track(t).instrument()).techniques;
    }
    return tables;
}

} // namespace ghostnote::audio
