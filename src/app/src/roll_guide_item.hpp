// SPDX-License-Identifier: AGPL-3.0-or-later
// The ruler of the piano roll (ADR-0487): the sections of the song and its
// chords over the measures, the passage that repeats, and under them where the
// fretting hand is and what the picking hand does. RollGuide has the facts.
#pragma once

#include "lower_panel.hpp"
#include "roll_guide.hpp"
#include <QColor>
#include <QFont>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QString>
#include <QtQmlIntegration>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QFontMetricsF;
class QHoverEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::app {

class ScoreDocument;

/// Painted ruler: a click moves playback, a drag over the measures repeats
/// them, and a click on a sign selects its notes.
class RollGuideView : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(RollGuideView)
    Q_MOC_INCLUDE("score_document.hpp")
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(bool showSections MEMBER showSections_ NOTIFY looksChanged)
    Q_PROPERTY(bool showChords MEMBER showChords_ NOTIFY looksChanged)
    /// Where the fretting hand is, and the technique: rows of a staff with strings.
    Q_PROPERTY(bool showHand MEMBER showHand_ NOTIFY looksChanged)
    Q_PROPERTY(bool showTechnique MEMBER showTechnique_ NOTIFY looksChanged)
    Q_PROPERTY(bool slim MEMBER slim_ NOTIFY looksChanged) ///< both rows in one, without words
    /// The passage that repeats, in seconds at the written tempo.
    Q_PROPERTY(double loopFrom MEMBER loopFrom_ NOTIFY looksChanged)
    Q_PROPERTY(double loopTo MEMBER loopTo_ NOTIFY looksChanged)
    Q_PROPERTY(bool looping MEMBER looping_ NOTIFY looksChanged)
    Q_PROPERTY(QColor surface MEMBER surface_ NOTIFY looksChanged)
    Q_PROPERTY(QColor bar MEMBER bar_ NOTIFY looksChanged)
    Q_PROPERTY(QColor line MEMBER line_ NOTIFY looksChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY looksChanged)
    Q_PROPERTY(QColor inkSoft MEMBER inkSoft_ NOTIFY looksChanged)
    Q_PROPERTY(QColor accent MEMBER accent_ NOTIFY looksChanged)
    Q_PROPERTY(QColor wash MEMBER wash_ NOTIFY looksChanged)
    Q_PROPERTY(QColor warning MEMBER warning_ NOTIFY looksChanged)
    Q_PROPERTY(QFont font MEMBER font_ NOTIFY looksChanged)
    /// How tall its rows are together, for the panel to give it.
    Q_PROPERTY(double wantedHeight READ wantedHeight NOTIFY looksChanged)
    /// How tall the sections and the measures are, over the two rows.
    Q_PROPERTY(double measuresHeight READ measuresHeight NOTIFY looksChanged)
    /// What is under the pointer, for the line of help: "measures", "loop",
    /// "section", "hand", "technique", "stroke", "strum", "strumming" (while it
    /// is opened) or nothing; and its name.
    Q_PROPERTY(QString pointing READ pointing NOTIFY pointingChanged)
    Q_PROPERTY(QString pointedName READ pointedName NOTIFY pointingChanged)

public:
    explicit RollGuideView(QQuickItem* parent = nullptr);

    /// How many times one was painted, for the checks.
    [[nodiscard]] static int paints();

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] double wantedHeight() const noexcept;
    [[nodiscard]] double measuresHeight() const noexcept;
    [[nodiscard]] const QString& pointing() const noexcept { return pointing_; }
    [[nodiscard]] const QString& pointedName() const noexcept { return pointedName_; }

    /// The facts of the caret's staff, worked out once for a sequence.
    [[nodiscard]] const RollGuide& guide() const;

    void paint(QPainter* painter) override;

signals:
    void axisChanged();
    void documentChanged();
    void looksChanged();
    void pointingChanged();
    /// Playback goes there, or repeats what is between: in seconds at the
    /// written tempo.
    void seekRequested(double seconds);
    void loopRequested(double from, double to);

protected:
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;

private:
    enum class Sign : std::uint8_t { Section, LoopFrom, LoopTo, Hand, Technique, Stroke };
    struct Spot {
        QRectF box{};
        Sign sign = Sign::Section;
        std::size_t index = 0; ///< in the list of the guide it is of
        friend bool operator==(const Spot&, const Spot&) = default;
    };
    struct Press {
        double x = 0.0;
        bool moved = false;
        std::optional<Spot> spot{};
        std::optional<RollStroke> stroke{}; ///< the one pressed, as it was
        double from = 0.0; ///< the end of the loop that stays, in seconds of the sequence
        int ticks = 0;     ///< of the strum being opened
    };

    [[nodiscard]] double beatNear(double x) const;
    [[nodiscard]] std::optional<Spot> spotAt(const QPointF& pos) const;
    [[nodiscard]] QString partText(const RollPart& part, double room, const QFontMetricsF& metrics,
                                   bool whole) const;
    void redraw();
    /// Tells the axis how wide a measure's number is here, for it to number
    /// only as many as fit.
    void measureNumbers();
    void point(const std::optional<Spot>& spot, double y);
    void selectBetween(double from, double to, const TechniqueRun::Kind* only);
    void changeStroke(const RollStroke& stroke, std::optional<int> ticks);
    void drawSections(QPainter& painter);
    void drawMeasures(QPainter& painter, double top);
    void drawHand(QPainter& painter, double top, double height);
    void drawTechnique(QPainter& painter, double top);

    QPointer<TimeAxis> axis_;
    QPointer<ScoreDocument> document_;
    bool showSections_ = true;
    bool showChords_ = true;
    bool showHand_ = false;
    bool showTechnique_ = false;
    bool slim_ = false;
    bool looping_ = false;
    double loopFrom_ = 0.0;
    double loopTo_ = 0.0;
    QColor surface_{Qt::white};
    QColor bar_{Qt::white};
    QColor line_{Qt::gray};
    QColor ink_{Qt::black};
    QColor inkSoft_{Qt::darkGray};
    QColor accent_{Qt::blue};
    QColor wash_{Qt::lightGray};
    QColor warning_{Qt::red};
    QFont font_;

    mutable RollGuide guide_;
    mutable std::shared_ptr<const audio::Sequence> guideOf_; ///< the sequence `guide_` is of
    mutable std::shared_ptr<const core::Song> songOf_;
    mutable std::pair<int, std::size_t> staffOf_{-1, 0};

    mutable std::vector<Spot> spots_; ///< painted last, of `guide_`
    std::optional<Spot> hot_;
    std::optional<Press> press_;
    QString pointing_;
    QString pointedName_;
};

} // namespace ghostnote::app
