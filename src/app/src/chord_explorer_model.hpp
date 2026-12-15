// SPDX-License-Identifier: AGPL-3.0-or-later
// Reactive model backing the chord name finder, structured builder, tone/interval
// breakdown and fallback free-text editor (CH-02).
#pragma once

#include <ghostnote/core/chord_builder.hpp>

#include <QObject>
#include <QString>
#include <QVariantList>

namespace ghostnote::app {

/// Exposes core::ChordExplorerSession to the UI and view tests.
/// Unresolved name queries populate `status`, `statusMessage` and `suggestions`
/// without overwriting `activeSymbol` or `originalSymbol`.
class ChordExplorerModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(bool resolved READ resolved NOTIFY stateChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY stateChanged)
    Q_PROPERTY(QString activeSymbol READ activeSymbol NOTIFY stateChanged)
    Q_PROPERTY(QString originalSymbol READ originalSymbol NOTIFY stateChanged)
    Q_PROPERTY(QString canonicalName READ canonicalName NOTIFY stateChanged)
    Q_PROPERTY(bool freeTextMode READ freeTextMode WRITE setFreeTextMode NOTIFY stateChanged)
    Q_PROPERTY(QString bassPitch READ bassPitch NOTIFY stateChanged)
    Q_PROPERTY(int inversion READ inversion NOTIFY stateChanged)
    Q_PROPERTY(QVariantList tones READ tones NOTIFY stateChanged)
    Q_PROPERTY(QVariantList suggestions READ suggestions NOTIFY stateChanged)
    Q_PROPERTY(int rootStep READ rootStep NOTIFY stateChanged)
    Q_PROPERTY(int rootAlter READ rootAlter NOTIFY stateChanged)
    Q_PROPERTY(int quality READ quality NOTIFY stateChanged)
    Q_PROPERTY(int seventh READ seventh NOTIFY stateChanged)
    Q_PROPERTY(bool hasSixth READ hasSixth NOTIFY stateChanged)
    Q_PROPERTY(QVariantList extensions READ extensions NOTIFY stateChanged)
    Q_PROPERTY(QVariantList alterations READ alterations NOTIFY stateChanged)
    Q_PROPERTY(bool hasBass READ hasBass NOTIFY stateChanged)
    Q_PROPERTY(int bassStep READ bassStep NOTIFY stateChanged)
    Q_PROPERTY(int bassAlter READ bassAlter NOTIFY stateChanged)

public:
    explicit ChordExplorerModel(QObject* parent = nullptr);

    [[nodiscard]] QString query() const;
    [[nodiscard]] QString status() const;
    [[nodiscard]] bool resolved() const noexcept;
    [[nodiscard]] QString statusMessage() const;
    [[nodiscard]] QString activeSymbol() const;
    [[nodiscard]] QString originalSymbol() const;
    [[nodiscard]] QString canonicalName() const;
    [[nodiscard]] bool freeTextMode() const noexcept;
    [[nodiscard]] QString bassPitch() const;
    [[nodiscard]] int inversion() const noexcept;
    [[nodiscard]] QVariantList tones() const;
    [[nodiscard]] QVariantList suggestions() const;

    [[nodiscard]] int rootStep() const noexcept;
    [[nodiscard]] int rootAlter() const noexcept;
    [[nodiscard]] int quality() const noexcept;
    [[nodiscard]] int seventh() const noexcept;
    [[nodiscard]] bool hasSixth() const noexcept;
    [[nodiscard]] QVariantList extensions() const;
    [[nodiscard]] QVariantList alterations() const;
    [[nodiscard]] bool hasBass() const noexcept;
    [[nodiscard]] int bassStep() const noexcept;
    [[nodiscard]] int bassAlter() const noexcept;

    Q_INVOKABLE void openForSymbol(const QString& existingSymbol = {});
    Q_INVOKABLE void setQuery(const QString& query);
    Q_INVOKABLE void applySuggestion(const QString& symbol);
    Q_INVOKABLE void setFreeTextMode(bool enabled);
    Q_INVOKABLE bool applyFreeText(const QString& symbol);

    Q_INVOKABLE void setBuilderRoot(int step, int alter);
    Q_INVOKABLE void setBuilderQuality(int qualityIndex);
    Q_INVOKABLE void setBuilderSeventh(int seventhIndex);
    Q_INVOKABLE void setBuilderHasSixth(bool enabled);
    Q_INVOKABLE void toggleExtension(int degree);
    Q_INVOKABLE void toggleAlteration(int degree, int alter);
    Q_INVOKABLE void clearAlterations();
    Q_INVOKABLE void setBuilderBass(bool enabled, int step, int alter);
    Q_INVOKABLE void cancel();

signals:
    void stateChanged();

private:
    core::ChordExplorerSession session_{};
};

} // namespace ghostnote::app
