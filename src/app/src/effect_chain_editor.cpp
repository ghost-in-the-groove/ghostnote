// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_chain_editor.hpp"

#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_view.hpp"
#include "mix_lane.hpp"
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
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
// A cabinet, a split, a mix, a capture, a gate, an octaver and a whammy
// pedal sit only in a rig (core::onlyInRig()), never in a chain.
static_assert(kMenuOrder.size() + 7 == core::kEnumCount<core::EffectKind>,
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
    if (document_) {
        // Every edit, undo and redo, another song, and the caret moving to
        // another track.
        connect(document_, &ScoreDocument::songChanged, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::songReplaced, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::caretChanged, this, &EffectChainEditor::sync);
    }
    emit documentChanged();
    sync();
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
    const int track = document_->caretTrack();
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
        document_->refuse(QString::fromUtf8(refused.what()));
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
    const bool added = edit([&](const core::Song& song, core::ChainPlace place) {
        return core::addEffect(song, place, *made, before);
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
    const int at = rowOfId(id);
    return at >= 0 && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectParameter(song, place, static_cast<std::size_t>(at),
                                               parameter, value);
           });
}

bool EffectChainEditor::writeBypass(core::EffectId id, bool bypassed) {
    const int at = rowOfId(id);
    return at >= 0 && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::bypassEffect(song, place, static_cast<std::size_t>(at), bypassed);
           });
}

bool EffectChainEditor::writeReset(core::EffectId id, std::span<const std::size_t> places) {
    const int at = rowOfId(id);
    return at >= 0 && edit([&](const core::Song& song, core::ChainPlace place) {
               return places.empty()
                          ? core::resetEffect(song, place, static_cast<std::size_t>(at))
                          : core::resetEffect(song, place, static_cast<std::size_t>(at), places);
           });
}

bool EffectChainEditor::writeMacro(core::EffectId id, std::size_t macro, double position) {
    const std::vector<core::Effect>* chain = effects();
    const std::optional<std::size_t> at =
        chain != nullptr ? core::effectIndexOf(*chain, id) : std::nullopt;
    return at && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectMacro(song, place, *at, macro, position);
           });
}

bool EffectChainEditor::hearValue(core::EffectId id, std::size_t parameter, double value) {
    if (!place_ || !document_) {
        return false;
    }
    document_->previewEffect(
        {.place = *place_, .id = id, .parameter = parameter, .value = value});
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
    return openId() == 0 ? QString() : QStringLiteral("%1:%2").arg(chain_).arg(openId());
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
