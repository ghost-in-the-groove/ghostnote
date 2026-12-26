// SPDX-License-Identifier: AGPL-3.0-or-later
// What a menu shows of the row pointed at (ADR-0502): a small drawing, or the
// song's own measures as the command would leave them.
#pragma once

#include <ghostnote/notation/display_list.hpp>

#include "painted_item.hpp"
#include "score_document.hpp"
#include <QColor>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QPainter;

namespace ghostnote::app {

/// Whether `svg` can be drawn (for the tests).
[[nodiscard]] bool drawableSvg(const QString& svg);

/// A drawing given as SVG, as large as the item lets it be.
class MenuPicture : public PaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString svg READ svg WRITE setSvg NOTIFY svgChanged)

public:
    explicit MenuPicture(QQuickItem* parent = nullptr);

    [[nodiscard]] const QString& svg() const noexcept { return svg_; }
    void setSvg(const QString& svg);

    void paint(QPainter* painter) override;

signals:
    void svgChanged();

private:
    QString svg_;
};

/// A few measures of the caret's track after steps tried on a copy of the song,
/// which shares every measure they leave alone (ADR-0051): nothing of the song
/// changes. A step that the song refuses leaves it as it is.
class MeasurePeek : public PaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(
        ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY sceneChanged)
    /// What it shows: `first` (from 0) and `count` measures, as `view`
    /// ("standard", "tab" or "both"; else as the track shows), after `steps`
    /// (as `ghostnote-cli edit` takes them, with the caret where it is, and
    /// "paste-over" and "paste-new" for what is copied). `marks` says what
    /// each measure is: "here", "new", "gone", "selected" or "".
    Q_PROPERTY(QVariantMap scene READ scene WRITE setScene NOTIFY sceneChanged)
    Q_PROPERTY(QColor paper MEMBER paper_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor staff MEMBER staff_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent MEMBER accent_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor warning MEMBER warning_ NOTIFY coloursChanged)
    /// How many measures it has to show: none without a song.
    Q_PROPERTY(int measures READ measures NOTIFY sceneChanged)

public:
    explicit MeasurePeek(QQuickItem* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] const QVariantMap& scene() const noexcept { return scene_; }
    void setScene(const QVariantMap& scene);
    [[nodiscard]] int measures() const;

    void paint(QPainter* painter) override;

signals:
    void sceneChanged();
    void coloursChanged();

private:
    void layOut();

    QPointer<ScoreDocument> document_;
    QVariantMap scene_;
    std::shared_ptr<const notation::DisplayList> list_;
    QColor paper_{Qt::white};
    QColor ink_{Qt::black};
    QColor staff_;
    QColor accent_{Qt::blue};
    QColor warning_{Qt::red};
};

} // namespace ghostnote::app
