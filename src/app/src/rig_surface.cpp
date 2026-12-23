// SPDX-License-Identifier: AGPL-3.0-or-later
// The free rig draws the same blocks as the board. Only a drop on a wire edits
// their signal order. Moving an enclosure in empty space is a view operation.
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>

#include "effect_view.hpp"
#include "mix_lane.hpp"
#include "rig_board_layout.hpp"
#include "rig_editor.hpp"
#include <QVariantMap>

#include <cmath>
#include <limits>

namespace ghostnote::app {
namespace {

using Kind = core::EffectKind;

// A short front panel for the effects that have many controls. The full
// parameter editor remains available for every block.
bool onPanel(Kind kind, std::size_t p, const core::EffectParameter& spec) {
    if (spec.unit == core::ParameterUnit::Choice || spec.unit == core::ParameterUnit::Switch) {
        return false;
    }
    switch (kind) {
    case Kind::Delay:
        return p == core::DelayParameter::kTime || p == core::DelayParameter::kFeedback ||
               p == core::DelayParameter::kMix;
    case Kind::Reverb:
        return p == core::ReverbParameter::kDecay || p == core::ReverbParameter::kBrightness ||
               p == core::ReverbParameter::kMix;
    case Kind::Chorus:
        return p == core::ChorusParameter::kRate || p == core::ChorusParameter::kDepth ||
               p == core::ChorusParameter::kMix;
    default:
        return true;
    }
}

// Older songs only store values. Match the voicing first, then the settings
// inside that voicing, without adding a preset identity to the song format.
int circuitOf(const core::Rig& rig, const core::RigBlock& block) {
    const auto& amp = block.effect;
    const auto presets = core::effectPresets(Kind::Amp);
    double best = std::numeric_limits<double>::max();
    int match = 0;
    for (std::size_t i = 0; i < presets.size(); ++i) {
        double distance = 0.0;
        for (const auto& setting : presets[i].values) {
            // The preset cannot change the values driven by a rig macro.
            if (core::macroDriving(rig, block.id, setting.parameter).macro != nullptr) {
                continue;
            }
            const double delta = std::abs(amp.values[setting.parameter] - setting.value);
            distance += setting.parameter == core::AmpParameter::kVoicing ? 1000.0 * delta : delta;
        }
        if (distance < best) {
            best = distance;
            match = static_cast<int>(i);
        }
    }
    return match;
}

} // namespace

int RigEditor::surfaceTarget(const QString& kind) const {
    const auto wanted = core::parseName<Kind>(kind.toStdString());
    const auto* rig = rigNow();
    int first = 0;
    if (wanted && rig) {
        for (const auto& block : rig->blocks) {
            if (block.effect.kind == *wanted) {
                const int id = static_cast<int>(block.id);
                if (id == currentId()) {
                    return id;
                }
                if (!first) {
                    first = id;
                }
            }
        }
    }
    return first;
}

QVariantList RigEditor::cabinets() {
    QVariantList list;
    for (const auto& box : core::builtinCabinets()) {
        list.push_back(QVariantMap{
            {QStringLiteral("title"), QString::fromUtf8(box.title)},
            {QStringLiteral("description"),
             RigFiles::cabinetDescription(std::string(box.description))},
        });
    }
    return list;
}

QVariantMap RigEditor::surfaceFace(int block) const {
    const core::Rig* rig = viewNow();
    const auto id = static_cast<core::RigBlockId>(block);
    const auto* held = block > 0 && rig != nullptr ? rig->find(id) : nullptr;
    if (held == nullptr) {
        return {};
    }
    const auto& effect = held->effect;
    const auto specs = core::effectParameters(effect.kind);
    QVariantList controls;
    const qsizetype limit = effect.kind == Kind::Amp ? 6 : 4;
    for (std::size_t p = 0; p < specs.size() && controls.size() < limit; ++p) {
        const auto& spec = specs[p];
        if (!onPanel(effect.kind, p, spec)) {
            continue;
        }
        const double value = effect.values[p];
        QVariantMap knob{
            {QStringLiteral("place"), static_cast<int>(p)},
            {QStringLiteral("name"), formatEffectParamName(effect.kind, p)},
            {QStringLiteral("key"), QString::fromUtf8(spec.name)},
            {QStringLiteral("value"), value},
            {QStringLiteral("initial"), spec.initial},
            {QStringLiteral("share"), effectShare(spec, value)},
            {QStringLiteral("text"), formatEffectValue(spec, value)},
        };
        const auto driver = core::macroDriving(*rig, id, p);
        if (driver.macro != nullptr && driver.target != nullptr) {
            knob.insert(QStringLiteral("macro"), static_cast<int>(driver.macro->slot));
            knob.insert(QStringLiteral("from"), driver.target->from);
            knob.insert(QStringLiteral("to"), driver.target->to);
            knob.insert(QStringLiteral("linked"), shownRigText(driver.macro->name));
        }
        controls.push_back(knob);
    }
    QVariantMap face{{QStringLiteral("controls"), controls}};
    if (effect.kind == Kind::Amp) {
        face.insert(QStringLiteral("circuit"), circuitOf(*rig, *held));
    }
    if (!held->files.empty()) {
        const auto& file = held->files.front();
        face.insert(QStringLiteral("file"), QString::fromStdString(file->about().name));
        face.insert(QStringLiteral("missing"), file->missing());
    }
    return face;
}

bool RigEditor::setCircuit(int block, int circuit) {
    const auto id = static_cast<core::RigBlockId>(block);
    const auto* amp = effectWithId(id);
    const auto presets = core::effectPresets(Kind::Amp);
    if (block <= 0 || !amp || amp->kind != Kind::Amp || circuit < 0 ||
        static_cast<std::size_t>(circuit) >= presets.size()) {
        return false;
    }
    return writeValues(id, presets[static_cast<std::size_t>(circuit)].values,
                       core::edit_names::kApplyPreset);
}

QVariantList RigEditor::surfaceCables() const {
    const core::Rig* rig = rigNow();
    if (rig == nullptr) {
        return {};
    }
    // The board numbers incoming cables in block order, then the output.
    QVariantList list;
    list.reserve(static_cast<qsizetype>(rig->blocks.size()) + 1);
    const auto append = [&](const core::RigCable& wire, int to) {
        list.push_back(QVariantMap{
            {QStringLiteral("from"), static_cast<int>(wire.from.value_or(0))},
            {QStringLiteral("to"), to},
            {QStringLiteral("sourcePort"), static_cast<int>(wire.fromPort)},
            {QStringLiteral("targetPort"), static_cast<int>(wire.toPort)},
        });
    };
    for (std::size_t b = 0; b < rig->blocks.size(); ++b) {
        for (const auto& cable : core::cablesInto(*rig, b)) {
            append(cable, static_cast<int>(rig->blocks[b].id));
        }
    }
    append(rig->blocks.empty() ? core::RigCable{} : core::RigCable::ofBlock(rig->blocks.back().id),
           -1);
    return list;
}

bool RigEditor::patchCable(int cable, const QString& kind, int moving) {
    const core::Rig* rig = rigNow();
    if (rig == nullptr || cable < 0 || moving < 0) {
        return false;
    }
    const auto board = rigBoardLayout(*rig, false);
    const auto index = static_cast<std::size_t>(cable);
    if (index >= board.cables.size()) {
        return false;
    }
    const auto& wire = board.cables[index];
    BoardEdit change;
    if (moving > 0) {
        change.kind = BoardEdit::Kind::MoveOnto;
        change.block = static_cast<core::RigBlockId>(moving);
        if (!rig->find(change.block) || board.nodes[wire.from].id == change.block ||
            board.nodes[wire.to].id == change.block) {
            return false;
        }
    } else {
        const auto parsed = core::parseName<Kind>(kind.toStdString());
        if (!parsed || full()) {
            return false;
        }
        change.effect = *parsed;
    }
    if (wire.to != board.output()) {
        change.into = board.nodes[wire.to].id;
        change.cable = wire.cable;
    }
    return applyBoardEdit(change);
}

} // namespace ghostnote::app
