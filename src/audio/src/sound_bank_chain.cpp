// SPDX-License-Identifier: AGPL-3.0-or-later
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
openSoundBankChain(std::shared_ptr<const SoundBank> base, std::span<const SfzLayerSpec> specs) {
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
            auto opened = SfzBank::open(specs[i].path);
            if (!opened) {
                return std::unexpected(opened.error());
            }
            instrument = *std::move(opened);
        }
        layers.push_back({.bank = std::move(instrument), .tracks = specs[i].tracks});
    }
    return stackSoundBanks(base ? std::move(base) : builtinBank(), layers);
}

} // namespace ghostnote::audio
