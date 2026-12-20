// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/library_scan.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace ghostnote::audio {

std::shared_ptr<const SoundBank> stackSoundBanks(std::shared_ptr<const SoundBank> base,
                                                 std::span<const SfzLayer> layers) {
    const bool anyLayer = std::any_of(layers.begin(), layers.end(),
                                      [](const SfzLayer& layer) { return layer.bank != nullptr; });
    if (!anyLayer) {
        return base;
    }
    std::shared_ptr<const SoundBank> bank = base ? std::move(base) : builtinBank();
    for (const SfzLayer& layer : layers) {
        if (layer.bank) {
            bank = layer.bank->with(std::move(bank), layer.tracks);
        }
    }
    return bank;
}

std::expected<std::shared_ptr<const SoundBank>, std::string>
openSoundBankChain(std::shared_ptr<const SoundBank> base, std::span<const SfzLayerSpec> specs,
                   std::expected<std::shared_ptr<const SfzBank>, std::string> (*openInstrument)(
                       const std::filesystem::path&)) {
    std::vector<SfzLayer> layers;
    layers.reserve(specs.size());
    for (std::size_t i = 0; i < specs.size(); ++i) {
        std::shared_ptr<const SfzBank> instrument;
        for (std::size_t j = 0; j < i && !instrument; ++j) {
            if (specs[j].path == specs[i].path) {
                instrument = layers[j].bank;
            }
        }
        if (!instrument) {
            auto opened =
                openInstrument ? openInstrument(specs[i].path) : SfzBank::open(specs[i].path);
            if (!opened) {
                return std::unexpected(opened.error());
            }
            instrument = *std::move(opened);
        }
        layers.push_back({.bank = std::move(instrument), .tracks = specs[i].tracks});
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

namespace {

core::TrackTechniques controlsOf(const SfzTechniques& found) {
    core::TrackTechniques controls;
    const auto set = [&controls](core::Technique technique, const SfzTechnique& from) {
        controls.of(technique) = {.keyswitch = static_cast<std::int16_t>(from.keyswitch),
                                  .cc = static_cast<std::int16_t>(from.cc)};
    };
    set(core::Technique::Plain, found.plain);
    set(core::Technique::PalmMute, found.palmMute);
    set(core::Technique::Dead, found.dead);
    set(core::Technique::Harmonic, found.harmonic);
    set(core::Technique::Tap, found.tapping);
    set(core::Technique::Slap, found.slap);
    set(core::Technique::Pop, found.pop);
    return controls;
}

} // namespace

std::vector<core::TrackTechniques> trackTechniques(const core::Song& song,
                                                   std::span<const SfzLibrary> libraries) {
    std::vector<core::TrackTechniques> tables(song.trackCount());
    for (std::size_t t = 0; t < tables.size(); ++t) {
        const core::Instrument& instrument = song.track(t).instrument();
        for (auto library = libraries.rbegin(); library != libraries.rend(); ++library) {
            if (sfzPlays(library->tracks, instrument)) {
                tables[t] = controlsOf(library->techniques);
                break;
            }
        }
    }
    return tables;
}

} // namespace ghostnote::audio
