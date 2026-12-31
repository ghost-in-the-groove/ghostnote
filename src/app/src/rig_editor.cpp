// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_editor.hpp"

#include <ghostnote/audio/rig.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_scale.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>

#include "effect_view.hpp"
#include "failure_text.hpp"
#include "mix_lane.hpp"
#include "rig_board_layout.hpp"
#include "rig_board_model.hpp"
#include "rig_costs.hpp"
#include "song_memory.hpp"
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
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

RigEditor::RigEditor(QObject* parent) : EffectEditor(parent), costs_(new RigCosts(*this)) {
    noticeTimer_.setSingleShot(true);
    noticeTimer_.setInterval(12000);
    connect(&noticeTimer_, &QTimer::timeout, this, &RigEditor::clearNotice);
    connect(this, &RigEditor::placeChanged, this, &RigEditor::clearNotice);
    // The view of the open block going lets go of what was heard through it.
    connect(this, &EffectEditor::openChanged, this, &RigEditor::letAllGo);
    // Choosing another block on its own gives a range up.
    connect(this, &EffectEditor::currentChanged, this, [this] {
        if (!extending_) {
            clearRange();
        }
    });
    // Another block's parameters carry other marks, and no knob is touched yet.
    connect(this, &EffectEditor::openChanged, this, [this] {
        touched_ = false;
        syncMarks();
    });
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
    // The player stops timing the rig before the editor goes.
    costs_->setWanted(false);
    letAllGo();
    // What was heard instead of the song's goes with the editor.
    if (audioAsked_ && audio_) {
        audio_->endAudition();
    }
}

RigFiles* RigEditor::files() {
    if (files_ == nullptr) {
        files_ = new RigFiles(this);
        files_->setEditor(this);
        files_->setAudio(audio_);
    }
    return files_;
}

void RigEditor::setAudio(AudioController* audio) {
    if (audio_ == audio) {
        return;
    }
    if (audio_) {
        disconnect(audio_, nullptr, this, nullptr);
        if (audioAsked_) {
            audio_->endAudition();
        }
    }
    audioAsked_ = false;
    if (direct_) {
        direct_ = false;
        emit directChanged();
    }
    audio_ = audio;
    if (files_) {
        files_->setAudio(audio_);
    }
    if (audio_) {
        // The audition ended by something else (another song opened, a track
        // that is gone, a song that could not be prepared with it): what was
        // picked is not heard any more, so it is not shown as picked.
        connect(audio_, &AudioController::auditionChanged, this, [this] {
            if (audioAsked_ && audio_ && !audio_->auditioning()) {
                audioAsked_ = false;
                if (direct_) {
                    direct_ = false;
                    emit directChanged();
                }
                if (pick_) {
                    pick_.reset();
                    sync();
                }
            }
        });
        connect(audio_, &AudioController::auditionLost, this, [this](const QString& why) {
            if (document_ && !why.isEmpty()) {
                document_->refuse(why);
            }
        });
    }
    emit audioChanged();
}

void RigEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    emit historyStepping(); // what is held is of the song that shows
    letAllGo();
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    forgetSong(); // while the song that goes is still the document's
    document_ = document;
    if (document_) {
        // Every edit, undo and redo, another song, and the caret moving to
        // another measure or track. Another song has none of what was picked.
        connect(document_, &ScoreDocument::songChanged, this, &RigEditor::sync);
        connect(document_, &ScoreDocument::songReplaced, this, [this] {
            forgetSong();
            sync();
        });
        connect(document_, &ScoreDocument::caretChanged, this, &RigEditor::sync);
        connect(document_, &ScoreDocument::historyStepping, this, &EffectEditor::historyStepping);
    }
    emit documentChanged();
    sync();
}

void RigEditor::forgetSong() {
    setBrowsing(false);
    forgetPresets();
    pick_.reset();
    pinned_.reset();
    if (shown_) {
        openAs(0);
    }
    looks_.clear();
}

int RigEditor::track() const noexcept {
    return track_;
}

QString RigEditor::meterPoint(const QString& /*chainPoint*/, const QString& side) const {
    if (!hasRig() || openId() <= 0 ||
        (side != QLatin1StringView("before") && side != QLatin1StringView("after"))) {
        return {};
    }
    return QStringLiteral("track:%1:rig:%2:%3:%4")
        .arg(track())
        .arg(rigId())
        .arg(side)
        .arg(openId());
}

QString RigEditor::reductionPoint(const QString& /*chainPoint*/) const {
    return hasRig() && openId() > 0
               ? QStringLiteral("track:%1:rig:%2:out").arg(track()).arg(rigId())
               : QString();
}

std::uint64_t RigEditor::trackNumber(int track) const {
    return document_ && track >= 0 ? document_->trackNumbers().of(static_cast<std::size_t>(track))
                                   : 0;
}

QString RigEditor::lookKey() const {
    return QStringLiteral("%1/%2").arg(trackNumber(track())).arg(rigId());
}

void RigEditor::keepLook(const QString& key, const QString& name, const QVariantMap& look) {
    looks_.insert(key + QLatin1Char('/') + name, look);
}

QVariantMap RigEditor::keptLook(const QString& key, const QString& name) const {
    return looks_.value(key + QLatin1Char('/') + name);
}

bool RigEditor::isOnB(int block) const {
    return block > 0 && onB(static_cast<core::EffectId>(block));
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
            {QStringLiteral("name"),
             QString::fromUtf8(each.name.data(), static_cast<qsizetype>(each.name.size()))},
            {QStringLiteral("title"),
             QString::fromUtf8(each.title.data(), static_cast<qsizetype>(each.title.size()))},
            {QStringLiteral("description"),
             QString::fromUtf8(each.description.data(),
                               static_cast<qsizetype>(each.description.size()))},
        });
    }
    return list;
}

// ---- What the caret's track plays ---------------------------------------------

RigEditor::Force RigEditor::forceAt(const core::Track& held, std::size_t measure) {
    const std::vector<core::Rig>& rigs = held.rigs();
    if (rigs.empty()) {
        return {};
    }
    Force now{.rig = &rigs.front(), .snapshot = std::nullopt};
    for (const core::RigChange& change : held.rigChanges()) {
        if (change.measure > measure) {
            break;
        }
        if (const core::Rig* named = core::findRig(rigs, change.rig)) {
            now = {.rig = named, .snapshot = change.snapshot};
        }
    }
    return now;
}

const core::Rig* RigEditor::inForceAt(const core::Track& held, std::size_t measure) {
    return forceAt(held, measure).rig;
}

RigEditor::Force RigEditor::forceNow() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const int caret = document_ ? document_->caretTrack() : -1;
    if (song == nullptr || caret < 0 || static_cast<std::size_t>(caret) >= song->trackCount()) {
        return {};
    }
    return forceAt(song->track(static_cast<std::size_t>(caret)),
                   static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
}

core::Rig RigEditor::viewOf(const core::Rig& rig, std::optional<std::uint8_t> slot) {
    core::Rig view = rig;
    const core::RigMoment moment{.snapshot = slot};
    for (std::size_t b = 0; b < view.blocks.size(); ++b) {
        core::Effect& effect = view.blocks[b].effect;
        for (std::size_t p = 0; p < effect.values.size(); ++p) {
            effect.values[p] = core::rigValue(rig, b, p, moment);
        }
        effect.bypassed = core::rigBypassed(rig, b, moment);
    }
    return view;
}

const core::Rig* RigEditor::viewNow() const {
    return view_ ? &*view_ : rigNow();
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
    const auto at = static_cast<std::size_t>(caret);
    const std::uint64_t number = trackNumber(caret);
    if (pinned_) {
        if (pinned_->number == number && pinnedOver_ == inForce->id &&
            core::findRig(track.rigs(), pinned_->rig) != nullptr) {
            pinned_->track = at;
            return pinned_;
        }
        pinned_.reset();
    }
    return Shown{.track = at, .number = number, .rig = inForce->id};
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
    // The rig, what the song plays at the caret and the snapshot to show.
    const core::Song* song = nullptr;
    const core::Rig* rig = nullptr;
    Force force;
    std::optional<std::uint8_t> slot;
    const auto look = [&] {
        song = document_ ? document_->editedSong() : nullptr;
        if (shown && song != nullptr) {
            rig = core::findRig(song->track(shown->track).rigs(), shown->rig);
            force = forceAt(song->track(shown->track),
                            static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
        }
        slot = snapshotNow(shown, rig, force);
    };
    look();
    if (shown_ && (!shown || shown->number != shown_->number || shown->rig != shown_->rig ||
                   slot != snapshot_)) {
        // As in a chain (EffectChainEditor::sync()): what is not in the song yet
        // is of the rig and the snapshot that show, or given up with them.
        const core::Rig* held = rigNow();
        givenUp_ = !document_ || document_->trackNumbers().at(shown_->number) != shown_->track ||
                   held == nullptr || (snapshot_ && held->snapshot(*snapshot_) == nullptr);
        emit historyStepping();
        givenUp_ = false;
        look(); // the song may have taken what waited
    }
    // The snapshot shown and what is heard instead; then the rig as the cards
    // and knobs show it.
    syncSnapshots(rig, force, slot);
    if (rig != nullptr && (snapshot_ || !rig->macros.empty())) {
        view_ = viewOf(*rig, snapshot_);
    } else {
        view_.reset();
    }
    const core::Rig* seen = view_ ? &*view_ : rig;
    std::vector<Row> rows;
    if (seen != nullptr) {
        rows.reserve(seen->blocks.size());
        for (const core::RigBlock& block : seen->blocks) {
            // A block is its own identifier, whatever its effect's is.
            Row row = rowOf(block.effect);
            row.id = block.id;
            // A cabinet or a capture with no file to play changes nothing.
            row.audible = core::blockChangesSound(block);
            rows.push_back(row);
        }
    }
    const bool placeMoved = shown != shown_;
    if (placeMoved) {
        if (direct_) {
            direct_ = false;
            emit directChanged();
        }
        letAllGo(); // the knobs of the rig that goes
        touched_ = false;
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
            openAs(0);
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
    syncMacros(rig);
    syncMarks();
    syncAudition(rig);
    refreshStrip();
    const bool placed =
        rig != nullptr && std::ranges::any_of(rig->blocks, [](const core::RigBlock& block) {
            return block.at.has_value();
        });
    if (placed != canLayOut_) {
        canLayOut_ = placed;
        emit layoutChanged();
    }
    if (rangeStart_ != 0) {
        emit rangeChanged(); // the rows moved, or the block went
    }
    emit rigSynced();
}

// ---- Snapshots, macros, marks and what is heard instead ---------------------------------

namespace {

// The words that name snapshot `slot` of `rig`; the rig's own for none.
QString snapshotLabel(const core::Rig& rig, std::optional<std::uint8_t> slot) {
    const core::RigSnapshot* snapshot = slot ? rig.snapshot(*slot) : nullptr;
    return snapshot != nullptr ? shownRigText(snapshot->name) : QString::fromStdString(rig.name);
}

} // namespace

std::optional<std::uint8_t> RigEditor::snapshotNow(const std::optional<Shown>& shown,
                                                   const core::Rig* rig, const Force& force) {
    // The snapshot the song plays for the rig shown: the change in force names
    // it, and the rig is that change's.
    std::optional<std::uint8_t> forced;
    if (rig != nullptr && force.rig != nullptr && force.rig->id == rig->id && force.snapshot &&
        rig->snapshot(*force.snapshot) != nullptr) {
        forced = force.snapshot;
    }
    forced_ = forced;
    // What the player picked still stands while the caret is in the same
    // change of the same rig of the same track, and the snapshot is still there.
    if (pick_) {
        const bool stands = shown && rig != nullptr && force.rig != nullptr &&
                            pick_->shown == *shown && pick_->over == force.rig->id &&
                            pick_->overSnapshot == force.snapshot &&
                            (!pick_->slot || rig->snapshot(*pick_->slot) != nullptr);
        const bool same = stands && force.rig->id == rig->id && pick_->slot == forced;
        if (!stands || same) {
            pick_.reset();
        }
    }
    return pick_ ? pick_->slot : forced;
}

void RigEditor::syncSnapshots(const core::Rig* rig, const Force& force,
                              std::optional<std::uint8_t> slot) {
    QString instead;
    if (pick_ && force.rig != nullptr) {
        instead = tr("Heard instead of %1").arg(snapshotLabel(*force.rig, force.snapshot));
    }
    QVariantList list;
    if (rig != nullptr) {
        list.reserve(static_cast<qsizetype>(rig->snapshots.size()));
        for (const core::RigSnapshot& each : rig->snapshots) {
            list.push_back(QVariantMap{
                {QStringLiteral("slot"), static_cast<int>(each.slot)},
                {QStringLiteral("name"), shownRigText(each.name)},
                {QStringLiteral("shown"), slot == each.slot},
                {QStringLiteral("playing"), forced_ == each.slot},
            });
        }
    }
    if (slot != snapshot_ || instead != instead_ || list != snapshots_) {
        snapshot_ = slot;
        instead_ = std::move(instead);
        snapshots_ = std::move(list);
        emit snapshotsChanged();
    }
}

QString RigEditor::snapshotName() const {
    const core::Rig* rig = rigNow();
    return rig != nullptr && snapshot_ ? snapshotLabel(*rig, snapshot_) : QString();
}

bool RigEditor::canStore() const {
    return shown_.has_value() && static_cast<std::size_t>(snapshots_.size()) < core::kMaxSnapshots;
}

QString RigEditor::storeReason() const {
    return canStore() ? QString()
                      : tr("A rig holds %n snapshots at most. Clear one to store another.", "",
                           static_cast<int>(core::kMaxSnapshots));
}

void RigEditor::syncMacros(const core::Rig* rig) {
    QVariantList macros;
    QVariantMap trim;
    if (rig != nullptr) {
        const core::RigSnapshot* shown = snapshot_ ? rig->snapshot(*snapshot_) : nullptr;
        for (const core::RigMacro& macro : rig->macros) {
            const double position =
                core::rigMacroValue(*rig, macro, core::RigMoment{.snapshot = snapshot_});
            const bool held = shown != nullptr &&
                              std::ranges::find(shown->macros, macro.slot,
                                                &core::SnapshotMacro::macro) != shown->macros.end();
            const QString name =
                macro.name.empty() ? tr("Macro %1").arg(macro.slot + 1) : shownRigText(macro.name);
            macros.push_back(QVariantMap{
                {QStringLiteral("name"), name},
                {QStringLiteral("rigKnob"), QStringLiteral("macro")},
                {QStringLiteral("slot"), static_cast<int>(macro.slot)},
                {QStringLiteral("place"), -1},
                {QStringLiteral("position"), position},
                {QStringLiteral("initial"), macro.value},
                {QStringLiteral("origin"), 0.0},
                {QStringLiteral("min"), 0.0},
                {QStringLiteral("max"), 1.0},
                {QStringLiteral("steps"), 0},
                {QStringLiteral("unit"), QStringLiteral("macro")},
                {QStringLiteral("choices"), QStringList()},
                {QStringLiteral("mark"),
                 QVariantMap{
                     {QStringLiteral("snapshot"), held},
                     {QStringLiteral("text"),
                      held ? tr("its own value in %1").arg(snapshotLabel(*rig, snapshot_))
                           : QString()},
                 }},
                {QStringLiteral("targets"), static_cast<int>(macro.targets.size())},
            });
        }
        trim = QVariantMap{
            {QStringLiteral("name"), tr("Trim")},
            {QStringLiteral("rigKnob"), QStringLiteral("trim")},
            {QStringLiteral("slot"), 0},
            {QStringLiteral("place"), -1},
            {QStringLiteral("position"), rig->trim},
            {QStringLiteral("initial"), 0.0},
            {QStringLiteral("origin"), 0.0},
            {QStringLiteral("min"), -core::kMaxRigTrim},
            {QStringLiteral("max"), core::kMaxRigTrim},
            {QStringLiteral("steps"), 0},
            {QStringLiteral("unit"), QStringLiteral("dB")},
            {QStringLiteral("choices"), QStringList()},
            // A snapshot does not hold the trim: turned with one shown, it is
            // the whole rig's.
            {QStringLiteral("mark"),
             QVariantMap{
                 {QStringLiteral("whole"), snapshot_.has_value()},
                 {QStringLiteral("text"), snapshot_ ? tr("for the whole rig") : QString()},
             }},
        };
    }
    if (macros != macros_ || trim != trimKnob_) {
        macros_ = std::move(macros);
        trimKnob_ = std::move(trim);
        emit macrosChanged();
    }
}

void RigEditor::syncMarks() {
    const core::Rig* rig = rigNow();
    const core::RigBlock* block =
        rig != nullptr && openEffectId() != 0 ? rig->find(openEffectId()) : nullptr;
    QVariantList marks;
    if (block != nullptr && open() >= 0) {
        const core::RigSnapshot* shown = snapshot_ ? rig->snapshot(*snapshot_) : nullptr;
        const core::Effect& effect = block->effect;
        const std::span<const core::EffectParameter> parameters =
            core::effectParameters(effect.kind);
        marks.reserve(static_cast<qsizetype>(parameters.size()));
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            QVariantMap mark;
            QStringList words;
            const core::MacroDriver driver = core::macroDriving(*rig, block->id, p);
            if (driver.macro != nullptr) {
                mark[QStringLiteral("macro")] = static_cast<int>(driver.macro->slot) + 1;
                const QString name = driver.macro->name.empty()
                                         ? tr("Macro %1").arg(driver.macro->slot + 1)
                                         : shownRigText(driver.macro->name);
                mark[QStringLiteral("macroName")] = name;
                mark[QStringLiteral("from")] = effectShare(parameters[p], driver.target->from);
                mark[QStringLiteral("to")] = effectShare(parameters[p], driver.target->to);
                words.push_back(tr("moved by macro %1, %2").arg(driver.macro->slot + 1).arg(name));
            }
            if (shown != nullptr) {
                const bool held =
                    std::ranges::any_of(shown->values, [&](const core::SnapshotValue& value) {
                        return value.block == block->id && value.parameter == p;
                    });
                if (held) {
                    mark[QStringLiteral("snapshot")] = true;
                    words.push_back(tr("its own value in %1").arg(snapshotLabel(*rig, snapshot_)));
                } else if (driver.macro == nullptr && !core::rigParameterMoves(effect.kind, p)) {
                    mark[QStringLiteral("whole")] = true;
                    words.push_back(tr("for the whole rig"));
                }
            }
            if (std::ranges::any_of(effect.changes, [p](const core::EffectChange& change) {
                    return change.parameter == p;
                })) {
                mark[QStringLiteral("lane")] = true;
                words.push_back(tr("changes during the song"));
            }
            const auto follows = std::ranges::find(block->follows, p, &core::RigFollow::parameter);
            if (follows != block->follows.end()) {
                const bool notes = follows->source == core::LaneSource::Notes;
                const bool wah = follows->source == core::LaneSource::Wah;
                mark[QStringLiteral("follows")] = notes ? QStringLiteral("notes")
                                                  : wah ? QStringLiteral("wah")
                                                        : QStringLiteral("whammy-bar");
                words.push_back(notes ? tr("follows the notes")
                                : wah ? tr("follows the wah marks")
                                      : tr("follows the whammy bar"));
            }
            if (!words.isEmpty()) {
                mark[QStringLiteral("text")] = words.join(QStringLiteral(", "));
            }
            marks.push_back(mark);
        }
    }
    const bool before = touchedHeld() || touchedGives();
    setMarks(std::move(marks));
    // The touched knob's possibilities depend on the marks and the snapshot.
    if (before || touchedHeld() || touchedGives()) {
        emit marksChanged();
    }
}

bool RigEditor::touchedHeld() const {
    const core::Rig* rig = rigNow();
    const core::RigSnapshot* shown =
        rig != nullptr && snapshot_ ? rig->snapshot(*snapshot_) : nullptr;
    if (shown == nullptr || !touched_) {
        return false;
    }
    if (touchedKnob_ == QStringLiteral("macro")) {
        return std::ranges::find(shown->macros, static_cast<std::uint8_t>(touchedWhich_),
                                 &core::SnapshotMacro::macro) != shown->macros.end();
    }
    return touchedKnob_.isEmpty() && open() >= 0 &&
           std::ranges::any_of(shown->values, [&](const core::SnapshotValue& value) {
               return value.block == openEffectId() &&
                      value.parameter == static_cast<std::size_t>(touchedWhich_);
           });
}

bool RigEditor::touchedGives() const {
    // A macro's value has no door to the rig in core.
    return touchedKnob_.isEmpty() && touchedHeld();
}

void RigEditor::setDirect(bool direct) {
    direct = direct && audio_ && shown_ && !browsing_;
    if (direct == direct_) {
        return;
    }
    letAllGo();
    direct_ = direct;
    syncAudition(rigNow());
    emit directChanged();
}

void RigEditor::syncAudition(const core::Rig* rig) {
    // A knob turned in it asks for its own (hearInAudition()); the song's edit
    // that ends the gesture asks again by restoreAudition().
    if (!audio_ || hearingAudition_ > 0) {
        return;
    }
    if (direct_ && rig != nullptr && shown_) {
        // An empty rig passes the track's instrument through. Keep the song
        // and the snapshot picked for the return trip untouched.
        core::Rig dry;
        dry.id = rig->id;
        dry.name = rig->name;
        audio_->auditionRig(static_cast<int>(shown_->track), std::move(dry), std::nullopt);
        audioAsked_ = true;
    } else if (pick_ && rig != nullptr && shown_) {
        audio_->auditionRig(static_cast<int>(shown_->track), *rig, snapshot_);
        audioAsked_ = true;
    } else if (audioAsked_) {
        audioAsked_ = false;
        audio_->endAudition();
    }
}

bool RigEditor::hearInAudition(std::optional<core::Rig> heard) {
    if (direct_ || !audio_ || instead_.isEmpty() || !shown_ || !heard) {
        return false;
    }
    hearingAudition_ = 1;
    audio_->auditionRig(static_cast<int>(shown_->track), std::move(*heard), snapshot_);
    audioAsked_ = true;
    return true;
}

void RigEditor::restoreAudition() {
    hearingAudition_ = 0;
    syncAudition(rigNow());
}

void RigEditor::letGoInAudition() {
    // The audition asked once more with the rig as it stands, before the hand
    // lets go: playback lets go when it plays that one, so no value steps back.
    if (!instead_.isEmpty() && audio_) {
        restoreAudition();
    }
}

namespace {

// Whether playback can hold a value of a block of `kind` while it is turned,
// without a load: what is made at the source, or what the rig takes live.
bool holdableValue(core::EffectKind kind, std::size_t parameter) {
    return core::madeAtSource(kind) || audio::Rig::holdable(kind, parameter);
}

} // namespace

bool RigEditor::holds(const core::Rig& rig, core::RigBlockId block, std::size_t parameter) {
    const core::RigBlock* found = rig.find(block);
    return found != nullptr && holdableValue(found->effect.kind, parameter);
}

bool RigEditor::macroHolds(const core::Rig& rig, int macro) {
    const core::RigMacro* found = rig.macro(static_cast<std::uint8_t>(macro));
    return found != nullptr &&
           std::ranges::all_of(found->targets, [&](const core::MacroTarget& target) {
               return holds(rig, target.block, target.parameter);
           });
}

template <typename Make>
std::optional<core::Rig> RigEditor::rigAfter(Make make) const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const core::Rig* now = rigNow();
    if (song == nullptr || !shown_ || now == nullptr) {
        return std::nullopt;
    }
    try {
        const std::unique_ptr<core::Command> command = make(*song, shown_->track, shown_->rig);
        if (!command) {
            return *now; // nothing changes: the rig as it stands
        }
        core::Song after = *song;
        command->apply(after);
        const core::Rig* made = core::findRig(after.track(shown_->track).rigs(), shown_->rig);
        return made != nullptr ? std::optional<core::Rig>(*made) : std::nullopt;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void RigEditor::pickSnapshot(int slot) {
    const core::Rig* rig = rigNow();
    if (rig == nullptr || !shown_) {
        return;
    }
    std::optional<std::uint8_t> wanted;
    if (slot >= 0) {
        if (slot >= static_cast<int>(core::kMaxSnapshots) ||
            rig->snapshot(static_cast<std::uint8_t>(slot)) == nullptr) {
            return;
        }
        wanted = static_cast<std::uint8_t>(slot);
    }
    const Force force = forceNow();
    if (force.rig == nullptr) {
        return;
    }
    letAllGo(); // the knobs held were of what was shown
    pick_ = Pick{
        .slot = wanted, .shown = *shown_, .over = force.rig->id, .overSnapshot = force.snapshot};
    sync();
}

void RigEditor::back() {
    if (!pick_) {
        return;
    }
    letAllGo();
    pick_.reset();
    sync();
}

bool RigEditor::useFromHere() {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !pick_ || !shown_ || document_->caretMeasure() < 0) {
        return false;
    }
    const auto measure = static_cast<std::size_t>(document_->caretMeasure());
    std::unique_ptr<core::Command> command;
    try {
        command = core::changeRig(*song, shown_->track, measure, core::Fraction(0), shown_->rig,
                                  pick_->slot);
    } catch (const std::exception& refused) {
        document_->refuse(failureText(refused));
        return false;
    }
    // The change names what was heard: the audition has nothing left to say.
    const bool done = command && document_->executeEdit(std::move(command));
    if (done) {
        pick_.reset();
        sync();
    }
    return done;
}

bool RigEditor::storeSnapshot() {
    const core::Rig* rig = rigNow();
    if (rig == nullptr || !canStore()) {
        return false;
    }
    std::uint8_t slot = 0;
    while (slot < core::kMaxSnapshots && rig->snapshot(slot) != nullptr) {
        ++slot;
    }
    const QString name = tr("Snapshot %1").arg(slot + 1);
    if (!edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return core::storeRigSnapshot(song, at, of, slot, name.toStdString());
        })) {
        return false;
    }
    pickSnapshot(slot);
    return true;
}

void RigEditor::renameSnapshot(int slot, const QString& name) {
    const QString kept = name.trimmed();
    if (slot < 0 || kept.isEmpty()) {
        return;
    }
    // The name as the window shows it, entered unchanged, keeps the song's own.
    const core::Rig* rig = rigNow();
    const core::RigSnapshot* held =
        rig != nullptr ? rig->snapshot(static_cast<std::uint8_t>(slot)) : nullptr;
    if (held != nullptr && kept == shownRigText(held->name)) {
        return;
    }
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::storeRigSnapshot(song, at, of, static_cast<std::size_t>(slot),
                                      kept.toStdString());
    });
}

void RigEditor::storeOver(int slot) {
    if (slot < 0) {
        return;
    }
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::resetRigSnapshot(song, at, of, static_cast<std::size_t>(slot));
    });
}

void RigEditor::clearSnapshot(int slot) {
    if (slot < 0) {
        return;
    }
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::clearRigSnapshot(song, at, of, static_cast<std::size_t>(slot));
    });
}

void RigEditor::takeBackTouched() {
    if (touched_ && touchedHeld()) {
        takeBack(touchedKnob_, touchedWhich_);
    }
}

void RigEditor::giveTouchedToRig() {
    if (touched_ && touchedGives()) {
        giveToRig(touchedKnob_, touchedWhich_);
    }
}

void RigEditor::touchKnob(const QString& knob, int which) {
    if (touched_ && touchedKnob_ == knob && touchedWhich_ == which) {
        return;
    }
    touched_ = true;
    touchedKnob_ = knob;
    touchedWhich_ = which;
    emit marksChanged();
}

void RigEditor::takeBack(const QString& knob, int which) {
    if (!snapshot_ || which < 0) {
        return;
    }
    const std::uint8_t slot = *snapshot_;
    if (knob == QStringLiteral("macro")) {
        edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return core::setRigSnapshotMacro(song, at, of, slot, static_cast<std::size_t>(which),
                                             std::nullopt);
        });
        return;
    }
    if (!knob.isEmpty() || open() < 0) {
        return;
    }
    const core::RigBlockId block = openEffectId();
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::setRigSnapshotValue(song, at, of, slot, block, static_cast<std::size_t>(which),
                                         std::nullopt);
    });
}

void RigEditor::giveToRig(const QString& knob, int which) {
    if (!snapshot_ || which < 0 || !knob.isEmpty() || open() < 0) {
        return;
    }
    const std::uint8_t slot = *snapshot_;
    const core::RigBlockId block = openEffectId();
    edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::giveRigSnapshotValueToRig(song, at, of, slot, block,
                                               static_cast<std::size_t>(which));
    });
}

void RigEditor::lightRigMacro(int slot) {
    QVariantList lit;
    const core::Rig* rig = rigNow();
    const core::RigMacro* macro =
        rig != nullptr && slot >= 0 ? rig->macro(static_cast<std::uint8_t>(slot)) : nullptr;
    if (macro != nullptr && open() >= 0) {
        for (const core::MacroTarget& target : macro->targets) {
            if (target.block == openEffectId()) {
                lit.push_back(static_cast<int>(target.parameter));
            }
        }
    }
    setLit(std::move(lit));
}

// ---- The rig's macros and trim as knobs ------------------------------------------------

QString RigEditor::rigKnobText(const QString& knob, int /*which*/, double value) const {
    if (knob == QStringLiteral("macro")) {
        return QStringLiteral("%1%").arg(qRound(value * 100.0));
    }
    if (knob == QStringLiteral("trim")) {
        return QStringLiteral("%1 dB").arg(value, 0, 'f', 1);
    }
    return {};
}

bool RigEditor::previewRigKnob(const QString& knob, int which, double value) {
    const core::Rig* rig = rigNow();
    if (!document_ || !shown_ || rig == nullptr || std::isnan(value)) {
        return false;
    }
    const bool macro = knob == QStringLiteral("macro");
    if (!macro && knob != QStringLiteral("trim")) {
        return false;
    }
    if (macro && (which < 0 || rig->macro(static_cast<std::uint8_t>(which)) == nullptr)) {
        return false;
    }
    // A snapshot heard in place of the song's: held in the rig playback has
    // for the audition when it can hold what the knob moves, else the audition
    // asked for again with the value in the rig it is made of.
    if (!instead_.isEmpty() && audio_ && macro && !macroHolds(*rig, which)) {
        return hearInAudition(rigAfter([&](const core::Song& song, std::size_t at, core::RigId of) {
            return macro ? macroCommand(song, at, of, which, value)
                         : trimCommand(song, at, of, value);
        }));
    }
    const audio::RigKnob held = macro ? audio::RigKnob::ofMacro(shown_->track, shown_->rig,
                                                                static_cast<std::uint8_t>(which))
                                      : audio::RigKnob::ofTrim(shown_->track, shown_->rig);
    if (std::ranges::find(held_, held) == held_.end()) {
        held_.push_back(held);
    }
    document_->previewRig({.knob = held, .value = value});
    return true;
}

void RigEditor::endRigKnob(const QString& knob, int which) {
    if (!instead_.isEmpty() && audio_ && hearingAudition_ > 0) {
        restoreAudition();
        return;
    }
    if (!document_ || !shown_) {
        return;
    }
    const bool macro = knob == QStringLiteral("macro");
    const audio::RigKnob held = macro ? audio::RigKnob::ofMacro(shown_->track, shown_->rig,
                                                                static_cast<std::uint8_t>(which))
                                      : audio::RigKnob::ofTrim(shown_->track, shown_->rig);
    const auto at = std::ranges::find(held_, held);
    if (at == held_.end()) {
        return;
    }
    letGoInAudition();
    held_.erase(at);
    document_->previewRig({.knob = held});
}

void RigEditor::commitRigKnob(const QString& knob, int which, double value) {
    if (std::isnan(value)) {
        return;
    }
    // The edit first, then what was heard is over.
    if (knob == QStringLiteral("macro")) {
        edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return macroCommand(song, at, of, which, std::clamp(value, 0.0, 1.0));
        });
    } else if (knob == QStringLiteral("trim")) {
        edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return trimCommand(song, at, of,
                               std::clamp(value, -core::kMaxRigTrim, core::kMaxRigTrim));
        });
    } else {
        return;
    }
    endRigKnob(knob, which);
}

std::unique_ptr<core::Command> RigEditor::macroCommand(const core::Song& song, std::size_t track,
                                                       core::RigId rig, int slot,
                                                       double position) const {
    const core::Rig* held = core::findRig(song.track(track).rigs(), rig);
    const core::RigMacro* macro =
        held != nullptr && slot >= 0 ? held->macro(static_cast<std::uint8_t>(slot)) : nullptr;
    if (macro == nullptr) {
        throw std::out_of_range("the rig has no such macro");
    }
    if (snapshot_) {
        // The snapshot holds only what differs from the rig.
        return core::setRigSnapshotMacro(
            song, track, rig, *snapshot_, static_cast<std::size_t>(slot),
            position == macro->value ? std::nullopt : std::optional<double>(position));
    }
    return core::setRigMacro(song, track, rig, static_cast<std::size_t>(slot), macro->name,
                             position);
}

std::unique_ptr<core::Command> RigEditor::trimCommand(const core::Song& song, std::size_t track,
                                                      core::RigId rig, double decibels) const {
    return core::trimRig(song, track, rig, decibels);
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
    if (song == nullptr || !shown_ || givenUp_) {
        return false;
    }
    std::unique_ptr<core::Command> command;
    try {
        command = make(*song, shown_->track, shown_->rig);
    } catch (const std::exception& refused) {
        document_->refuse(failureText(refused));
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
    // The player's own default for the kind, when they made one: the block
    // starts from it, in the same step.
    const std::vector<double> start = ownStart(*made);
    const bool added = edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::addRigBlock(song, at, of, *made, before, nullptr, start);
    });
    if (added) {
        setCurrent(rowOfId(fresh));
    }
    return added;
}

bool RigEditor::chooseCabinet(int index) {
    const auto* rig = rigNow();
    if (!rig || index < 0 || static_cast<std::size_t>(index) >= core::builtinCabinets().size()) {
        return false;
    }
    return playBuiltin(static_cast<core::RigBlockId>(surfaceTarget(QStringLiteral("cabinet"))),
                       core::builtinCabinetAsset(static_cast<std::size_t>(index)),
                       StripSection::AfterAmp);
}

bool RigEditor::chooseCapture(int index) {
    const auto captures = core::builtinCaptures();
    const auto* rig = rigNow();
    if (!rig || index < 0 || static_cast<std::size_t>(index) >= captures.size()) {
        return false;
    }
    const auto& chosen = captures[static_cast<std::size_t>(index)];
    auto asset = core::builtinCaptureAsset(static_cast<std::size_t>(index));
    if (asset->missing()) {
        document_->refuse(tr("The file of %1 is not beside Ghostnote. Install Ghostnote again.")
                              .arg(QString::fromUtf8(chosen.title)));
        return false;
    }
    return playBuiltin(standIn(chosen.pedal), std::move(asset),
                       chosen.pedal ? StripSection::Amp : StripSection::Cabinet);
}

core::RigBlockId RigEditor::standIn(bool pedal) const {
    core::RigBlockId first = 0;
    for (const core::RigBlock& block : rigNow()->blocks) {
        const bool capture = block.effect.kind == core::EffectKind::Capture;
        const auto* played = capture && !block.files.empty()
                                 ? core::builtinCaptureOf(*block.files.front())
                                 : nullptr;
        if (capture ? pedal == (played != nullptr && played->pedal)
                    : !pedal && block.effect.kind == core::EffectKind::Amp) {
            if (static_cast<int>(block.id) == currentId()) {
                return block.id;
            }
            first = first == 0 ? block.id : first;
        }
    }
    return first;
}

int RigEditor::ampForCircuit() {
    if (rigNow() == nullptr) {
        return 0;
    }
    if (const int amp = surfaceTarget(QStringLiteral("amp")); amp != 0) {
        return amp;
    }
    if (const core::RigBlockId capture = standIn(false); capture != 0) {
        const bool changed = edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return core::changeRigBlockKind(song, at, of, capture, core::EffectKind::Amp);
        });
        return changed ? static_cast<int>(capture) : 0;
    }
    return add(QStringLiteral("amp"), static_cast<int>(StripSection::Amp)) ? currentId() : 0;
}

bool RigEditor::playBuiltin(core::RigBlockId id, std::shared_ptr<const core::Asset> asset,
                            StripSection before) {
    const auto* rig = rigNow();
    if (id == 0 && full()) {
        document_->refuse(tr("A rig holds %n blocks at most.", "", most()));
        return false;
    }
    const auto next = rig->nextBlock;
    const auto kind = asset->kind() == core::AssetKind::Capture ? core::EffectKind::Capture
                                                                : core::EffectKind::Cabinet;
    const auto held = std::ranges::find(rig->blocks, id, &core::RigBlock::id);
    const bool same = held != rig->blocks.end() && held->effect.kind == kind;
    const bool changed = edit([&](const core::Song& song, std::size_t track, core::RigId of) {
        if (id != 0) {
            return same ? core::setRigBlockFile(song, track, of, id, 0, asset)
                        : core::changeRigBlockKind(song, track, of, id, kind, asset);
        }
        const auto place = rigStrip(*rig).firstFrom(before);
        return core::addRigBlock(song, track, of, kind, place ? blockAt(*place) : std::nullopt,
                                 asset);
    });
    if (changed) {
        setCurrent(rowOfId(id != 0 ? id : next));
    }
    return changed;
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

bool RigEditor::layOut() {
    return edit([](const core::Song& song, std::size_t at, core::RigId of) {
        return core::layOutRig(song, at, of);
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

QVariantList RigEditor::blockCategories() {
    const QStringList titles = RigBoardModel::categoryNames();
    const QVariantList all = RigBoardModel::blockKinds();
    QVariantList categories;
    for (qsizetype c = 0; c < titles.size(); ++c) {
        QVariantList kinds;
        for (const QVariant& entry : all) {
            const QVariantMap kind = entry.toMap();
            if (kind.value(QStringLiteral("category")).toInt() == c) {
                kinds.push_back(
                    QVariantMap{{QStringLiteral("kind"), kind.value(QStringLiteral("kind"))},
                                {QStringLiteral("name"), kind.value(QStringLiteral("name"))}});
            }
        }
        categories.push_back(
            QVariantMap{{QStringLiteral("title"), titles[c]}, {QStringLiteral("kinds"), kinds}});
    }
    return categories;
}

// ---- The board's edits ---------------------------------------------------------------

namespace {

std::unique_ptr<core::Command> boardCommand(const core::Song& song, std::size_t track,
                                            core::RigId rig, const RigEditor::BoardEdit& edit) {
    using Kind = RigEditor::BoardEdit::Kind;
    switch (edit.kind) {
    case Kind::Insert:
        return edit.into ? core::insertRigBlockOnCable(song, track, rig, edit.effect, *edit.into,
                                                       edit.cable)
                         : core::appendRigBlock(song, track, rig, edit.effect);
    case Kind::MoveOnto:
        return edit.into ? core::moveRigBlockOntoCable(song, track, rig, edit.block, *edit.into,
                                                       edit.cable)
                         : core::moveRigBlock(song, track, rig, edit.block, std::nullopt);
    case Kind::Connect:
        return core::connectRigBlocks(song, track, rig, edit.into.value_or(0), edit.cable);
    case Kind::MoveCableEnd:
        return core::moveRigCableTarget(song, track, rig, edit.into.value_or(0), edit.cable,
                                        edit.to, edit.toPort);
    case Kind::RemoveCable:
        return core::removeRigCable(song, track, rig, edit.into.value_or(0), edit.cable);
    case Kind::AddPath:
        return core::addRigPath(song, track, rig, edit.block, edit.last);
    case Kind::Place:
        return core::placeRigBlock(song, track, rig, edit.block, edit.cell);
    case Kind::Remove:
        return core::removeRigBlock(song, track, rig, edit.block);
    }
    return nullptr;
}

// The input of block `block` of `rig` a new cable would enter: the first of a
// mix's inputs nothing enters yet, port 0 of a block that sums; none when a mix
// takes four already.
std::optional<std::uint8_t> freeInput(const core::Rig& rig, const RigBoard& board,
                                      std::size_t block) {
    const std::uint8_t inputs = board.nodes[RigBoard::nodeOfBlock(block)].inputs;
    if (inputs <= 1) {
        return std::uint8_t{0};
    }
    unsigned used = 0;
    for (const core::RigCable& cable : core::cablesInto(rig, block)) {
        used |= 1U << cable.toPort;
    }
    for (std::uint8_t port = 0; port < inputs; ++port) {
        if ((used & (1U << port)) == 0) {
            return port;
        }
    }
    return std::nullopt;
}

// The edit that puts a block of `kind` after block `row`: into the cable
// that leaves its first output (the input's for -1), or the one into the output.
RigEditor::BoardEdit insertAfter(const core::Rig& rig, core::EffectKind kind, int row) {
    RigEditor::BoardEdit edit{.kind = RigEditor::BoardEdit::Kind::Insert, .effect = kind};
    const RigBoard board = rigBoardLayout(rig, false);
    if (row >= static_cast<int>(board.blocks())) {
        return edit; // into the output's cable
    }
    const std::size_t node =
        row < 0 ? RigBoard::input() : RigBoard::nodeOfBlock(static_cast<std::size_t>(row));
    if (const std::optional<std::size_t> cable = board.firstCableFrom(node)) {
        const BoardCable& wire = board.cables[*cable];
        if (wire.to != board.output()) {
            edit.into = board.nodes[wire.to].id;
            edit.cable = wire.cable;
        }
    }
    return edit;
}

} // namespace

RigEditor::BoardVerdict RigEditor::checkBoardEdit(const BoardEdit& wanted) const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !shown_) {
        return {};
    }
    try {
        return {.changes = boardCommand(*song, shown_->track, shown_->rig, wanted) != nullptr,
                .why = {}};
    } catch (const std::exception& refused) {
        return {.changes = false, .why = failureText(refused)};
    }
}

QString RigEditor::refusalText(core::RigRefusal why) {
    using core::RigRefusal;
    switch (why) {
    case RigRefusal::MadeAtSource:
        return tr(
            "A block made from the notes stands at the rig's input, before every other block");
    case RigRefusal::OneOfAKind:
        return tr("A rig holds only one block of this kind");
    case RigRefusal::ReachesNoOutput:
        return tr("A block would be left reaching no output");
    case RigRefusal::TooManyPaths:
        return tr("A rig runs at most %1 paths side by side").arg(core::kMaxRigPaths);
    case RigRefusal::TooManyBlocks:
        return tr("A rig holds at most %1 blocks").arg(core::kMaxRigBlocks);
    case RigRefusal::NoIdentifier:
        return tr("This rig has no room left for new blocks");
    case RigRefusal::NoSuchCable:
        return tr("The block takes no such cable");
    case RigRefusal::LastCable:
        return tr("A block needs at least one cable in");
    case RigRefusal::Loop:
        return tr("That cable would make a loop: a block would feed itself");
    case RigRefusal::CableTaken:
        return tr("That cable is there already");
    case RigRefusal::NotBefore:
        return tr("A cable can only come from a block that stands before the one it enters");
    case RigRefusal::BoardCell:
        return tr("That place is too far from the board's corner");
    case RigRefusal::NoOutputPort:
        return tr("That block has no such output");
    case RigRefusal::NoInputPort:
        return tr("That block has no such input");
    case RigRefusal::PathOrder:
        return tr("A path goes beside blocks from the first to the last");
    case RigRefusal::PathRoom:
        return tr("A path needs a split and a mix, and the rig has no room for them");
    case RigRefusal::Other:
        break;
    }
    return tr("The rig would not hold together");
}

bool RigEditor::applyBoardEdit(const BoardEdit& wanted) {
    const core::Rig* rig = rigNow();
    const core::RigBlockId fresh = rig != nullptr ? rig->nextBlock : 0;
    const bool changed = this->edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return boardCommand(song, at, of, wanted);
    });
    if (changed && wanted.kind == BoardEdit::Kind::Insert) {
        setCurrent(rowOfId(fresh));
    }
    return changed;
}

bool RigEditor::addAfter(const QString& kind, int row) {
    const std::optional<core::EffectKind> made =
        core::parseName<core::EffectKind>(kind.toStdString());
    const core::Rig* rig = rigNow();
    if (!made || rig == nullptr) {
        return false;
    }
    if (full()) {
        document_->refuse(tr("A rig holds %n blocks at most.", "", most()));
        return false;
    }
    return applyBoardEdit(insertAfter(*rig, *made, row));
}

bool RigEditor::addAfterCurrent(const QString& kind) {
    return addAfter(kind, current() >= 0 ? current() : count());
}

QVariantList RigEditor::connectTargets() const {
    QVariantList targets;
    const core::Rig* rig = rigNow();
    const int row = current();
    if (rig == nullptr || row < 0 || static_cast<std::size_t>(row) >= rig->blocks.size()) {
        return targets;
    }
    const RigBoard board = rigBoardLayout(*rig, false);
    for (std::size_t b = 0; b < rig->blocks.size(); ++b) {
        if (b == static_cast<std::size_t>(row)) {
            continue;
        }
        const std::optional<std::uint8_t> port = freeInput(*rig, board, b);
        if (!port) {
            continue;
        }
        core::RigCable cable =
            core::RigCable::ofBlock(rig->blocks[static_cast<std::size_t>(row)].id);
        cable.toPort = *port;
        const BoardEdit edit{
            .kind = BoardEdit::Kind::Connect, .into = rig->blocks[b].id, .cable = cable};
        if (!checkBoardEdit(edit).changes) {
            continue;
        }
        targets.push_back(QVariantMap{
            {QStringLiteral("row"), static_cast<int>(b)},
            {QStringLiteral("id"), static_cast<int>(rig->blocks[b].id)},
            {QStringLiteral("name"),
             tr("%1 (%2)").arg(formatEffectName(rig->blocks[b].effect.kind)).arg(b + 1)},
            {QStringLiteral("port"), static_cast<int>(*port)},
        });
    }
    return targets;
}

bool RigEditor::connectCurrentTo(int row) {
    const core::Rig* rig = rigNow();
    const int from = current();
    if (rig == nullptr || from < 0 || row < 0 || row == from ||
        static_cast<std::size_t>(from) >= rig->blocks.size() ||
        static_cast<std::size_t>(row) >= rig->blocks.size()) {
        return false;
    }
    const RigBoard board = rigBoardLayout(*rig, false);
    const std::optional<std::uint8_t> port = freeInput(*rig, board, static_cast<std::size_t>(row));
    if (!port) {
        document_->refuse(tr("That block takes as many cables as it has inputs."));
        return false;
    }
    core::RigCable cable = core::RigCable::ofBlock(rig->blocks[static_cast<std::size_t>(from)].id);
    cable.toPort = *port;
    return applyBoardEdit({.kind = BoardEdit::Kind::Connect,
                           .into = rig->blocks[static_cast<std::size_t>(row)].id,
                           .cable = cable});
}

bool RigEditor::addPathAroundCurrent() {
    const std::optional<core::RigBlockId> block =
        current() >= 0 ? blockAt(static_cast<std::size_t>(current())) : std::nullopt;
    if (!block) {
        return false;
    }
    core::RigBlockId first = *block;
    core::RigBlockId last = *block;
    if (const int from = rangeFrom(); from >= 0) {
        first = *blockAt(static_cast<std::size_t>(from));
        last = *blockAt(static_cast<std::size_t>(rangeTo()));
    }
    const bool made =
        applyBoardEdit({.kind = BoardEdit::Kind::AddPath, .block = first, .last = last});
    if (made) {
        clearRange();
    }
    return made;
}

int RigEditor::rangeFrom() const noexcept {
    const int start = rangeStart_ != 0 ? rowOfId(rangeStart_) : -1;
    return start < 0 || current() < 0 || start == current() ? -1 : std::min(start, current());
}

int RigEditor::rangeTo() const noexcept {
    const int start = rangeStart_ != 0 ? rowOfId(rangeStart_) : -1;
    return start < 0 || current() < 0 || start == current() ? -1 : std::max(start, current());
}

bool RigEditor::extendTo(int row) {
    const std::optional<core::RigBlockId> target =
        row >= 0 ? blockAt(static_cast<std::size_t>(row)) : std::nullopt;
    if (!target) {
        return false;
    }
    if (rangeStart_ == 0 && current() >= 0) {
        if (const std::optional<core::RigBlockId> was =
                blockAt(static_cast<std::size_t>(current()))) {
            rangeStart_ = *was;
        }
    }
    extending_ = true;
    setCurrent(row);
    extending_ = false;
    emit rangeChanged();
    return true;
}

void RigEditor::clearRange() {
    if (rangeStart_ != 0) {
        rangeStart_ = 0;
        emit rangeChanged();
    }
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
    const core::Rig* wanted =
        core::findRig(song->track(track).rigs(), static_cast<core::RigId>(rig));
    const core::Rig* playing = inForceAt(
        song->track(track), static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
    if (wanted == nullptr || playing == nullptr) {
        return;
    }
    pinned_ = Shown{.track = track, .number = trackNumber(track_), .rig = wanted->id};
    pinnedOver_ = playing->id;
    sync();
}

bool RigEditor::loadBuiltin(const QString& name) {
    const std::optional<std::size_t> found = core::findBuiltinRig(name.toStdString());
    return found && addRig(core::builtinRigs()[*found].rig);
}

bool RigEditor::addRig(core::Rig rig) {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !ready_) {
        return false;
    }
    const auto track = static_cast<std::size_t>(track_);
    std::unique_ptr<core::Command> command;
    try {
        command = core::loadRig(*song, track, std::move(rig));
    } catch (const std::exception& refused) {
        document_->refuse(failureText(refused));
        return false;
    }
    if (!command || !document_->executeEdit(std::move(command))) {
        return false;
    }
    // The rig added is the track's last: shown, whatever plays at the caret.
    const core::Song* edited = document_->editedSong();
    if (edited != nullptr && track < edited->trackCount() && !edited->track(track).rigs().empty()) {
        const core::Track& held = edited->track(track);
        const core::Rig* playing =
            inForceAt(held, static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
        pinned_ =
            Shown{.track = track, .number = trackNumber(track_), .rig = held.rigs().back().id};
        pinnedOver_ = playing != nullptr ? playing->id : 0;
        sync();
    }
    return true;
}

std::size_t RigEditor::lanesLostBy(const core::Rig& rig) const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !shown_ || shown_->track >= song->trackCount()) {
        return 0;
    }
    try {
        return core::lanesLostByReplacing(*song, shown_->track, shown_->rig, rig);
    } catch (const std::exception&) {
        return 0;
    }
}

std::optional<std::size_t> RigEditor::chooseRig(core::Rig rig) {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !ready_) {
        return std::nullopt;
    }
    if (!shown_) {
        return addRig(std::move(rig)) ? std::optional<std::size_t>(0) : std::nullopt;
    }
    const Shown place = *shown_;
    std::size_t lost = 0;
    std::unique_ptr<core::Command> command;
    try {
        lost = core::lanesLostByReplacing(*song, place.track, place.rig, rig);
        command = core::replaceRig(*song, place.track, place.rig, std::move(rig));
    } catch (const std::exception& refused) {
        document_->refuse(failureText(refused));
        return std::nullopt;
    }
    if (!command) {
        return 0; // the rig is as it was: nothing to change
    }
    if (!document_->executeEdit(std::move(command))) {
        return std::nullopt;
    }
    // A block of the rig that comes may have the kind and the number of one of
    // the rig that goes, whose preset and other setting are not its own.
    const std::string gone = rigPlace(place).toStdString() + ':';
    std::erase_if(SongMemory::of(*document_).effects,
                  [&](const auto& kept) { return kept.first.starts_with(gone); });
    emit presetChanged();
    return lost;
}

QVariantMap RigEditor::chooseRigFile(const QString& path) {
    auto fail = [](const QString& why) {
        return QVariantMap{{QStringLiteral("ok"), false},
                           {QStringLiteral("message"), why},
                           {QStringLiteral("lanes"), 0}};
    };
    if (!ready_) {
        return fail(tr("Put the caret on a track first."));
    }
    // A url from a dialog or a drop, or a path.
    const QString local = path.startsWith(QLatin1String("file:")) ? QUrl(path).toLocalFile() : path;
    auto opened = io::openRigFile(files::pathFromUtf8(local.toUtf8().toStdString()));
    if (!opened) {
        return fail(tr("This file cannot be read as a rig."));
    }
    QString message;
    if (!opened->warnings.empty()) {
        message = tr("The file opened with warnings; the first: %1")
                      .arg(lossText(opened->warnings.front()));
    }
    const std::optional<std::size_t> lost = chooseRig(std::move(opened->rig));
    if (!lost) {
        return fail(tr("The song did not take this rig."));
    }
    announceChange(*lost, message);
    return QVariantMap{{QStringLiteral("ok"), true},
                       {QStringLiteral("message"), message},
                       {QStringLiteral("lanes"), static_cast<int>(*lost)}};
}

void RigEditor::clearNotice() {
    noticeTimer_.stop();
    if (!notice_.isEmpty()) {
        notice_.clear();
        emit noticeChanged();
    }
}

void RigEditor::announceChange(std::size_t lanes, const QString& message) {
    QStringList parts;
    if (lanes == 1) {
        parts << tr("One automation lane of the old rig went with the change.");
    } else if (lanes > 1) {
        parts << tr("%1 automation lanes of the old rig went with the change.").arg(lanes);
    }
    if (!message.isEmpty()) {
        parts << message;
    }
    const QString text = parts.join(QLatin1Char(' '));
    if (text.isEmpty()) {
        clearNotice();
        return;
    }
    notice_ = text;
    emit noticeChanged();
    noticeTimer_.start();
}

std::optional<core::Rig> RigEditor::shownRig() const {
    const core::Rig* rig = rigNow();
    return rig != nullptr ? std::optional<core::Rig>(*rig) : std::nullopt;
}

void RigEditor::setBrowsing(bool on) {
    on = on && ready_;
    if (browsing_ == on && (on || !saving_)) {
        return;
    }
    if (on) {
        setDirect(false);
    }
    browsing_ = on;
    if (!on) {
        saving_ = false;
    }
    emit browsingChanged();
}

void RigEditor::browse(bool save) {
    if (!ready_) {
        return;
    }
    setDirect(false);
    saving_ = save && shown_.has_value();
    browsing_ = true;
    emit browsingChanged();
}

// ---- What the frame reads and writes of a block (EffectEditor) ---------------------------

const core::Effect* RigEditor::effectWithId(core::EffectId id) const {
    // As the snapshot shown has it: what a card and a knob show is what is
    // heard.
    const core::Rig* rig = viewNow();
    const core::RigBlock* block = rig != nullptr && id != 0 ? rig->find(id) : nullptr;
    return block != nullptr ? &block->effect : nullptr;
}

std::unique_ptr<core::Command> RigEditor::valueCommand(const core::Song& song, std::size_t track,
                                                       core::RigId rig, core::EffectId id,
                                                       std::size_t parameter, double value) const {
    if (const core::Rig* held = core::findRig(song.track(track).rigs(), rig)) {
        // A macro's range holds it: turning the parameter would move nothing.
        if (const core::MacroDriver driver = core::macroDriving(*held, id, parameter);
            driver.macro != nullptr) {
            throw std::invalid_argument(tr("Macro %1 moves this: turn the macro.")
                                            .arg(driver.macro->slot + 1)
                                            .toStdString());
        }
    }
    const core::ParameterValue one{.parameter = parameter, .value = value};
    if (snapshot_) {
        // Into the snapshot shown; what a snapshot cannot hold goes to the rig.
        return core::setRigSnapshotValues(song, track, rig, *snapshot_, id, std::span(&one, 1));
    }
    return core::setRigBlockParameters(song, track, rig, id, std::span(&one, 1));
}

bool RigEditor::writeValue(core::EffectId id, std::size_t parameter, double value) {
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return valueCommand(song, at, of, id, parameter, value);
    });
}

bool RigEditor::writeBypass(core::EffectId id, bool bypassed) {
    const core::Rig* rig = rigNow();
    const core::RigBlock* block = rig != nullptr ? rig->find(id) : nullptr;
    if (snapshot_ && block != nullptr && core::rigBlockSwitches(block->effect.kind)) {
        // The snapshot's own switch, none when it is the rig's.
        const std::uint8_t slot = *snapshot_;
        const std::optional<bool> own =
            bypassed == block->effect.bypassed ? std::nullopt : std::optional<bool>(bypassed);
        return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return core::setRigSnapshotSwitch(song, at, of, slot, id, own);
        });
    }
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::bypassRigBlock(song, at, of, id, bypassed);
    });
}

bool RigEditor::writeReset(core::EffectId id, std::span<const std::size_t> places,
                           std::span<const double> to) {
    const core::Rig* rig = rigNow();
    const core::RigBlock* block = rig != nullptr ? rig->find(id) : nullptr;
    if (snapshot_ && block != nullptr) {
        // Each value the snapshot shows put back to its default (the player's
        // own for the kind, when `to` is it) in the snapshot; what a macro
        // drives stays with the macro.
        const std::span<const core::EffectParameter> parameters =
            core::effectParameters(block->effect.kind);
        std::vector<core::ParameterValue> defaults;
        const auto add = [&](std::size_t p) {
            if (p < parameters.size() && core::macroDriving(*rig, id, p).macro == nullptr) {
                defaults.push_back({.parameter = p,
                                    .value = to.size() == parameters.size()
                                                 ? core::clampParameterValue(parameters[p], to[p])
                                                 : parameters[p].initial});
            }
        };
        if (places.empty()) {
            for (std::size_t p = 0; p < parameters.size(); ++p) {
                add(p);
            }
        } else {
            for (const std::size_t p : places) {
                add(p);
            }
        }
        const std::uint8_t slot = *snapshot_;
        return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return core::setRigSnapshotValues(song, at, of, slot, id, defaults);
        });
    }
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::resetRigBlock(song, at, of, id, places, to);
    });
}

bool RigEditor::writeMacro(core::EffectId id, std::size_t macro, double position) {
    const core::Effect* effect = effectWithId(id);
    if (snapshot_ && effect != nullptr) {
        const std::span<const core::Macro> table = core::effectMacros(effect->kind);
        if (macro >= table.size()) {
            return false;
        }
        const core::Rig* rig = rigNow();
        const core::MacroValues set = core::macroValues(*effect, table[macro], position);
        std::vector<core::ParameterValue> values;
        for (const core::ParameterValue& one : set.span()) {
            if (rig == nullptr || core::macroDriving(*rig, id, one.parameter).macro == nullptr) {
                values.push_back(one);
            }
        }
        const std::uint8_t slot = *snapshot_;
        return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return core::setRigSnapshotValues(song, at, of, slot, id, values);
        });
    }
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::setRigBlockMacro(song, at, of, id, macro, position);
    });
}

std::unique_ptr<core::Command>
RigEditor::valuesCommand(const core::Song& song, std::size_t track, core::RigId rig,
                         core::EffectId id, std::span<const core::ParameterValue> values,
                         std::string_view name) const {
    const core::Rig* held = core::findRig(song.track(track).rigs(), rig);
    if (held == nullptr) {
        return nullptr;
    }
    // What a macro drives stays with the macro, as it does for a knob.
    std::vector<core::ParameterValue> free;
    for (const core::ParameterValue& one : values) {
        if (core::macroDriving(*held, id, one.parameter).macro == nullptr) {
            free.push_back(one);
        }
    }
    if (free.empty()) {
        return nullptr;
    }
    if (snapshot_) {
        // Into the snapshot shown, as a knob's value is.
        return core::setRigSnapshotValues(song, track, rig, *snapshot_, id, free);
    }
    return core::setRigBlockParameters(song, track, rig, id, free, name);
}

std::unique_ptr<core::Command> RigEditor::settingCommand(const core::Song& song, std::size_t track,
                                                         core::RigId rig, core::EffectId id,
                                                         const EffectSetting& setting,
                                                         std::string_view name) const {
    std::vector<core::ParameterValue> values;
    values.reserve(setting.values.size());
    for (std::size_t p = 0; p < setting.values.size(); ++p) {
        values.push_back({.parameter = p, .value = setting.values[p]});
    }
    // One after another in a copy, whose rigs are the one step.
    core::Song after = song;
    const auto take = [&after](const std::unique_ptr<core::Command>& step) {
        if (step) {
            step->apply(after);
        }
    };
    take(valuesCommand(after, track, rig, id, values, name));
    for (const auto& [slot, position] : setting.macros) {
        const core::Rig* held = core::findRig(after.track(track).rigs(), rig);
        if (held != nullptr && held->macro(static_cast<std::uint8_t>(slot)) != nullptr) {
            take(macroCommand(after, track, rig, slot, position));
        }
    }
    if (setting.circuit) {
        take(core::setRigBlockCircuit(after, track, rig, id, *setting.circuit));
    }
    if (after.track(track).rigs() == song.track(track).rigs()) {
        return nullptr;
    }
    return std::make_unique<core::SetRigs>(track, after.track(track).rigs(), std::string(name));
}

bool RigEditor::writeValues(core::EffectId id, std::span<const core::ParameterValue> values,
                            std::string_view name) {
    const core::Effect* effect = effectWithId(id);
    if (name == core::edit_names::kApplyPreset && effect != nullptr &&
        effect->kind == core::EffectKind::Amp) {
        EffectSetting setting{.values = effect->values, .macros = {}, .circuit = {}};
        for (const core::ParameterValue& one : values) {
            setting.values[one.parameter] = one.value;
        }
        // One of Ghostnote's is a circuit too; the player's keeps the one the amp has.
        const auto presets = core::effectPresets(core::EffectKind::Amp);
        const auto found = std::ranges::find_if(presets, [&setting](const auto& preset) {
            return std::ranges::all_of(preset.values, [&setting](const core::ParameterValue& set) {
                return setting.values[set.parameter] == set.value;
            });
        });
        if (found != presets.end()) {
            setting.circuit = static_cast<std::size_t>(found - presets.begin());
        }
        return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return settingCommand(song, at, of, id, setting, name);
        });
    }
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return valuesCommand(song, at, of, id, values, name);
    });
}

EffectSetting RigEditor::openSetting() const {
    EffectSetting setting = EffectEditor::openSetting();
    const auto open = static_cast<core::RigBlockId>(openId());
    if (const core::Rig* rig = rigNow()) {
        for (const core::RigMacro& macro : rig->macros) {
            if (std::ranges::contains(macro.targets, open, &core::MacroTarget::block)) {
                setting.macros.emplace_back(
                    macro.slot,
                    core::rigMacroValue(*rig, macro, core::RigMoment{.snapshot = snapshot_}));
            }
        }
        if (const core::RigBlock* block = rig->find(open)) {
            setting.circuit = block->circuit;
        }
    }
    return setting;
}

bool RigEditor::writeOpenSetting(const EffectSetting& setting) {
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return settingCommand(song, at, of, static_cast<core::EffectId>(openId()), setting,
                              core::edit_names::kChangeEffect);
    });
}

QString RigEditor::rigPlace(const Shown& place) const {
    return QStringLiteral("rig:%1:%2")
        .arg(trackNumber(static_cast<int>(place.track)))
        .arg(place.rig);
}

QString RigEditor::presetPlace() const {
    if (!shown_) {
        return {};
    }
    QString place = rigPlace(*shown_);
    if (snapshot_) {
        place += QStringLiteral(":%1").arg(static_cast<int>(*snapshot_));
    }
    return place;
}

bool RigEditor::hearValue(core::EffectId id, std::size_t parameter, double value) {
    if (!document_ || !shown_) {
        return false;
    }
    const core::Rig* rig = rigNow();
    if (rig != nullptr && core::macroDriving(*rig, id, parameter).macro != nullptr) {
        return false; // the macro moves it: turning it changes nothing
    }
    // A snapshot heard in place of the song's: a value playback can hold is
    // held in the rig it has for the audition, as on the song's own rig; the
    // others ask for the audition again with the value in the rig it is made of.
    if (!instead_.isEmpty() && audio_ && !(rig != nullptr && holds(*rig, id, parameter))) {
        return hearInAudition(rigAfter([&](const core::Song& song, std::size_t at, core::RigId of) {
            return valueCommand(song, at, of, id, parameter, value);
        }));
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
    // edit, when there was one, has been made by now. What was asked of the
    // audition ends with the song's edit, or asks for the rig as it stands.
    if (!instead_.isEmpty() && audio_ && hearingAudition_ > 0) {
        restoreAudition();
        return;
    }
    if (!document_ || !shown_) {
        return;
    }
    const audio::RigKnob knob = audio::RigKnob::ofBlock(shown_->track, shown_->rig, id, parameter);
    const auto held = std::ranges::find(held_, knob);
    if (held == held_.end()) {
        return;
    }
    letGoInAudition();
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
    return document_ ? document_->valueReading() : core::ValueReading{};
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
                throw std::invalid_argument(
                    std::format("an eq holds at most {} bands", EqP::kBands));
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
        document_->refuse(failureText(refused));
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
    if (snapshot_) {
        // Into the snapshot shown, as a knob's value is.
        const std::uint8_t slot = *snapshot_;
        return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
            return core::setRigSnapshotValues(song, at, of, slot, block, changed);
        });
    }
    return edit([&](const core::Song& song, std::size_t at, core::RigId of) {
        return core::setRigBlockParameters(song, at, of, block, changed, name);
    });
}

// ---- The view kept ---------------------------------------------------------------------

QString RigEditor::view() const {
    if (freeView_) {
        return QStringLiteral("free:%1").arg(openId());
    }
    if (board_) {
        return QStringLiteral("board:%1").arg(openId());
    }
    return openId() == 0 ? QString() : QStringLiteral("quick:%1").arg(openId());
}

void RigEditor::setView(const QString& view) {
    const qsizetype colon = view.lastIndexOf(QLatin1Char(':'));
    bool number = false;
    const uint id = colon > 0 ? view.mid(colon + 1).toUInt(&number) : 0U;
    if (colon > 0 && view.startsWith(QLatin1String("free"))) {
        setFreeView(true);
    } else {
        setBoard(colon > 0 && view.startsWith(QLatin1String("board")));
    }
    setOpenId(number && id > 0 ? static_cast<int>(id) : 0);
}

void RigEditor::setFreeView(bool free) {
    if (freeView_ != free) {
        freeView_ = free;
        board_ = false;
        emit boardChanged();
        emit viewChanged();
    }
}

void RigEditor::setBoard(bool board) {
    if (!freeView_ && board_ == board) {
        return;
    }
    freeView_ = false;
    board_ = board;
    emit boardChanged();
    emit viewChanged();
}

} // namespace ghostnote::app
