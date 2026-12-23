// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_chain_editor.hpp"

#include <ghostnote/core/effect_address.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_kind_facts.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_view.hpp"
#include "failure_text.hpp"
#include "mix_lane.hpp"
#include "song_memory.hpp"
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

// The kinds as the Add menu lists them: what a song built around guitars
// needs most first (docs/effects-study.md, section 10), the utility last.
constexpr std::array kMenuOrder{
    core::EffectKind::Equalizer,       core::EffectKind::Compressor, core::EffectKind::Saturation,
    core::EffectKind::Reverb,          core::EffectKind::Delay,      core::EffectKind::Limiter,
    core::EffectKind::TransientShaper, core::EffectKind::Multiband,  core::EffectKind::Overdrive,
    core::EffectKind::Distortion,      core::EffectKind::Fuzz,       core::EffectKind::Amp,
    core::EffectKind::Chorus,          core::EffectKind::Flanger,    core::EffectKind::Phaser,
    core::EffectKind::Tremolo,         core::EffectKind::Rotary,     core::EffectKind::Wah,
    core::EffectKind::Volume,          core::EffectKind::Utility,
};
// The kinds that sit only in a rig (core::onlyInRig()) are never in a chain.
static_assert(kMenuOrder.size() == core::chainKindCount(),
              "every kind of effect a chain takes is offered");

std::optional<core::Bus> busNamed(const QString& chain) {
    if (chain == QLatin1String("reverb")) {
        return core::Bus::Reverb;
    }
    if (chain == QLatin1String("delay")) {
        return core::Bus::Delay;
    }
    if (chain == QLatin1String("master")) {
        return core::Bus::Master;
    }
    return std::nullopt;
}

} // namespace

EffectChainEditor::EffectChainEditor(QObject* parent) : EffectEditor(parent) {}

void EffectChainEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (pinnedTrack_ != -1) {
        pinnedTrack_ = -1;
        emit pinnedTrackChanged();
    }
    forgetPresets();
    if (document_) {
        // Every edit, undo and redo, another song, and the caret moving to
        // another track.
        connect(document_, &ScoreDocument::songChanged, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::songReplaced, this, &EffectChainEditor::songOpened);
        connect(document_, &ScoreDocument::caretChanged, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::historyStepping, this, &EffectEditor::historyStepping);
    }
    emit documentChanged();
    sync();
}

void EffectChainEditor::setPinnedTrack(int track) {
    if (pinnedTrack_ == track) {
        return;
    }
    endChainPresetPreview();
    pinnedTrack_ = track;
    pinnedNumber_ = document_ && track >= 0
                        ? SongMemory::of(*document_).trackNumber(static_cast<std::size_t>(track))
                        : 0;
    sync();
    emit pinnedTrackChanged();
}

void EffectChainEditor::setChain(const QString& chain) {
    const QString known = busNamed(chain) ? chain : QStringLiteral("track");
    if (chain_ == known) {
        return;
    }
    chain_ = known;
    emit chainChanged();
    if (openId() != 0) {
        emit viewChanged();
    }
    sync();
}

int EffectChainEditor::track() const noexcept {
    return place_ && place_->track ? static_cast<int>(*place_->track) : -1;
}

QVariantList EffectChainEditor::kinds() {
    QVariantList kinds;
    kinds.reserve(static_cast<qsizetype>(kMenuOrder.size()));
    for (const core::EffectKind kind : kMenuOrder) {
        kinds.push_back(QVariantMap{
            {QStringLiteral("kind"), QString::fromUtf8(core::nameOf(kind))},
            {QStringLiteral("name"), formatEffectName(kind)},
        });
    }
    return kinds;
}

std::optional<core::ChainPlace> EffectChainEditor::placeNow() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        return std::nullopt;
    }
    if (const std::optional<core::Bus> bus = busNamed(chain_)) {
        return core::ChainPlace::ofBus(*bus);
    }
    const int track = pinnedTrack_ >= 0 ? pinnedTrack_ : document_->caretTrack();
    if (track < 0 || static_cast<std::size_t>(track) >= song->trackCount()) {
        return std::nullopt;
    }
    return core::ChainPlace::ofTrack(static_cast<std::size_t>(track));
}

const std::vector<core::Effect>* EffectChainEditor::effects() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    return song != nullptr && place_ ? &song->effects(*place_) : nullptr;
}

void EffectChainEditor::sync() {
    if (pinnedTrack_ >= 0) {
        // The track pinned, wherever the tracks around it left it.
        const std::optional<std::size_t> at =
            document_ && document_->editedSong() != nullptr
                ? SongMemory::of(*document_).trackNumbered(pinnedNumber_)
                : std::nullopt;
        const int now = at ? static_cast<int>(*at) : -1;
        if (now != pinnedTrack_) {
            pinnedTrack_ = now;
            emit pinnedTrackChanged();
        }
    }
    const std::optional<core::ChainPlace> place = placeNow();
    std::vector<Row> rows;
    if (place) {
        const std::vector<core::Effect>& chain = document_->editedSong()->effects(*place);
        rows.reserve(chain.size());
        for (const core::Effect& effect : chain) {
            rows.push_back(rowOf(effect));
        }
    }
    const bool placeMoved = place != place_;
    showRows(std::move(rows), placeMoved, [&] {
        place_ = place;
        emit placeChanged();
    });
}

template <typename Make>
bool EffectChainEditor::edit(Make make) {
    if (!document_ || !place_ || document_->editedSong() == nullptr) {
        return false;
    }
    std::unique_ptr<core::Command> command;
    try {
        command = make(*document_->editedSong(), *place_);
    } catch (const std::exception& refused) {
        document_->refuse(failureText(refused));
        return false;
    }
    return command && document_->executeEdit(std::move(command));
}

bool EffectChainEditor::add(const QString& kind, int at) {
    const std::optional<core::EffectKind> made =
        core::parseName<core::EffectKind>(kind.toStdString());
    if (!made) {
        return false;
    }
    if (full()) {
        if (document_) {
            document_->refuse(tr("A chain holds %n effects at most.", "", most()));
        }
        return false;
    }
    const std::optional<std::size_t> before =
        at >= 0 && at < count() ? std::optional<std::size_t>(static_cast<std::size_t>(at))
                                : std::nullopt;
    // The player's own default for the kind, when they made one: the effect
    // starts from it, in the same step.
    const std::vector<double> start = ownStart(*made);
    const bool added = edit([&](const core::Song& song, core::ChainPlace place) {
        return core::addEffect(song, place, *made, before, start);
    });
    if (added) {
        setCurrent(before ? at : count() - 1);
    }
    return added;
}

void EffectChainEditor::remove(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    // The current card stays on its effect (sync()); the one taken out
    // leaves the effect after it current, or the one before at the end.
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::removeEffect(song, place, static_cast<std::size_t>(index));
    });
}

void EffectChainEditor::move(int from, int to) {
    if (from < 0 || from >= count() || to < 0 || to >= count() || from == to) {
        return;
    }
    // The current card stays on its effect, wherever the move leaves it
    // (sync()).
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::moveEffect(song, place, static_cast<std::size_t>(from),
                                static_cast<std::size_t>(to));
    });
}

void EffectChainEditor::songOpened() {
    endChainPresetPreview();
    chainList_.clear();
    setPinnedTrack(-1);
    forgetPresets();
    sync();
}

// ---- Chain presets (ADR-0413, section 7; ADR-0457) ---------------------------------

QVariantList EffectChainEditor::chainPresetList(const QString& search) {
    endChainPresetPreview();
    chainList_.clear();
    QVariantList rows;
    const std::vector<core::Effect>* chain = effects();
    if (chain == nullptr) {
        return rows;
    }
    chainList_ = presetStore().chainPresets(search);
    rows.reserve(static_cast<qsizetype>(chainList_.size()));
    for (std::size_t r = 0; r < chainList_.size(); ++r) {
        const EffectPresetStore::Entry& entry = chainList_[r];
        rows.push_back(QVariantMap{
            {QStringLiteral("row"), static_cast<int>(r)},
            {QStringLiteral("title"), entry.title},
            {QStringLiteral("tags"), entry.tags.join(QStringLiteral(", "))},
            {QStringLiteral("mine"), entry.source == EffectPresetStore::Source::Player},
            {QStringLiteral("usable"), entry.usable()},
            {QStringLiteral("problem"), entry.problem},
            {QStringLiteral("fits"), entry.preset && core::chainPresetFits(*chain, *entry.preset)},
        });
    }
    return rows;
}

bool EffectChainEditor::previewChainPreset(int row) {
    const std::vector<core::Effect>* chain = effects();
    if (chain == nullptr || row < 0 || static_cast<std::size_t>(row) >= chainList_.size()) {
        return false;
    }
    const std::shared_ptr<const core::PresetFile>& preset =
        chainList_[static_cast<std::size_t>(row)].preset;
    if (!preset || !core::chainPresetFits(*chain, *preset)) {
        endChainPresetPreview();
        return false;
    }
    auto wanted = preset->effects.begin();
    for (const core::Effect& effect : *chain) {
        if (core::isReturnFader(effect)) {
            continue; // the return's level, which a preset leaves alone
        }
        const core::EffectId id = effect.id;
        auto heard =
            std::ranges::find_if(chainHeard_, [id](const auto& each) { return each.first == id; });
        if (heard == chainHeard_.end()) {
            chainHeard_.emplace_back(id, std::vector<bool>{});
            heard = chainHeard_.end() - 1;
        }
        hearValues(id, wanted->values, heard->second);
        ++wanted;
    }
    return true;
}

void EffectChainEditor::endChainPresetPreview() {
    for (auto& heard : chainHeard_) {
        endHearing(heard.first, heard.second, false);
    }
    chainHeard_.clear();
}

bool EffectChainEditor::chooseChainPreset(int row) {
    if (row < 0 || static_cast<std::size_t>(row) >= chainList_.size()) {
        return false;
    }
    const std::shared_ptr<const core::PresetFile> preset =
        chainList_[static_cast<std::size_t>(row)].preset;
    if (!preset) {
        return false;
    }
    const bool changed = edit([&](const core::Song& song, core::ChainPlace place) {
        return core::applyChainPreset(song, place, *preset);
    });
    // The effects heard are gone (their identifiers with them), or stand at
    // the preset's values already.
    for (auto& heard : chainHeard_) {
        endHearing(heard.first, heard.second, changed);
    }
    chainHeard_.clear();
    return changed;
}

bool EffectChainEditor::saveChainPresetAs(const QString& name, const QString& tags) {
    const std::vector<core::Effect>* chain = effects();
    const QString title = name.trimmed();
    if (chain == nullptr) {
        return false;
    }
    if (std::ranges::all_of(*chain, core::isReturnFader)) {
        emit presetFailed(tr("A chain with no effect makes no preset."));
        return false;
    }
    if (title.isEmpty() || title.toUtf8().size() > static_cast<qsizetype>(core::kMaxPresetName)) {
        emit presetFailed(tr("A preset needs a name of 1 to %1 characters.")
                              .arg(static_cast<int>(core::kMaxPresetName)));
        return false;
    }
    const std::optional<EffectPresetStore::Entry> had =
        presetStore().playersNamed(std::nullopt, title);
    try {
        const core::PresetFile preset =
            core::chainPresetOf(*chain, title.toStdString(), core::presetTags(tags.toStdString()));
        if (auto saved = presetStore().save(preset, had ? had->file : QString{}); !saved) {
            emit presetFailed(saved.error());
            return false;
        }
    } catch (const std::invalid_argument& refused) {
        emit presetFailed(failureText(refused));
        return false;
    }
    return true;
}

bool EffectChainEditor::hasChainPreset(const QString& name) {
    return presetStore().playersNamed(std::nullopt, name.trimmed()).has_value();
}

bool EffectChainEditor::removeChainPreset(int row) {
    if (row < 0 || static_cast<std::size_t>(row) >= chainList_.size() ||
        chainList_[static_cast<std::size_t>(row)].source != EffectPresetStore::Source::Player) {
        return false;
    }
    if (auto removed = presetStore().remove(chainList_[static_cast<std::size_t>(row)].file);
        !removed) {
        emit presetFailed(removed.error());
        return false;
    }
    chainList_.clear();
    return true;
}

// ---- What the frame reads and writes of an effect (EffectEditor) -------------

const core::Effect* EffectChainEditor::effectWithId(core::EffectId id) const {
    const std::vector<core::Effect>* chain = effects();
    if (chain == nullptr || id == 0) {
        return nullptr;
    }
    const std::optional<std::size_t> at = core::effectIndexOf(*chain, id);
    return at && *at < chain->size() ? &(*chain)[*at] : nullptr;
}

bool EffectChainEditor::writeValue(core::EffectId id, std::size_t parameter, double value) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectParameter(song, core::ChainEffectAddress{place, id}, parameter,
                                               value);
           });
}

bool EffectChainEditor::writeValues(core::EffectId id, std::span<const core::ParameterValue> values,
                                    std::string_view name) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectParameters(song, core::ChainEffectAddress{place, id}, values,
                                                name);
           });
}

QString EffectChainEditor::presetPlace() const {
    if (!place_) {
        return {};
    }
    return place_->track && document_
               ? QStringLiteral("track:%1")
                     .arg(SongMemory::of(*document_).trackNumber(*place_->track))
               : QString::fromUtf8(core::nameOf(place_->bus));
}

bool EffectChainEditor::writeBypass(core::EffectId id, bool bypassed) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::bypassEffect(song, core::ChainEffectAddress{place, id}, bypassed);
           });
}

bool EffectChainEditor::writeReset(core::EffectId id, std::span<const std::size_t> places,
                                   std::span<const double> to) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::resetEffect(song, core::ChainEffectAddress{place, id}, places, to);
           });
}

bool EffectChainEditor::writeMacro(core::EffectId id, std::size_t macro, double position) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectMacro(song, core::ChainEffectAddress{place, id}, macro,
                                           position);
           });
}

bool EffectChainEditor::hearValue(core::EffectId id, std::size_t parameter, double value) {
    if (!place_ || !document_) {
        return false;
    }
    document_->previewEffect({.place = *place_, .id = id, .parameter = parameter, .value = value});
    return true;
}

void EffectChainEditor::hearPart(core::EffectId id, std::optional<std::size_t> part) {
    if (document_ && place_) {
        document_->soloEffect({.place = *place_, .id = id, .part = part});
    }
}

core::ValueReading EffectChainEditor::valueReading() const {
    core::ValueReading reading;
    if (const core::Song* song = document_ ? document_->editedSong() : nullptr;
        song != nullptr && song->measureCount() > 0) {
        const auto measure =
            std::min(static_cast<std::size_t>(std::max(0, document_->caretMeasure())),
                     song->measureCount() - 1);
        reading.secondsPerWhole = song->tempoAt(measure).secondsFor(core::Fraction(1));
    }
    return reading;
}

bool EffectChainEditor::editOpen(const OpenEdit& make) {
    const int at = open();
    if (at < 0 || openEffectNow() == nullptr) {
        return false;
    }
    return edit([&](const core::Song& song, core::ChainPlace place) {
        return make(song, place, static_cast<std::size_t>(at));
    });
}

// ---- The view kept ----------------------------------------------------------------

QString EffectChainEditor::view() const {
    return (openId() == 0 || (track() >= 0 && track() != document_->caretTrack()))
               ? QString()
               : QStringLiteral("%1:%2").arg(chain_).arg(openId());
}

void EffectChainEditor::setView(const QString& view) {
    const qsizetype colon = view.lastIndexOf(QLatin1Char(':'));
    bool number = false;
    const uint id = colon > 0 ? view.mid(colon + 1).toUInt(&number) : 0U;
    if (!number || id == 0 || id > core::kMaxEffectId) {
        setOpenId(0);
        return;
    }
    setChain(view.left(colon));
    setOpenId(static_cast<int>(id));
}

} // namespace ghostnote::app
