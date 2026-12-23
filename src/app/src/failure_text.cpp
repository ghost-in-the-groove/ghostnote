// SPDX-License-Identifier: AGPL-3.0-or-later
#include "failure_text.hpp"

#include <ghostnote/core/refusal.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/tuning.hpp>

#include "rig_editor.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QtLogging>

#include <stdexcept>

namespace ghostnote::app {

namespace {

struct Failures {
    Q_DECLARE_TR_FUNCTIONS(ghostnote::app::Failures)
};

} // namespace

QString failureText(const std::exception& failure) {
    if (const auto* refused = dynamic_cast<const core::Refused*>(&failure)) {
        return ScoreDocument::refusalText(refused->why());
    }
    if (const auto* note = dynamic_cast<const core::UnplayableNote*>(&failure)) {
        return ScoreDocument::misfitText(note->misfit());
    }
    if (const auto* rig = dynamic_cast<const core::RigRefused*>(&failure)) {
        return RigEditor::refusalText(rig->why());
    }
    if (dynamic_cast<const std::length_error*>(&failure) != nullptr) {
        return Failures::tr("The song has no room for more.");
    }
    if (dynamic_cast<const std::runtime_error*>(&failure) != nullptr) {
        qInfo("%s", failure.what());
        return Failures::tr("The file could not be read or written.");
    }
    // No reason by type: core's own words say more than none.
    return Failures::tr("That could not be done (%1).").arg(QString::fromUtf8(failure.what()));
}

} // namespace ghostnote::app
