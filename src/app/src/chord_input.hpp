// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/chord_instrument.hpp>

#include "chord_explorer_model.hpp"
#include "chord_library_model.hpp"
#include "score_document.hpp"
#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

struct ExplorerRegistration {
    Q_GADGET
    QML_FOREIGN(ChordExplorerModel)
    QML_NAMED_ELEMENT(ChordExplorerModel)
};

struct LibraryRegistration {
    Q_GADGET
    QML_FOREIGN(ChordLibraryModel)
    QML_NAMED_ELEMENT(ChordLibraryModel)
};

/// One modal session. Only the instrument at the target beat survives opening.
class ChordInput : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    using QObject::QObject;
    Q_INVOKABLE QVariantMap begin(ghostnote::app::ScoreDocument* document);
    Q_INVOKABLE QVariantList fromStrings(const QList<int>& frets) const;
    Q_INVOKABLE QVariantList fromKeys(const QList<int>& keys) const;
    Q_INVOKABLE QList<int> soundingKeys(const QString& text) const;
    Q_INVOKABLE QList<int> parse(const QString& text) const;

private:
    core::ResolvedInstrument instrument_;
};
} // namespace ghostnote::app
