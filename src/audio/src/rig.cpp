// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's rig in a row as the audio thread runs it (ADR-0410, section 4):
// its blocks in sections of one width, each section a chain of effects.
#include <ghostnote/audio/rig.hpp>

#include "cabinet.hpp"

#include <algorithm>
#include <vector>

namespace ghostnote::audio {

namespace {

// Mono frames made two sides, half on each, as a stereo sound's are
// (ADR-0207): the two add up to the mono frames.
void widen(std::span<float> left, std::span<float> right) noexcept {
    for (std::size_t i = 0; i < left.size(); ++i) {
        const float half = 0.5f * left[i];
        left[i] = half;
        right[i] = half;
    }
}

// Two sides summed into `left`, the mono frames they add up to.
void sum(std::span<float> left, std::span<const float> right) noexcept {
    for (std::size_t i = 0; i < left.size(); ++i) {
        left[i] += right[i];
    }
}

} // namespace

KindWidth kindWidth(core::EffectKind kind) noexcept {
    switch (kind) {
    case core::EffectKind::Reverb:
    case core::EffectKind::Delay:
        return KindWidth::TwoSides;
    case core::EffectKind::Utility:
    case core::EffectKind::Equalizer:
    case core::EffectKind::Compressor:
    case core::EffectKind::Saturation:
    case core::EffectKind::TransientShaper:
    case core::EffectKind::Limiter:
    case core::EffectKind::Multiband:
    // A phaser and a tremolo are pedals one guitar goes through, but a stereo
    // input is kept stereo, its sides swung out of step by their width
    // (ADR-0426); a chorus and a flanger make two sides of one.
    case core::EffectKind::Phaser:
    case core::EffectKind::Tremolo:
        return KindWidth::Either;
    case core::EffectKind::Chorus:
    case core::EffectKind::Flanger:
        return KindWidth::TwoSides;
    case core::EffectKind::Overdrive:
    case core::EffectKind::Distortion:
    case core::EffectKind::Fuzz:
    case core::EffectKind::Cabinet:
    case core::EffectKind::Amp:
        return KindWidth::Mono;
    }
    return KindWidth::Either;
}

bool playsRig(const core::Rig& rig) noexcept {
    return core::inARow(rig);
}

Rig::Rig() noexcept = default;

Rig::Rig(const core::Rig& rig, double sampleRate, bool stereoIn, std::span<const TempoPoint> tempi,
         WidthOf widthOf)
    : blocks_(rig.blocks.size()), stereoIn_(stereoIn), offered_(rig.blocks.size()),
      sampleRate_(sampleRate) {
    // One pass over the blocks: a section starts at the first, and wherever
    // the width turns.
    bool wide = stereoIn;
    for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
        const KindWidth width = widthOf(rig.blocks[b].effect.kind);
        Turn turn = Turn::None;
        if (width == KindWidth::TwoSides && !wide) {
            turn = Turn::Widen;
            wide = true;
        } else if (width == KindWidth::Mono && wide) {
            turn = Turn::Sum;
            wide = false;
        }
        if (b == 0 || turn != Turn::None) {
            sections_.push_back({.turn = turn, .first = b});
        }
    }
    // Ending mono over a stereo sound, it gives its frames widened.
    stereoOut_ = wide || stereoIn;
    std::vector<core::Effect> effects;
    for (std::size_t s = 0; s < sections_.size(); ++s) {
        const std::size_t end = s + 1 < sections_.size() ? sections_[s + 1].first : blocks_;
        effects.clear();
        for (std::size_t b = sections_[s].first; b < end; ++b) {
            effects.push_back(rig.blocks[b].effect);
        }
        sections_[s].chain = EffectChain(effects, sampleRate, {}, tempi);
        moves_ = moves_ || sections_[s].chain.moves();
    }
    ends_ = wide;
    offerResponses(rig);
}

Rig::~Rig() = default;
Rig::Rig(Rig&&) noexcept = default;
Rig& Rig::operator=(Rig&&) noexcept = default;

Rig::CabinetKey Rig::cabinetKey(const core::RigBlock& block) {
    CabinetKey key;
    if (block.effect.kind != core::EffectKind::Cabinet) {
        return key;
    }
    for (const core::AssetRef& file : block.files) {
        key.files.push_back(file->hash());
    }
    // The blend matters only between two responses.
    key.blend = block.files.size() > 1 ? block.effect.values[core::CabinetParameter::kBlend] : 0.0;
    return key;
}

std::pair<std::size_t, std::size_t> Rig::placeOf(std::size_t block) const noexcept {
    std::size_t s = 0;
    while (s + 1 < sections_.size() && sections_[s + 1].first <= block) {
        ++s;
    }
    return {s, block - sections_[s].first};
}

void Rig::offerResponses(const core::Rig& rig) {
    for (std::size_t b = 0; b < rig.blocks.size() && b < blocks_; ++b) {
        const core::RigBlock& block = rig.blocks[b];
        if (block.effect.kind != core::EffectKind::Cabinet) {
            continue;
        }
        CabinetKey key = cabinetKey(block);
        const auto [section, place] = placeOf(b);
        detail::Cabinet* cabinet = sections_[section].chain.cabinet(place);
        if (cabinet == nullptr || (cabinet->offered() && offered_[b] == key)) {
            continue;
        }
        std::shared_ptr<const detail::ConvolutionResponse> response;
        if (!block.files.empty()) {
            auto made = detail::cabinetResponse(
                block.files, block.effect.values[core::CabinetParameter::kBlend], sampleRate_);
            if (made) {
                response = std::move(*made);
            }
        }
        cabinet->offer(std::move(response));
        offered_[b] = std::move(key);
    }
}

bool Rig::fits(const core::Rig& rig) const noexcept {
    if (!holdsKinds(rig)) {
        return false;
    }
    for (std::size_t b = 0; b < blocks_; ++b) {
        if (rig.blocks[b].effect.kind == core::EffectKind::Cabinet &&
            !(cabinetKey(rig.blocks[b]) == offered_[b])) {
            return false;
        }
    }
    return true;
}

bool Rig::holdsKinds(const core::Rig& rig) const noexcept {
    if (rig.blocks.size() != blocks_) {
        return false;
    }
    for (std::size_t s = 0; s < sections_.size(); ++s) {
        const Section& section = sections_[s];
        for (std::size_t e = 0; e < section.chain.size(); ++e) {
            if (rig.blocks[section.first + e].effect.kind != section.chain.kind(e)) {
                return false;
            }
        }
    }
    return true;
}

bool Rig::update(const core::Rig& rig) noexcept {
    if (!fits(rig)) {
        return false;
    }
    for (Section& section : sections_) {
        for (std::size_t e = 0; e < section.chain.size(); ++e) {
            section.chain.set(e, rig.blocks[section.first + e].effect);
        }
    }
    return true;
}

bool Rig::carries(const core::Rig& rig, bool stereoIn, std::span<const TempoPoint> tempi) const {
    if (stereoIn != stereoIn_ || !holdsKinds(rig)) {
        return false;
    }
    std::vector<core::Effect> effects;
    for (const Section& section : sections_) {
        effects.clear();
        for (std::size_t e = 0; e < section.chain.size(); ++e) {
            effects.push_back(rig.blocks[section.first + e].effect);
        }
        if (!section.chain.carries(effects, {}, tempi)) {
            return false;
        }
    }
    return true;
}

template <typename Run>
void Rig::runSections(std::span<float> left, std::span<float> right, Run&& run) noexcept {
    bool wide = stereoIn_;
    for (Section& section : sections_) {
        if (section.turn == Turn::Widen) {
            widen(left, right);
            wide = true;
        } else if (section.turn == Turn::Sum) {
            sum(left, right);
            wide = false;
        }
        run(section.chain, left, wide ? right : std::span<float>());
    }
    if (!ends_ && stereoOut_) {
        widen(left, right);
    }
}

void Rig::process(std::span<float> left, std::span<float> right) noexcept {
    runSections(left, right,
                [](EffectChain& chain, std::span<float> l, std::span<float> r) noexcept {
                    chain.process(l, r);
                });
}

void Rig::process(std::span<float> left, std::span<float> right, std::int64_t frame,
                  bool held) noexcept {
    runSections(left, right,
                [&](EffectChain& chain, std::span<float> l, std::span<float> r) noexcept {
                    chain.process(l, r, frame, held);
                });
}

void Rig::sleep() noexcept {
    for (Section& section : sections_) {
        section.chain.sleep();
    }
}

bool Rig::awake() const noexcept {
    return std::ranges::any_of(sections_,
                               [](const Section& section) { return section.chain.awake(); });
}

std::int64_t Rig::latency() const noexcept {
    std::int64_t frames = 0;
    for (const Section& section : sections_) {
        frames += section.chain.latency();
    }
    return frames;
}

std::int64_t Rig::latencyOf(const core::Rig& rig, double sampleRate, bool exporting) {
    std::vector<core::Effect> effects;
    effects.reserve(rig.blocks.size());
    for (const core::RigBlock& block : rig.blocks) {
        effects.push_back(block.effect);
    }
    return EffectChain::latencyOf(effects, sampleRate, exporting);
}

void Rig::forExport() noexcept {
    for (Section& section : sections_) {
        section.chain.forExport();
    }
}

} // namespace ghostnote::audio
