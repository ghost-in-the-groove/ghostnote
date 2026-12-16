// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_editor.hpp"

#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_view.hpp"
#include "mix_lane.hpp"
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

using EqP = core::EqParameter;

// Whether section `section` of `strip` is empty and the rig has nothing of what
// it is for: no amp, no cabinet.
bool vacantSection(const RigStrip& strip, std::size_t section) {
    if (!strip.sections[section].empty()) {
        return false;
    }
    return (section == static_cast<std::size_t>(StripSection::Amp) && !strip.hasAmp) ||
           (section == static_cast<std::size_t>(StripSection::Cabinet) && !strip.hasCabinet);
}

} // namespace

RigEditor::RigEditor(QObject* parent) : EffectEditor(parent) {
    // The view of the open block going lets go of what was heard through it.
    connect(this, &EffectEditor::openChanged, this, &RigEditor::letAllGo);
    // The strip's cards read rows that change alone.
    connect(this, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex& first, const QModelIndex& last) {
                for (RigStripModel* strip : strips_) {
                    if (strip != nullptr) {
                        strip->rowsChanged(first.row(), last.row());
                    }
                }
            });
}

RigEditor::~RigEditor() {
    letAllGo();
}

void RigEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    letAllGo();
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        // Every edit, undo and redo, another song, and the caret moving to
        // another measure or track.
        connect(document_, &ScoreDocument::songChanged, this, &RigEditor::sync);
        connect(document_, &ScoreDocument::songReplaced, this, &RigEditor::sync);
        connect(document_, &ScoreDocument::caretChanged, this, &RigEditor::sync);
    }
    emit documentChanged();
    sync();
}

int RigEditor::track() const noexcept {
    return track_;
}

int RigEditor::rigId() const noexcept {
    return shown_ ? static_cast<int>(shown_->rig) : 0;
}

QString RigEditor::rigName() const {
    return name_;
}

double RigEditor::trim() const {
    return trim_;
}

QVariantList RigEditor::builtins() {
    QVariantList list;
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        list.push_back(QVariantMap{
            {QStringLiteral("name"), QString::fromUtf8(each.name.data(),
                                                       static_cast<qsizetype>(each.name.size()))},
            {QStringLiteral("title"), QString::fromUtf8(each.title.data(),
                                                        static_cast<qsizetype>(each.title.size()))},
            {QStringLiteral("description"),
             QString::fromUtf8(each.description.data(),
                               static_cast<qsizetype>(each.description.size()))},
        });
    }
    return list;
}

// ---- What the caret's track plays ---------------------------------------------

const core::Rig* RigEditor::inForceAt(const core::Track& held, std::size_t measure) {
    const std::vector<core::Rig>& rigs = held.rigs();
    if (rigs.empty()) {
        return nullptr;
    }
    const core::Rig* now = &rigs.front();
    for (const core::RigChange& change : held.rigChanges()) {
        if (change.measure > measure) {
            break;
        }
        if (const core::Rig* named = core::findRig(rigs, change.rig)) {
            now = named;
        }
    }
    return now;
}

std::optional<RigEditor::Shown> RigEditor::shownNow(bool& onTrack) {
    onTrack = false;
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        pinned_.reset();
        return std::nullopt;
    }
    const int caret = document_->caretTrack();
    if (caret < 0 || static_cast<std::size_t>(caret) >= song->trackCount()) {
        pinned_.reset();
        return std::nullopt;
    }
    onTrack = true;
    const core::Track& track = song->track(static_cast<std::size_t>(caret));
    const core::Rig* inForce =
        inForceAt(track, static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
    if (inForce == nullptr) {
        pinned_.reset();
        return std::nullopt;
    }
    if (pinned_) {
        if (pinned_->track == static_cast<std::size_t>(caret) && pinnedOver_ == inForce->id &&
            core::findRig(track.rigs(), pinned_->rig) != nullptr) {
            return pinned_;
        }
        pinned_.reset();
    }
    return Shown{.track = static_cast<std::size_t>(caret), .rig = inForce->id};
}

const core::Rig* RigEditor::rigNow() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !shown_ || shown_->track >= song->trackCount()) {
        return nullptr;
    }
    return core::findRig(song->track(shown_->track).rigs(), shown_->rig);
}

QVariantList RigEditor::rigsOf(const core::Song& song, std::size_t which,
                               std::size_t measure) const {
    const core::Track& held = song.track(which);
    const core::Rig* playing = inForceAt(held, measure);
    QVariantList list;
    list.reserve(static_cast<qsizetype>(held.rigs().size()));
    for (std::size_t at = 0; at < held.rigs().size(); ++at) {
        const core::Rig& rig = held.rigs()[at];
        // Where it first plays: the start for the first, else the first change
        // that names it.
        QString note = tr("not used yet");
        if (at == 0) {
            note = tr("from the start");
        } else {
            const auto change = std::ranges::find(held.rigChanges(), rig.id, &core::RigChange::rig);
            if (change != held.rigChanges().end()) {
                note = tr("from measure %1").arg(change->measure + 1);
            }
        }
        list.push_back(QVariantMap{
            {QStringLiteral("id"), static_cast<int>(rig.id)},
            {QStringLiteral("name"), QString::fromStdString(rig.name)},
            {QStringLiteral("note"), note},
            {QStringLiteral("shown"), shown_ && shown_->rig == rig.id},
            {QStringLiteral("playing"), playing != nullptr && playing->id == rig.id},
        });
    }
    return list;
}

void RigEditor::sync() {
    bool onTrack = false;
    const std::optional<Shown> shown = shownNow(onTrack);
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const core::Rig* rig = nullptr;
    if (shown && song != nullptr) {
        rig = core::findRig(song->track(shown->track).rigs(), shown->rig);
    }
    std::vector<Row> rows;
    if (rig != nullptr) {
        rows.reserve(rig->blocks.size());
        for (const core::RigBlock& block : rig->blocks) {
            // A block is its own identifier, whatever its effect's is.
            Row row = rowOf(block.effect);
            row.id = block.id;
            rows.push_back(row);
        }
    }
    const bool placeMoved = shown != shown_;
    if (placeMoved) {
        letAllGo(); // the knobs of the rig that goes
    }
    const int caretTrack = onTrack ? document_->caretTrack() : -1;
    const bool moved = placeMoved || onTrack != ready_ || caretTrack != track_;
    const bool otherRig = placeMoved && shown_.has_value() && shown.has_value();
    showRows(std::move(rows), placeMoved, [&] {
        shown_ = shown;
        ready_ = onTrack;
        track_ = caretTrack;
        // A block's identifier names it within its rig only: another rig opens
        // no block (the rig the window had when it last closed opens its own).
        if (otherRig) {
            setOpenId(0);
        }
    });
    ready_ = onTrack;
    track_ = caretTrack;
    if (moved) {
        emit placeChanged();
    }

    // Its name, its trim and the track's rigs.
    QVariantList chips;
    QString called;
    double trimmed = 0.0;
    if (onTrack && song != nullptr) {
        chips = rigsOf(*song, static_cast<std::size_t>(caretTrack),
                       static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
    }
    if (rig != nullptr) {
        called = QString::fromStdString(rig->name);
        trimmed = rig->trim;
    }
    if (chips != rigs_ || called != name_ || trimmed != trim_) {
        rigs_ = std::move(chips);
        name_ = std::move(called);
        trim_ = trimmed;
        emit rigsChanged();
    }
    refreshStrip();
}

void RigEditor::refreshStrip() {
    // Nothing is laid out while no strip asks for it (the tab was never open).
    if (std::ranges::all_of(strips_, [](const RigStripModel* strip) { return strip == nullptr; })) {
        return;
    }
    const core::Rig* rig = rigNow();
    const RigStrip strip = rig != nullptr ? rigStrip(*rig) : RigStrip{};
    for (std::size_t s = 0; s < strips_.size(); ++s) {
        if (strips_[s] != nullptr) {
            strips_[s]->take(strip.sections[s], vacantSection(strip, s));
        }
    }
}

RigStripModel* RigEditor::section(int part) {
    if (part < 0 || static_cast<std::size_t>(part) >= strips_.size()) {
        return nullptr;
    }
    RigStripModel*& made = strips_[static_cast<std::size_t>(part)];
    if (made == nullptr) {
        made = new RigStripModel(this, static_cast<StripSection>(part), this);
        const core::Rig* rig = rigNow();
        const RigStrip strip = rig != nullptr ? rigStrip(*rig) : RigStrip{};
        made->take(strip.sections[static_cast<std::size_t>(part)],
                   vacantSection(strip, static_cast<std::size_t>(part)));
    }
    return made;
}

QVariantList RigEditor::kindsOf(int part) {
    QVariantList kinds;
    if (part < 0 || static_cast<std::size_t>(part) >= kStripSections) {
        return kinds;
    }
    for (const core::EffectKind kind : kindsOfSection(static_cast<StripSection>(part))) {
        kinds.push_back(QVariantMap{
            {QStringLiteral("kind"), QString::fromUtf8(core::nameOf(kind))},
            {QStringLiteral("name"), formatEffectName(kind)},
        });
    }
    return kinds;
}

template <typename Make>
bool RigEditor::edit(Make make) {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !shown_) {
        return false;
    }
    std::unique_ptr<core::Command> command;
    try {
        command = make(*song, shown_->track, shown_->rig);
    } catch (const std::exception& refused) {
        document_->refuse(QString::fromUtf8(refused.what()));
        return false;
    }
    return command && document_->executeEdit(std::move(command));
}

std::optional<core::RigBlockId> RigEditor::blockAt(std::size_t place) const {
    const core::Rig* rig = rigNow();
    if (rig == nullptr || place >= rig->blocks.size()) {
        return std::nullopt;
    }
    return rig->blocks[place].id;
}

// ---- Editing the rig -----------------------------------------------------------------

bool RigEditor::add(const QString& kind, int part) {
    const std::optional<core::EffectKind> made =
        core::parseName<core::EffectKind>(kind.toStdString());
    const core::Rig* rig = rigNow();
    if (!made || rig == nullptr || part < 0 || static_cast<std::size_t>(part) >= kStripSections) {
        return false;
    }
    if (full()) {
        document_->refuse(tr("A rig holds %n blocks at most.", "", most()));
        return false;
    }
    // In front of the first block of what comes after the section; an octaver
    // or a whammy pedal goes to the rig's input wherever it is asked for.
    std::optional<core::RigBlockId> before;
    if (!core::madeAtSource(*made)) {
        const auto where = static_cast<StripSection>(part);
        std::optional<std::size_t> place;
        if (where == StripSection::Input) {
            place = rigStrip(*rig).firstFrom(StripSection::Pedals);
        } else if (where != StripSection::AfterAmp) {
            place = rigStrip(*rig).firstFrom(static_cast<StripSection>(part + 1));
        }
        if (place) {
            before = blockAt(*place);
        }
    }
    const core::RigBlockId fresh = rig->nextBlock;
    const bool added = edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::addRigBlock(song, at, of, *made, before);
    });
    if (added) {
        setCurrent(rowOfId(fresh));
    }
    return added;
}

void RigEditor::remove(int row) {
    const std::optional<core::RigBlockId> block =
        row >= 0 ? blockAt(static_cast<std::size_t>(row)) : std::nullopt;
    if (!block) {
        return;
    }
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::removeRigBlock(song, at, of, *block);
    });
}

void RigEditor::move(int from, int to) {
    if (from < 0 || from >= count() || to < 0 || to >= count() || from == to) {
        return;
    }
    const std::optional<core::RigBlockId> block = blockAt(static_cast<std::size_t>(from));
    // The block goes in front of the one that stands where it will end.
    const std::optional<core::RigBlockId> before =
        blockAt(static_cast<std::size_t>(to > from ? to + 1 : to));
    if (!block) {
        return;
    }
    // The current card stays on its block, wherever the move leaves it
    // (sync()).
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::moveRigBlock(song, at, of, *block, before);
    });
}

void RigEditor::moveTo(int row, int part, int slot) {
    const core::Rig* rig = rigNow();
    const std::optional<core::RigBlockId> block =
        row >= 0 ? blockAt(static_cast<std::size_t>(row)) : std::nullopt;
    if (rig == nullptr || !block || part < 0 || static_cast<std::size_t>(part) >= kStripSections ||
        slot < 0) {
        return;
    }
    const RigStrip strip = rigStrip(*rig);
    const std::vector<StripEntry>& entries = strip.sections[static_cast<std::size_t>(part)];
    std::optional<std::size_t> place;
    if (static_cast<std::size_t>(slot) < entries.size()) {
        place = entries[static_cast<std::size_t>(slot)].first();
    } else if (static_cast<std::size_t>(part) + 1 < kStripSections) {
        place = strip.firstFrom(static_cast<StripSection>(part + 1));
    }
    if (place && *place == static_cast<std::size_t>(row)) {
        return; // dropped in front of itself
    }
    const std::optional<core::RigBlockId> before =
        place ? blockAt(*place) : std::optional<core::RigBlockId>();
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::moveRigBlock(song, at, of, *block, before);
    });
}

void RigEditor::showRig(int rig) {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !ready_ || rig <= 0) {
        return;
    }
    const auto track = static_cast<std::size_t>(track_);
    const core::Rig* wanted = core::findRig(song->track(track).rigs(), static_cast<core::RigId>(rig));
    const core::Rig* playing =
        inForceAt(song->track(track), static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
    if (wanted == nullptr || playing == nullptr) {
        return;
    }
    pinned_ = Shown{.track = track, .rig = wanted->id};
    pinnedOver_ = playing->id;
    sync();
}

bool RigEditor::loadBuiltin(const QString& name) {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const std::optional<std::size_t> found = core::findBuiltinRig(name.toStdString());
    if (song == nullptr || !ready_ || !found) {
        return false;
    }
    const auto track = static_cast<std::size_t>(track_);
    std::unique_ptr<core::Command> command;
    try {
        command = core::loadRig(*song, track, core::builtinRigs()[*found].rig);
    } catch (const std::exception& refused) {
        document_->refuse(QString::fromUtf8(refused.what()));
        return false;
    }
    if (!command || !document_->executeEdit(std::move(command))) {
        return false;
    }
    // The rig added is the track's last: shown, whatever plays at the caret.
    const core::Song* edited = document_->editedSong();
    if (edited != nullptr && track < edited->trackCount() &&
        !edited->track(track).rigs().empty()) {
        const core::Track& held = edited->track(track);
        const core::Rig* playing = inForceAt(
            held, static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
        pinned_ = Shown{.track = track, .rig = held.rigs().back().id};
        pinnedOver_ = playing != nullptr ? playing->id : 0;
        sync();
    }
    return true;
}

// ---- What the frame reads and writes of a block (EffectEditor) ---------------------------

const core::Effect* RigEditor::effectWithId(core::EffectId id) const {
    const core::Rig* rig = rigNow();
    const core::RigBlock* block = rig != nullptr && id != 0 ? rig->find(id) : nullptr;
    return block != nullptr ? &block->effect : nullptr;
}

bool RigEditor::writeValue(core::EffectId id, std::size_t parameter, double value) {
    const core::ParameterValue one{.parameter = parameter, .value = value};
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::setRigBlockParameters(song, at, of, id, std::span(&one, 1));
    });
}

bool RigEditor::writeBypass(core::EffectId id, bool bypassed) {
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::bypassRigBlock(song, at, of, id, bypassed);
    });
}

bool RigEditor::writeReset(core::EffectId id, std::span<const std::size_t> places) {
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::resetRigBlock(song, at, of, id, places);
    });
}

bool RigEditor::writeMacro(core::EffectId id, std::size_t macro, double position) {
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::setRigBlockMacro(song, at, of, id, macro, position);
    });
}

bool RigEditor::hearValue(core::EffectId id, std::size_t parameter, double value) {
    if (!document_ || !shown_) {
        return false;
    }
    const audio::RigKnob knob = audio::RigKnob::ofBlock(shown_->track, shown_->rig, id, parameter);
    if (std::ranges::find(held_, knob) == held_.end()) {
        held_.push_back(knob);
    }
    document_->previewRig({.knob = knob, .value = value});
    return true;
}

void RigEditor::hearEnd(core::EffectId id, std::size_t parameter, bool /*edited*/) {
    // A hold ends only by being let go, whether the edit was made or not; the
    // edit, when there was one, has been made by now.
    if (!document_ || !shown_) {
        return;
    }
    const audio::RigKnob knob = audio::RigKnob::ofBlock(shown_->track, shown_->rig, id, parameter);
    const auto held = std::ranges::find(held_, knob);
    if (held == held_.end()) {
        return;
    }
    held_.erase(held);
    document_->previewRig({.knob = knob});
}

void RigEditor::letAllGo() {
    if (held_.empty()) {
        return;
    }
    const std::vector<audio::RigKnob> held = std::move(held_);
    held_.clear();
    if (!document_) {
        return;
    }
    for (const audio::RigKnob& knob : held) {
        document_->previewRig({.knob = knob});
    }
}

core::ValueReading RigEditor::valueReading() const {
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

bool RigEditor::editBand(const BandEdit& wanted) {
    const core::Effect* effect = openEffectNow();
    if (effect == nullptr || effect->kind != core::EffectKind::Equalizer || !document_) {
        return false;
    }
    // A band is six values of the equaliser's: written as core writes a chain's
    // band, as the values that differ.
    std::vector<double> next = effect->values;
    std::string_view name;
    try {
        switch (wanted.kind) {
        case BandEdit::Kind::Add: {
            if (wanted.value.shape == core::EqShape::None) {
                throw std::invalid_argument("a band needs a shape");
            }
            const std::optional<std::size_t> spare = core::firstFreeEqBand(next);
            if (!spare) {
                throw std::invalid_argument(std::format("an eq holds at most {} bands", EqP::kBands));
            }
            core::setEqBand(next, *spare, wanted.value);
            name = core::edit_names::kAddBand;
            break;
        }
        case BandEdit::Kind::Change:
            if (wanted.band >= EqP::kBands) {
                throw std::out_of_range(std::format("an eq has no band {}", wanted.band));
            }
            if (wanted.value.shape == core::EqShape::None) {
                throw std::invalid_argument("a band needs a shape");
            }
            core::setEqBand(next, wanted.band, wanted.value);
            name = core::edit_names::kChangeBand;
            break;
        case BandEdit::Kind::Remove:
            if (wanted.band >= EqP::kBands) {
                throw std::out_of_range(std::format("an eq has no band {}", wanted.band));
            }
            if (core::eqBand(next, wanted.band).shape == core::EqShape::None) {
                throw std::invalid_argument(std::format("band {} is free already", wanted.band));
            }
            core::setEqBand(next, wanted.band, core::EqBand{});
            name = core::edit_names::kRemoveBand;
            break;
        }
    } catch (const std::exception& refused) {
        document_->refuse(QString::fromUtf8(refused.what()));
        return false;
    }
    std::vector<core::ParameterValue> changed;
    for (std::size_t at = 0; at < next.size() && at < effect->values.size(); ++at) {
        if (next[at] != effect->values[at]) {
            changed.push_back({.parameter = at, .value = next[at]});
        }
    }
    if (changed.empty()) {
        return false;
    }
    const core::RigBlockId block = openEffectId();
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::setRigBlockParameters(song, at, of, block, changed, name);
    });
}

// ---- The view kept ---------------------------------------------------------------------

QString RigEditor::view() const {
    return openId() == 0 ? QString() : QStringLiteral("quick:%1").arg(openId());
}

void RigEditor::setView(const QString& view) {
    const qsizetype colon = view.lastIndexOf(QLatin1Char(':'));
    bool number = false;
    const uint id = colon > 0 ? view.mid(colon + 1).toUInt(&number) : 0U;
    setOpenId(number && id > 0 ? static_cast<int>(id) : 0);
}

} // namespace ghostnote::app
