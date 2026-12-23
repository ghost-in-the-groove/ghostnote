// SPDX-License-Identifier: AGPL-3.0-or-later
#include "pedal_controller.hpp"

#include <ghostnote/audio/midi_input.hpp>
#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_view.hpp"
#include <QMetaMethod>
#include <QSettings>
#include <QString>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
using ghostnote::app::ScoreDocument;
using ghostnote::app::shownRigText;

namespace {

const QString kInputKey = QStringLiteral("pedal/input");

QString triggerKey(audio::PedalAction action) {
    return QStringLiteral("pedal/") + QString::fromUtf8(audio::pedalActionName(action));
}

QString macroKey(std::size_t slot) {
    return QStringLiteral("pedal/macro") + QString::number(slot);
}

const QString kMacroLearning = QStringLiteral("macro:");

std::optional<audio::PedalAction> actionNamed(const QString& name) {
    return audio::pedalActionNamed(name.toStdString());
}

} // namespace

PedalController::PedalController(QObject* parent) : QObject(parent) {
    poll_.setInterval(kPollMilliseconds);
    connect(&poll_, &QTimer::timeout, this, &PedalController::poll);
}

PedalController::~PedalController() {
    letAllGo();
}

void PedalController::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        letAllGo();
        const std::unique_ptr<QSettings> kept = openSettings();
        const QSettings& settings = *kept;
        for (const audio::PedalAction action : audio::kPedalActions) {
            const auto trigger = audio::PedalTrigger::parse(
                settings.value(triggerKey(action)).toString().toStdString());
            if (trigger) {
                map_.bind(action, *trigger);
            } else {
                map_.unbind(action);
            }
        }
        for (std::size_t slot = 0; slot < kMacros; ++slot) {
            const auto macro =
                audio::PedalMacro::parse(settings.value(macroKey(slot)).toString().toStdString());
            if (macro) {
                map_.bindMacro(static_cast<std::uint8_t>(slot), *macro);
            } else {
                map_.unbindMacro(static_cast<std::uint8_t>(slot));
            }
        }
        emit triggersChanged();
        rangesChanged();
        emit macrosChanged();
        setInput(settings.value(kInputKey).toString());
    }
    emit rememberChanged();
}

void PedalController::setInput(const QString& id) {
    if (id == input_ && (id.isEmpty() || listening())) {
        return;
    }
    input_ = id;
    open();
    save();
    emit inputChanged();
}

bool PedalController::listening() const {
    return port_ != nullptr && port_->isOpen();
}

QString PedalController::inputName() const {
    return listening() ? QString::fromStdString(port_->name()) : QString();
}

QVariantMap PedalController::triggers() const {
    QVariantMap out;
    for (const audio::PedalAction action : audio::kPedalActions) {
        const auto trigger = map_.trigger(action);
        out.insert(QString::fromUtf8(audio::pedalActionName(action)),
                   trigger ? QString::fromStdString(trigger->toString()) : QString());
    }
    return out;
}

void PedalController::refreshInputs() {
    inputs_.clear();
    for (const audio::MidiInputInfo& info : audio::listMidiInputs()) {
        inputs_.append(QVariantMap{{QStringLiteral("name"), QString::fromStdString(info.name)},
                                   {QStringLiteral("id"), QString::fromStdString(info.id)}});
    }
    emit inputsChanged();
    // The input chosen, plugged in since it failed to open.
    if (!input_.isEmpty() && !listening()) {
        open();
        emit inputChanged();
    }
}

void PedalController::learn(const QString& action) {
    if (!actionNamed(action) || action == learning_) {
        return;
    }
    learning_ = action;
    emit learningChanged();
}

void PedalController::cancelLearning() {
    if (learning_.isEmpty()) {
        return;
    }
    learning_.clear();
    emit learningChanged();
}

void PedalController::clear(const QString& action) {
    const auto named = actionNamed(action);
    if (!named || !map_.trigger(*named)) {
        return;
    }
    map_.unbind(*named);
    save();
    emit triggersChanged();
}

void PedalController::learnMacro(int slot) {
    const QString learning = kMacroLearning + QString::number(slot);
    if (slot < 0 || static_cast<std::size_t>(slot) >= kMacros || learning == learning_) {
        return;
    }
    learning_ = learning;
    emit learningChanged();
}

void PedalController::clearMacro(int slot) {
    if (slot < 0 || static_cast<std::size_t>(slot) >= kMacros ||
        !map_.macro(static_cast<std::uint8_t>(slot))) {
        return;
    }
    map_.unbindMacro(static_cast<std::uint8_t>(slot));
    letGo(static_cast<std::size_t>(slot));
    save();
    rangesChanged();
    emit macrosChanged();
    emit macroValuesChanged();
}

void PedalController::setMacroRange(int slot, int heel, int toe) {
    if (slot < 0 || static_cast<std::size_t>(slot) >= kMacros ||
        !map_.macro(static_cast<std::uint8_t>(slot))) {
        return;
    }
    map_.setMacroRange(static_cast<std::uint8_t>(slot),
                       static_cast<std::uint8_t>(std::clamp(heel, 0, 100)),
                       static_cast<std::uint8_t>(std::clamp(toe, 0, 100)));
    save();
    rangesChanged();
}

int PedalController::macroHeel(int slot) const {
    const auto macro = slot < 0 ? std::nullopt : map_.macro(static_cast<std::uint8_t>(slot));
    return macro ? macro->heel : 0;
}

int PedalController::macroToe(int slot) const {
    const auto macro = slot < 0 ? std::nullopt : map_.macro(static_cast<std::uint8_t>(slot));
    return macro ? macro->toe : 100;
}

void PedalController::rangesChanged() {
    ++rangeVersion_;
    emit macroRangesChanged();
}

bool PedalController::holds(int slot) const noexcept {
    return slot >= 0 && static_cast<std::size_t>(slot) < kMacros &&
           held_[static_cast<std::size_t>(slot)].active;
}

void PedalController::receive(const audio::MidiMessage& message) {
    accept(message);
    flush();
}

void PedalController::receive(std::span<const audio::MidiMessage> messages) {
    for (const audio::MidiMessage& message : messages) {
        accept(message);
    }
    flush();
}

std::unique_ptr<QSettings> PedalController::openSettings() const {
    return settingsFile_.isEmpty()
               ? std::make_unique<QSettings>()
               : std::make_unique<QSettings>(settingsFile_, QSettings::IniFormat);
}

void PedalController::accept(const audio::MidiMessage& message) {
    if (learning_.startsWith(kMacroLearning)) {
        const auto source = audio::sourceOf(message);
        if (!source) {
            return; // a note, a program: not a pedal's movement
        }
        const auto slot = static_cast<std::uint8_t>(learning_.mid(kMacroLearning.size()).toInt());
        // Kept range: learning again changes the controller, not the range.
        audio::PedalMacro macro = map_.macro(slot).value_or(audio::PedalMacro{});
        macro.source = *source;
        letGo(slot); // what moved it held it at the pedal's last value
        map_.bindMacro(slot, macro);
        // What the source moved or pressed before is not this slot's now.
        recheck(true);
        learning_.clear();
        save();
        emit triggersChanged();
        rangesChanged();
        emit macrosChanged();
        emit learningChanged();
        return;
    }
    if (!learning_.isEmpty()) {
        const auto trigger = audio::pressOf(message);
        const auto action = actionNamed(learning_);
        if (!trigger || !action) {
            return; // a release, or a message that presses nothing
        }
        map_.bind(*action, *trigger);
        // The press learned is not one the map has seen go up: let it count
        // as down, so that holding the pedal asks for nothing now.
        (void)map_.take(message);
        learning_.clear();
        recheck(true); // the controller may have moved a macro
        save();
        emit triggersChanged();
        emit learningChanged();
        return;
    }
    if (const auto move = map_.move(message)) {
        pending_[move->slot] = move->value;
        pendingSlots_ = static_cast<std::uint8_t>(pendingSlots_ | (1U << move->slot));
        return;
    }
    if (const auto action = map_.take(message)) {
        emit pressed(QString::fromUtf8(audio::pedalActionName(*action)));
    }
}

void PedalController::poll() {
    if (!listening()) {
        poll_.stop();
        letAllGo();
        return;
    }
    std::array<audio::MidiMessage, 32> batch{};
    std::size_t count = 0;
    while ((count = port_->read(batch)) > 0) {
        for (std::size_t i = 0; i < count; ++i) {
            accept(batch[i]);
        }
    }
    flush(); // one change a macro for all that was read
}

// ---- A macro moved by the pedal ---------------------------------------------

PedalController::Place PedalController::placeNow() const {
    Place place;
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        return place;
    }
    const int caret = document_->caretTrack();
    if (caret < 0 || static_cast<std::size_t>(caret) >= song->trackCount()) {
        return place;
    }
    place.track = static_cast<std::size_t>(caret);
    const core::Track& track = song->track(place.track);
    place.rig =
        core::rigInForceAt(track.rigs(), track.rigChanges(),
                           static_cast<std::size_t>(std::max(0, document_->caretMeasure())));
    place.why = place.rig == nullptr ? Why::NoRig : auditioning_ ? Why::Audition : Why::None;
    return place;
}

PedalController::Reach PedalController::reachOf(std::size_t slot) const {
    const Place place = placeNow();
    Reach reach;
    reach.why = place.why;
    if (place.rig == nullptr) {
        return reach;
    }
    reach.macro = place.rig->macro(static_cast<std::uint8_t>(slot));
    reach.knob =
        audio::RigKnob::ofMacro(place.track, place.rig->id, static_cast<std::uint8_t>(slot));
    if (reach.macro == nullptr && place.why == Why::None) {
        reach.why = Why::NoMacro;
    }
    return reach;
}

QString PedalController::problemText(Why why) {
    switch (why) {
    case Why::None:
        break;
    case Why::NoSong:
        return tr("Open a song to move the macros of its rigs.");
    case Why::NoRig:
        return tr("The track at the caret has no rig, so it has no macro to move.");
    case Why::Audition:
        return tr("A rig is being auditioned: the pedal moves nothing until that ends.");
    case Why::NoMacro:
        return tr("The rig at the caret has no macro in this place.");
    }
    return {};
}

void PedalController::flush() {
    if (pendingSlots_ == 0) {
        return;
    }
    const std::uint8_t waiting = std::exchange(pendingSlots_, 0);
    for (std::size_t slot = 0; slot < kMacros; ++slot) {
        if ((waiting & (1U << slot)) == 0) {
            continue;
        }
        const double value = pending_[slot];
        last_[slot] = value;
        const Reach reach = reachOf(slot);
        if (reach.why == Why::None) {
            if (held_[slot].active && held_[slot].knob != reach.knob) {
                letGo(slot); // the caret moved on: the old rig's macro goes back
            }
            hold(slot, value, reach.knob);
        } else {
            letGo(slot);
        }
    }
    emit macroValuesChanged(); // the bars, and which of them the pedal holds
}

void PedalController::hold(std::size_t slot, double value, const audio::RigKnob& knob) {
    Held& held = held_[slot];
    if (held.active && held.value == value) {
        return; // the document has it
    }
    held = {.knob = knob, .value = value, .active = true};
    if (document_) {
        ScoreDocument::RigPreview preview;
        preview.knob = knob;
        preview.value = value;
        sending_ = true;
        document_->previewRig(preview);
        sending_ = false;
    }
}

void PedalController::letGo(std::size_t slot) {
    Held& held = held_[slot];
    if (!held.active) {
        return;
    }
    held.active = false;
    if (document_) {
        ScoreDocument::RigPreview preview;
        preview.knob = held.knob;
        sending_ = true;
        document_->previewRig(preview);
        sending_ = false;
    }
}

void PedalController::letAllGo() {
    bool any = false;
    for (std::size_t slot = 0; slot < kMacros; ++slot) {
        any = any || held_[slot].active;
        letGo(slot);
    }
    pendingSlots_ = 0;
    if (any) {
        emit macroValuesChanged();
    }
}

void PedalController::recheck(bool force) {
    // With nothing held, nothing learned and no dialog reading, the caret and
    // the edits are none of its business.
    const auto reading = [this](auto signal) {
        return isSignalConnected(QMetaMethod::fromSignal(signal));
    };
    if (heldSlots() == 0 && !map_.movesMacros() && !reading(&PedalController::macrosChanged) &&
        !reading(&PedalController::macroValuesChanged)) {
        return;
    }
    bool flipped = false;
    for (std::size_t slot = 0; slot < kMacros; ++slot) {
        if (!held_[slot].active) {
            continue;
        }
        const Reach reach = reachOf(slot);
        if (reach.why != Why::None || reach.knob != held_[slot].knob ||
            !map_.macro(static_cast<std::uint8_t>(slot))) {
            letGo(slot);
            flipped = true;
        }
    }
    // The dialog's lines read the rig at the caret: say it only to a reader,
    // and when what they say changed (the caret moves along a stretch of the
    // same rig all through playback).
    const Place place = placeNow();
    const Shown now{.why = place.why,
                    .track = place.track,
                    .rig = place.rig != nullptr ? place.rig->id : core::RigId{0}};
    const bool moved = now.why != shown_.why || now.track != shown_.track || now.rig != shown_.rig;
    shown_ = now;
    if ((force || moved) &&
        isSignalConnected(QMetaMethod::fromSignal(&PedalController::macrosChanged))) {
        emit macrosChanged();
    }
    if (flipped ||
        isSignalConnected(QMetaMethod::fromSignal(&PedalController::macroValuesChanged))) {
        emit macroValuesChanged();
    }
}

void PedalController::handTurned() {
    if (sending_ || !document_) {
        return;
    }
    const ScoreDocument::RigPreview& turned = document_->rigPreview();
    bool taken = false;
    for (Held& held : held_) {
        if (held.active && held.knob == turned.knob) {
            held.active = false; // the hand holds it, or let it go: not ours now
            taken = true;
        }
    }
    if (taken) {
        emit macroValuesChanged();
    }
}

void PedalController::setDocument(ScoreDocument* document) {
    if (document == document_.data()) {
        return;
    }
    letAllGo();
    if (document_) {
        disconnect(document_.data(), nullptr, this, nullptr);
    }
    document_ = document;
    if (document != nullptr) {
        connect(document, &ScoreDocument::caretChanged, this, [this] { recheck(false); });
        connect(document, &ScoreDocument::songChanged, this, [this] { recheck(true); });
        connect(document, &ScoreDocument::songReplaced, this, [this] {
            letAllGo(); // another song: nothing of the last one is held
            recheck(true);
        });
        connect(document, &ScoreDocument::rigPreviewed, this, &PedalController::handTurned);
    }
    emit documentChanged();
    emit macrosChanged();
    emit macroValuesChanged();
}

void PedalController::setAuditioning(bool auditioning) {
    if (auditioning == auditioning_) {
        return;
    }
    auditioning_ = auditioning;
    if (auditioning_) {
        letAllGo(); // playback lets the audited track's knobs go as it starts
    }
    emit auditioningChanged();
    emit macrosChanged();
}

QVariantList PedalController::macros() const {
    QVariantList list;
    for (std::size_t slot = 0; slot < kMacros; ++slot) {
        const auto macro = map_.macro(static_cast<std::uint8_t>(slot));
        const Reach reach = reachOf(slot);
        if (reach.macro == nullptr && !macro) {
            continue;
        }
        list.append(QVariantMap{
            {QStringLiteral("slot"), static_cast<int>(slot)},
            {QStringLiteral("name"),
             reach.macro != nullptr ? shownRigText(reach.macro->name) : QString()},
            {QStringLiteral("controller"),
             macro ? QString::fromStdString(macro->source.toString()) : QString()},
            {QStringLiteral("heel"), macro ? macro->heel : 0},
            {QStringLiteral("toe"), macro ? macro->toe : 100},
            {QStringLiteral("inverted"), macro && macro->inverted()},
            {QStringLiteral("held"), held_[slot].active},
            {QStringLiteral("problem"),
             // Only a slot with a controller can be said to move nothing.
             macro && reach.why == Why::NoMacro ? problemText(reach.why) : QString()},
        });
    }
    return list;
}

int PedalController::heldSlots() const noexcept {
    int mask = 0;
    for (std::size_t slot = 0; slot < kMacros; ++slot) {
        mask |= held_[slot].active ? (1 << slot) : 0;
    }
    return mask;
}

QVariantList PedalController::macroValues() const {
    const Place place = placeNow();
    QVariantList list;
    for (std::size_t slot = 0; slot < kMacros; ++slot) {
        const core::RigMacro* macro =
            place.rig != nullptr ? place.rig->macro(static_cast<std::uint8_t>(slot)) : nullptr;
        list.append(held_[slot].active ? last_[slot] : macro != nullptr ? macro->value : 0.0);
    }
    return list;
}

QString PedalController::macroProblem() const {
    const Place place = placeNow();
    return place.why == Why::None ? QString() : problemText(place.why);
}

void PedalController::open() {
    letAllGo(); // the input that closes held what it moved
    errorMessage_.clear();
    if (input_.isEmpty()) {
        if (port_) {
            port_->close();
        }
        poll_.stop();
        return;
    }
    if (!port_) {
        port_ = std::make_unique<audio::MidiInputPort>();
    }
    if (auto opened = port_->open(input_.toStdString()); !opened) {
        errorMessage_ = tr("The MIDI input is not connected.");
        poll_.stop();
        return;
    }
    poll_.start();
}

void PedalController::save() const {
    if (!remember_) {
        return;
    }
    const std::unique_ptr<QSettings> kept = openSettings();
    QSettings& settings = *kept;
    settings.setValue(kInputKey, input_);
    for (const audio::PedalAction action : audio::kPedalActions) {
        const auto trigger = map_.trigger(action);
        if (trigger) {
            settings.setValue(triggerKey(action), QString::fromStdString(trigger->toString()));
        } else {
            settings.remove(triggerKey(action));
        }
    }
    for (std::size_t slot = 0; slot < kMacros; ++slot) {
        const auto macro = map_.macro(static_cast<std::uint8_t>(slot));
        if (macro) {
            settings.setValue(macroKey(slot), QString::fromStdString(macro->toString()));
        } else {
            settings.remove(macroKey(slot));
        }
    }
}
