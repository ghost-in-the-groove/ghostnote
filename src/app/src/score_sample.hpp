// SPDX-License-Identifier: AGPL-3.0-or-later
// A few measures the score itself engraves, to show in Settings what an option
// does to a page (ADR-0490).
#pragma once

#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/score_style.hpp>

#include "score_painter.hpp"
#include <QColor>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QString>
#include <QVariantList>
#include <QtQmlIntegration>

#include <memory>
#include <string_view>

class QPainter;

namespace ghostnote::app {

/// What a sample shows: its page or system, laid out, and the part of it to
/// look at, both in staff spaces.
struct ScoreSample {
    notation::DisplayList list;
    QRectF area;
    /// Where the first voice that falls short leaves its gap, if one does.
    QRectF gap;
};

/// Sample `name` as `view` ("standard", "tab" or "both") with its symbols drawn
/// as `drawings` says: "style" (two measures), "symbols" (a guitar line full of
/// them), "voices" (two at once), "gaps" (a measure that does not add up),
/// "page" (a page of a song) or a phrase for each symbol of a guitar, by its
/// name (notation::symbolName()), or "face" (a clef, a metre and a note), with
/// its metre written or its place left empty, and the measures of "page" and
/// "width" `measureWidth` percent wide. Null when there is none. The samples on
/// screen are laid out once and shared; none is kept once nothing shows it.
/// Interface thread only.
[[nodiscard]] std::shared_ptr<const ScoreSample>
scoreSample(std::string_view name, std::string_view view, std::string_view drawings,
            bool metre = true, int measureWidth = 100);

/// scoreSample() painted across the item, its height following (`ratio`).
class ScoreSampleItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(ScoreSample)
    Q_PROPERTY(QString sample MEMBER sample_ NOTIFY sampleChanged)
    Q_PROPERTY(QString view MEMBER view_ NOTIFY sampleChanged)
    /// The symbols' drawings as WindowState keeps them, and the one of the
    /// sample's own symbol, "" for what `drawings` says.
    Q_PROPERTY(QString drawings MEMBER drawings_ NOTIFY sampleChanged)
    Q_PROPERTY(QString drawing MEMBER drawing_ NOTIFY sampleChanged)
    /// Whether its metre is written.
    Q_PROPERTY(bool metre MEMBER metre_ NOTIFY sampleChanged)
    /// How wide the measures of "page" and "width" are, in percent (ADR-0505).
    Q_PROPERTY(int measureWidth MEMBER measureWidth_ NOTIFY sampleChanged)
    Q_PROPERTY(QString engraving MEMBER engraving_ NOTIFY coloursChanged)
    Q_PROPERTY(QString stroke MEMBER stroke_ NOTIFY coloursChanged)
    Q_PROPERTY(QString colours MEMBER colours_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor paper MEMBER paper_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor staff MEMBER staff_ NOTIFY coloursChanged)
    /// The voice written in, 1 to 4, the others softened; 0 for none.
    Q_PROPERTY(int activeVoice MEMBER activeVoice_ NOTIFY coloursChanged)
    /// The inks of voices 2 to 4 while none is softened; none, the notes'.
    Q_PROPERTY(QList<QColor> voiceInks MEMBER voiceInks_ NOTIFY coloursChanged)

    /// What is on show, in staff spaces: all of it, its measures and systems and
    /// the gap of a short voice, to draw over them.
    Q_PROPERTY(QRectF area READ area NOTIFY sampleChanged)
    Q_PROPERTY(double ratio READ ratio NOTIFY sampleChanged)
    Q_PROPERTY(QVariantList measures READ measures NOTIFY sampleChanged)
    Q_PROPERTY(QVariantList systems READ systems NOTIFY sampleChanged)
    Q_PROPERTY(QRectF gap READ gap NOTIFY sampleChanged)

public:
    explicit ScoreSampleItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QRectF area() const;
    [[nodiscard]] double ratio() const;
    [[nodiscard]] QVariantList measures() const;
    [[nodiscard]] QVariantList systems() const;
    [[nodiscard]] QRectF gap() const;

    void paint(QPainter* painter) override;

signals:
    void sampleChanged();
    void coloursChanged();

private:
    [[nodiscard]] const ScoreSample* laid() const;

    QString sample_;
    QString view_ = QStringLiteral("both");
    QString drawings_;
    QString drawing_;
    bool metre_ = true;
    int measureWidth_ = 100;
    QString engraving_ = QStringLiteral("Bravura");
    QString stroke_ = QStringLiteral("auto");
    QString colours_;
    QColor paper_{Qt::white};
    QColor ink_{Qt::black};
    QColor staff_;
    int activeVoice_ = 0;
    QList<QColor> voiceInks_;
    /// Laid out when first asked for, and again when the sample changes.
    mutable std::shared_ptr<const ScoreSample> laid_;
};

} // namespace ghostnote::app
