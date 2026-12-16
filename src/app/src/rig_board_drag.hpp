// SPDX-License-Identifier: AGPL-3.0-or-later
// What the pointer does on a rig's board (ADR-0441, section 6): a card dragged
// to a cell, onto a cable or onto the bar, a cable taken by its end, a cable
// drawn from an output to an input, a block dragged in from the bar of blocks.
// The drag is one gesture of its own: nothing of the rig changes while it
// lasts, so Escape gives everything back; at the drop it makes the same edit
// of the rig as the command of the same name (RigEditor::applyBoardEdit()),
// one undo step. What would be refused is known before the drop: the target is
// asked of the song with the edit made and thrown away, and the reason shown
// by the pointer. During the drag only the dragged card and the cables'
// vertices move; the target is asked again only when it changes, never at a
// frame.
#pragma once

#include "rig_board_geometry.hpp"
#include "rig_board_layout.hpp"
#include "rig_board_model.hpp"
#include "rig_editor.hpp"
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace ghostnote::app {

/// The drag of a board (QML `RigBoardDrag`). Coordinates are the board's: those
/// of the surface the cards stand on.
class RigBoardDrag : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::RigBoardModel* board READ board WRITE setBoard NOTIFY boardChanged)
    /// Whether a drag is in course, and which: "card" (a block moved), "cable" (a
    /// cable taken by its end), "wire" (a cable drawn from an output) or "block"
    /// (a block dragged in from the bar); empty for none.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(QString what READ what NOTIFY activeChanged)
    /// The card dragged (a row of the model); -1 for none.
    Q_PROPERTY(int node READ node NOTIFY activeChanged)
    /// Where the pointer is, and where the dragged card's corner is.
    Q_PROPERTY(QPointF pointer READ pointer NOTIFY moved)
    Q_PROPERTY(QPointF cardPos READ cardPos NOTIFY moved)
    /// Whether dropping here would change the rig; whether the song would refuse
    /// it (the reason is `message`); what the drop does, or why not, in words.
    Q_PROPERTY(bool allowed READ allowed NOTIFY verdictChanged)
    Q_PROPERTY(bool refused READ refused NOTIFY verdictChanged)
    Q_PROPERTY(QString message READ message NOTIFY verdictChanged)
    /// The cable a block would go into (its place in the board's cables), -1
    /// for none; the place on it, which follows the pointer.
    Q_PROPERTY(int lit READ lit NOTIFY verdictChanged)
    Q_PROPERTY(QPointF litAt READ litAt NOTIFY moved)
    /// The cell a card dropped here would keep; empty for none.
    Q_PROPERTY(QRectF cell READ cell NOTIFY verdictChanged)
    /// The pin a cable dropped here would enter, and whether there is one.
    Q_PROPERTY(bool hasPin READ hasPin NOTIFY verdictChanged)
    Q_PROPERTY(QPointF pin READ pin NOTIFY verdictChanged)
    /// Whether a cable is being drawn, from its source to the pointer or the pin.
    Q_PROPERTY(bool drawing READ drawing NOTIFY activeChanged)

public:
    explicit RigBoardDrag(QObject* parent = nullptr);
    ~RigBoardDrag() override;

    [[nodiscard]] RigBoardModel* board() const noexcept { return model_; }
    void setBoard(RigBoardModel* board);
    [[nodiscard]] bool active() const noexcept { return what_ != What::None; }
    [[nodiscard]] QString what() const;
    [[nodiscard]] int node() const noexcept { return what_ == What::Card ? node_ : -1; }
    [[nodiscard]] QPointF pointer() const noexcept { return pointer_; }
    [[nodiscard]] QPointF cardPos() const noexcept { return cardPos_; }
    [[nodiscard]] bool allowed() const noexcept { return allowed_; }
    [[nodiscard]] bool refused() const noexcept { return refused_; }
    [[nodiscard]] QString message() const { return message_; }
    [[nodiscard]] int lit() const noexcept { return lit_; }
    [[nodiscard]] QPointF litAt() const noexcept { return litAt_; }
    [[nodiscard]] QRectF cell() const noexcept { return cell_; }
    [[nodiscard]] bool hasPin() const noexcept { return hasPin_; }
    [[nodiscard]] QPointF pin() const noexcept { return pin_; }
    [[nodiscard]] bool drawing() const noexcept {
        return what_ == What::Wire || what_ == What::Cable;
    }

    /// The cable being drawn, from its source to the pointer or the pin it
    /// would enter; none when no cable is.
    [[nodiscard]] std::optional<CableRoute> route() const;

    /// A press at (`x`, `y`) of the board became a drag: a card on a block, a
    /// cable on the entry of a cable, a new cable on an output. Returns whether
    /// there is something to drag there (the rig's two ends are fixed).
    Q_INVOKABLE bool begin(qreal x, qreal y);
    /// A block of `kind` (its name in the native format) is dragged in from the
    /// bar. Returns whether there is such a kind and a rig to take it.
    Q_INVOKABLE bool beginBlock(const QString& kind);
    /// The pointer moved to (`x`, `y`) of the board; `overBar` says it is over
    /// the bar of blocks, which takes a card dragged onto it away.
    Q_INVOKABLE void move(qreal x, qreal y, bool overBar);
    /// The pointer was let go: the edit is made when it is allowed. Returns
    /// whether the rig changed.
    Q_INVOKABLE bool drop();
    /// Gives the drag up, the rig as it was (Escape).
    Q_INVOKABLE void cancel();

signals:
    void boardChanged();
    void activeChanged();
    /// The pointer or the dragged card moved.
    void moved();
    /// What dropping here does, or the cable it goes into, changed.
    void verdictChanged();

private:
    enum class What : std::uint8_t { None, Card, Cable, Wire, Block };

    /// Where a drop here would land.
    struct Target {
        enum class Kind : std::uint8_t {
            None,     ///< nowhere in particular
            Insert,   ///< into cable `cable`
            MoveOnto, ///< into cable `cable`
            Place,    ///< at cell `cell`
            Taken,    ///< cell `cell`, which card `node` holds
            Remove,   ///< out of the rig
            Connect,  ///< into `node`'s input `port`
            MoveEnd,  ///< the cable to `node`'s input `port`
            Away,     ///< the cable taken away
            ToOutput, ///< the rig's output, which takes no cable of its own
        };
        Kind kind = Kind::None;
        std::size_t cable = 0;
        std::size_t node = 0;
        std::uint8_t port = 0;
        core::BoardCell cell{};

        friend bool operator==(const Target&, const Target&) = default;
    };

    [[nodiscard]] Target resolve(BoardPoint point, bool overBar);
    /// The pin of a block a cable dropped at `point` would enter: the pin
    /// under it, or the nearest input of the card under it.
    [[nodiscard]] std::optional<Target> pinAt(BoardPoint point, const BoardHit& hit) const;
    /// Asks the song about `target` and words what a drop there does.
    void judge(const Target& target);
    [[nodiscard]] std::optional<RigEditor::BoardEdit> editOf(const Target& target) const;
    [[nodiscard]] QString nameOf(std::size_t node) const;
    [[nodiscard]] core::RigCable sourceOf(std::size_t node, std::uint8_t port) const;
    void finish();

    QPointer<RigBoardModel> model_;
    QMetaObject::Connection connection_;
    What what_ = What::None;
    int node_ = -1;
    // The cable taken (a place in the board's cables), or the output a cable is
    // drawn from (node and port).
    std::size_t taken_ = 0;
    std::size_t from_ = 0;
    std::uint8_t fromPort_ = 0;
    core::EffectKind kind_ = core::EffectKind::Utility;
    QPointF grab_;
    QPointF pointer_;
    QPointF cardPos_;
    QPointF litAt_;
    int revision_ = 0;
    bool dropping_ = false;

    Target target_;
    std::optional<RigEditor::BoardEdit> edit_;
    bool allowed_ = false;
    bool refused_ = false;
    QString message_;
    int lit_ = -1;
    QRectF cell_;
    bool hasPin_ = false;
    QPointF pin_;
};

} // namespace ghostnote::app
