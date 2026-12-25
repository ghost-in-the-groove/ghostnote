// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_board_drag.hpp"

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>

#include "mix_lane.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace ghostnote::app {

namespace {

BoardPoint pointOf(QPointF point) {
    return {.x = static_cast<float>(point.x()), .y = static_cast<float>(point.y())};
}

float distance(BoardPoint a, BoardPoint b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

} // namespace

RigBoardDrag::RigBoardDrag(QObject* parent) : QObject(parent) {}

RigBoardDrag::~RigBoardDrag() = default;

void RigBoardDrag::setBoard(RigBoardModel* board) {
    if (board == model_) {
        return;
    }
    cancel();
    QObject::disconnect(connection_);
    model_ = board;
    if (model_) {
        // A change of the rig from elsewhere (an undo, playback moving to
        // another rig) gives the drag up: its cards and cables are gone.
        connection_ = connect(model_, &RigBoardModel::revisionChanged, this, [this] {
            if (active() && !dropping_ && model_ && model_->revision() != revision_) {
                cancel();
            }
        });
    }
    emit boardChanged();
}

QString RigBoardDrag::what() const {
    switch (what_) {
    case What::None:
        break;
    case What::Card:
        return QStringLiteral("card");
    case What::Cable:
        return QStringLiteral("cable");
    case What::Wire:
        return QStringLiteral("wire");
    case What::Block:
        return QStringLiteral("block");
    }
    return {};
}

QString RigBoardDrag::nameOf(std::size_t node) const {
    return model_->data(model_->index(static_cast<int>(node)), RigBoardModel::NameRole).toString();
}

core::RigCable RigBoardDrag::sourceOf(std::size_t node, std::uint8_t port) const {
    core::RigCable cable = node == RigBoard::input()
                               ? core::RigCable::ofInput()
                               : core::RigCable::ofBlock(model_->board().nodes[node].id);
    cable.fromPort = port;
    return cable;
}

std::optional<CableRoute> RigBoardDrag::route() const {
    if (!drawing() || !model_) {
        return std::nullopt;
    }
    const RigBoard& board = model_->board();
    const BoardMetrics& metrics = model_->metrics();
    const BoardPoint to = hasPin_ ? pointOf(pin_) : pointOf(pointer_);
    CableRoute drawn = routeBetween(outputPin(board, metrics, from_, fromPort_), to,
                                    metrics.columnPitch - metrics.cardWidth);
    if (const std::optional<std::size_t> own = board.firstCableFrom(from_)) {
        drawn.stereo = board.cables[*own].stereo;
    }
    return drawn;
}

// ---- Starting, moving, ending ------------------------------------------------------------

bool RigBoardDrag::begin(qreal x, qreal y) {
    cancel();
    if (!model_ || model_->editor() == nullptr || model_->board().nodes.size() < 2) {
        return false;
    }
    const RigBoard& board = model_->board();
    const BoardMetrics& metrics = model_->metrics();
    const BoardPoint at = {.x = static_cast<float>(x), .y = static_cast<float>(y)};
    const BoardHit hit = boardHit(board, metrics, model_->routes(), at, 0.0f);
    What wanted = What::None;
    std::size_t card = 0;
    if (hit.kind == BoardHitKind::OutputPin) {
        wanted = What::Wire;
        from_ = hit.node;
        fromPort_ = hit.port;
    } else if (hit.kind == BoardHitKind::InputPin) {
        // A cable that enters this pin is taken by its end (the rig's output
        // too); of several, the one put there last.
        for (std::size_t c = board.cables.size(); c-- > 0;) {
            const BoardCable& cable = board.cables[c];
            if (cable.to == hit.node && cable.toPort == hit.port) {
                wanted = What::Cable;
                taken_ = c;
                from_ = cable.from;
                fromPort_ = cable.fromPort;
                break;
            }
        }
    }
    if (wanted == What::None &&
        (hit.kind == BoardHitKind::Block || hit.kind == BoardHitKind::InputPin ||
         hit.kind == BoardHitKind::OutputPin) &&
        board.nodes[hit.node].role == BoardRole::Block) {
        wanted = What::Card;
        card = hit.node;
    }
    if (wanted == What::None) {
        return false;
    }
    if (wanted == What::Card) {
        model_->select(static_cast<int>(card));
        // Open before the drag is: opened a turn later, as what follows the
        // current block does, it would give the drag up.
        if (RigEditor* editor = model_->editor(); !editor->freeView()) {
            editor->setOpenId(static_cast<int>(board.nodes[card].id));
        }
    }
    what_ = wanted;
    node_ = wanted == What::Card ? static_cast<int>(card) : -1;
    pointer_ = QPointF(x, y);
    if (wanted == What::Card) {
        const BoardRect rect = cardRect(board, metrics, card);
        cardPos_ = QPointF(static_cast<qreal>(rect.x), static_cast<qreal>(rect.y));
        grab_ = pointer_ - cardPos_;
    }
    revision_ = model_->revision();
    target_ = {};
    judge(target_);
    emit activeChanged();
    emit verdictChanged();
    emit moved();
    return true;
}

bool RigBoardDrag::beginBlock(const QString& kind) {
    cancel();
    const std::optional<core::EffectKind> made =
        core::parseName<core::EffectKind>(kind.toStdString());
    if (!made || !model_ || model_->editor() == nullptr || !model_->editor()->hasRig()) {
        return false;
    }
    what_ = What::Block;
    node_ = -1;
    kind_ = *made;
    revision_ = model_->revision();
    target_ = {};
    judge(target_);
    emit activeChanged();
    emit verdictChanged();
    emit moved();
    return true;
}

void RigBoardDrag::move(qreal x, qreal y, bool overBar) {
    if (!active() || !model_) {
        return;
    }
    pointer_ = QPointF(x, y);
    if (what_ == What::Card) {
        cardPos_ = pointer_ - grab_;
    }
    const Target now = resolve({.x = static_cast<float>(x), .y = static_cast<float>(y)}, overBar);
    if (now != target_) {
        target_ = now;
        judge(now);
        emit verdictChanged();
    }
    emit moved();
}

bool RigBoardDrag::drop() {
    if (!active() || !model_ || model_->editor() == nullptr) {
        return false;
    }
    const std::optional<RigEditor::BoardEdit> wanted = allowed_ ? edit_ : std::nullopt;
    bool changed = false;
    if (wanted) {
        dropping_ = true;
        changed = model_->editor()->applyBoardEdit(*wanted);
        dropping_ = false;
    }
    finish();
    return changed;
}

void RigBoardDrag::cancel() {
    if (active()) {
        finish();
    }
}

void RigBoardDrag::finish() {
    what_ = What::None;
    node_ = -1;
    target_ = {};
    edit_.reset();
    allowed_ = false;
    refused_ = false;
    message_.clear();
    lit_ = -1;
    cell_ = {};
    hasPin_ = false;
    emit activeChanged();
    emit verdictChanged();
    emit moved();
}

// ---- Where a drop would land -------------------------------------------------------------

std::optional<RigBoardDrag::Target> RigBoardDrag::pinAt(BoardPoint point,
                                                        const BoardHit& hit) const {
    const RigBoard& board = model_->board();
    if (hit.kind != BoardHitKind::Block && hit.kind != BoardHitKind::InputPin &&
        hit.kind != BoardHitKind::OutputPin) {
        return std::nullopt;
    }
    const BoardNode& card = board.nodes[hit.node];
    if (card.role == BoardRole::Input) {
        return Target{};
    }
    if (card.role == BoardRole::Output) {
        return Target{.kind = Target::Kind::ToOutput, .node = hit.node};
    }
    // The pin under the pointer, or the card's input that is nearest.
    std::uint8_t port = hit.port;
    if (hit.kind != BoardHitKind::InputPin) {
        float best = 0.0f;
        for (std::uint8_t p = 0; p < card.inputs; ++p) {
            const float d = distance(inputPin(board, model_->metrics(), hit.node, p), point);
            if (p == 0 || d < best) {
                best = d;
                port = p;
            }
        }
    }
    return Target{.kind = Target::Kind::Connect, .node = hit.node, .port = port};
}

RigBoardDrag::Target RigBoardDrag::resolve(BoardPoint point, bool overBar) {
    const RigBoard& board = model_->board();
    const BoardMetrics& metrics = model_->metrics();
    const std::span<const CableRoute> routes = model_->routes();
    litAt_ = pointer_;
    switch (what_) {
    case What::None:
        break;
    case What::Block: {
        if (overBar) {
            break;
        }
        // The nearest cable lights, within a row's reach, or the card it is over.
        if (const std::optional<DropPlace> place =
                dropPlace(board, metrics, routes, point, metrics.rowPitch)) {
            litAt_ = QPointF(static_cast<qreal>(place->at.x), static_cast<qreal>(place->at.y));
            return {.kind = Target::Kind::Insert, .cable = place->cable};
        }
        break;
    }
    case What::Card: {
        if (overBar) {
            return {.kind = Target::Kind::Remove};
        }
        const auto self = static_cast<std::size_t>(node_);
        const BoardHit hit = boardHit(board, metrics, routes, point, metrics.pinRadius * 1.5f);
        const bool onCard = hit.kind == BoardHitKind::Block || hit.kind == BoardHitKind::InputPin ||
                            hit.kind == BoardHitKind::OutputPin;
        if (onCard && hit.node == self) {
            break; // over where it came from
        }
        if (onCard || hit.kind == BoardHitKind::Cable) {
            // Onto a cable, or after the card it is over.
            if (const std::optional<DropPlace> place =
                    dropPlace(board, metrics, routes, point, metrics.pinRadius * 1.5f)) {
                litAt_ = QPointF(static_cast<qreal>(place->at.x), static_cast<qreal>(place->at.y));
                return {.kind = Target::Kind::MoveOnto, .cable = place->cable};
            }
            break;
        }
        // A free cell: the one the card's middle is over.
        const BoardPoint middle = {.x = static_cast<float>(cardPos_.x()) + (metrics.cardWidth / 2),
                                   .y =
                                       static_cast<float>(cardPos_.y()) + (metrics.cardHeight / 2)};
        const core::BoardCell cell = cellAt(board, metrics, middle);
        if (cell == board.nodes[self].cell) {
            break;
        }
        for (std::size_t n = 0; n < board.nodes.size(); ++n) {
            if (n != self && board.nodes[n].cell == cell) {
                return {.kind = Target::Kind::Taken, .node = n, .cell = cell};
            }
        }
        return {.kind = Target::Kind::Place, .cell = cell};
    }
    case What::Wire:
    case What::Cable: {
        const BoardHit hit = boardHit(board, metrics, routes, point, 0.0f);
        const std::optional<Target> pin = pinAt(point, hit);
        if (what_ == What::Wire) {
            if (pin && pin->kind != Target::Kind::None && !(pin->node == from_)) {
                return *pin;
            }
            break;
        }
        const BoardCable& cable = board.cables[taken_];
        if (pin) {
            if (pin->kind == Target::Kind::Connect) {
                if (pin->node == cable.to && pin->port == cable.toPort) {
                    break; // back where it was
                }
                return {.kind = Target::Kind::MoveEnd, .node = pin->node, .port = pin->port};
            }
            if (pin->kind == Target::Kind::ToOutput) {
                if (cable.to == pin->node) {
                    break; // the output's own cable, back where it was
                }
                return *pin;
            }
            break; // over the input, which takes nothing
        }
        return {.kind = Target::Kind::Away};
    }
    }
    return {};
}

std::optional<RigEditor::BoardEdit> RigBoardDrag::editOf(const Target& target) const {
    using Kind = RigEditor::BoardEdit::Kind;
    const RigBoard& board = model_->board();
    switch (target.kind) {
    case Target::Kind::None:
    case Target::Kind::Taken:
    case Target::Kind::ToOutput:
        return std::nullopt;
    case Target::Kind::Insert:
    case Target::Kind::MoveOnto: {
        const BoardCable& cable = board.cables[target.cable];
        RigEditor::BoardEdit edit{.kind = target.kind == Target::Kind::Insert ? Kind::Insert
                                                                              : Kind::MoveOnto,
                                  .effect = kind_};
        if (cable.to != board.output()) {
            edit.into = board.nodes[cable.to].id;
            edit.cable = cable.cable;
        }
        if (what_ == What::Card) {
            edit.block = board.nodes[static_cast<std::size_t>(node_)].id;
        }
        return edit;
    }
    case Target::Kind::Place:
        return RigEditor::BoardEdit{.kind = Kind::Place,
                                    .block = board.nodes[static_cast<std::size_t>(node_)].id,
                                    .cell = target.cell};
    case Target::Kind::Remove:
        return RigEditor::BoardEdit{.kind = Kind::Remove,
                                    .block = board.nodes[static_cast<std::size_t>(node_)].id};
    case Target::Kind::Connect: {
        core::RigCable cable = sourceOf(from_, fromPort_);
        cable.toPort = target.port;
        return RigEditor::BoardEdit{
            .kind = Kind::Connect, .into = board.nodes[target.node].id, .cable = cable};
    }
    case Target::Kind::MoveEnd: {
        const BoardCable& cable = board.cables[taken_];
        if (cable.to == board.output()) {
            // The cable into the output is the last block's: its end taken to
            // another input makes that connection, and the block is no longer last.
            core::RigCable wire = sourceOf(from_, fromPort_);
            wire.toPort = target.port;
            return RigEditor::BoardEdit{
                .kind = Kind::Connect, .into = board.nodes[target.node].id, .cable = wire};
        }
        return RigEditor::BoardEdit{.kind = Kind::MoveCableEnd,
                                    .into = board.nodes[cable.to].id,
                                    .cable = cable.cable,
                                    .to = board.nodes[target.node].id,
                                    .toPort = target.port};
    }
    case Target::Kind::Away: {
        const BoardCable& cable = board.cables[taken_];
        if (cable.to == board.output()) {
            return std::nullopt; // the output always takes the last block's cable
        }
        return RigEditor::BoardEdit{
            .kind = Kind::RemoveCable, .into = board.nodes[cable.to].id, .cable = cable.cable};
    }
    }
    return std::nullopt;
}

void RigBoardDrag::judge(const Target& target) {
    const RigBoard& board = model_->board();
    const BoardMetrics& metrics = model_->metrics();
    edit_.reset();
    allowed_ = false;
    refused_ = false;
    message_.clear();
    lit_ = -1;
    cell_ = {};
    hasPin_ = false;
    using Kind = Target::Kind;
    if (target.kind == Kind::Insert || target.kind == Kind::MoveOnto) {
        lit_ = static_cast<int>(target.cable);
    }
    if (target.kind == Kind::Place || target.kind == Kind::Taken) {
        const BoardNode& anchor = board.nodes[0];
        const BoardRect corner = cardRect(board, metrics, 0);
        cell_ = QRectF(
            static_cast<qreal>(corner.x + (static_cast<float>(target.cell.x - anchor.cell.x) *
                                           metrics.columnPitch)),
            static_cast<qreal>(
                corner.y + (static_cast<float>(target.cell.y - anchor.cell.y) * metrics.rowPitch)),
            static_cast<qreal>(metrics.cardWidth), static_cast<qreal>(metrics.cardHeight));
    }
    if (target.kind == Kind::Connect || target.kind == Kind::MoveEnd) {
        hasPin_ = true;
        const BoardPoint at = inputPin(board, metrics, target.node, target.port);
        pin_ = QPointF(static_cast<qreal>(at.x), static_cast<qreal>(at.y));
    }
    switch (target.kind) {
    case Kind::None:
        if (what_ == What::Block) {
            message_ = tr("Drop on a cable or on a block");
        }
        return;
    case Kind::Taken:
        refused_ = true;
        message_ = tr("%1 stands there already").arg(nameOf(target.node));
        return;
    case Kind::ToOutput:
        refused_ = true;
        message_ = tr("The rig's output takes what its last block gives; drop on a block's input");
        return;
    default:
        break;
    }
    edit_ = editOf(target);
    if (!edit_) {
        if (target.kind == Kind::Away) {
            // Only the rig's output has a cable that cannot be taken away.
            refused_ = true;
            message_ = tr("The rig's output must take a cable. Drop it on another input, or "
                          "take the block out");
        }
        return;
    }
    const RigEditor::BoardVerdict verdict = model_->editor()->checkBoardEdit(*edit_);
    if (!verdict.why.isEmpty()) {
        refused_ = true;
        message_ = verdict.why;
        if (target.kind == Kind::Away) {
            message_ += tr(". Drop it on another input, or take the block out");
        }
        return;
    }
    if (!verdict.changes) {
        message_ = tr("It stands there already");
        return;
    }
    allowed_ = true;
    const auto between = [&](std::size_t cable) {
        return tr("%1 and %2")
            .arg(nameOf(board.cables[cable].from), nameOf(board.cables[cable].to));
    };
    switch (target.kind) {
    case Kind::Insert:
        message_ = tr("Add %1 between %2").arg(formatEffectName(kind_), between(target.cable));
        break;
    case Kind::MoveOnto:
        message_ = tr("Put %1 between %2")
                       .arg(nameOf(static_cast<std::size_t>(node_)), between(target.cable));
        break;
    case Kind::Place:
        message_ = tr("Keep %1 here").arg(nameOf(static_cast<std::size_t>(node_)));
        break;
    case Kind::Remove:
        message_ = tr("Drop to remove %1").arg(nameOf(static_cast<std::size_t>(node_)));
        break;
    case Kind::Connect:
        message_ = tr("Connect %1 to %2").arg(nameOf(from_), nameOf(target.node));
        break;
    case Kind::MoveEnd:
        message_ = tr("Take the cable from %1 to %2").arg(nameOf(from_), nameOf(target.node));
        break;
    case Kind::Away:
        message_ = tr("Drop to take the cable away");
        break;
    case Kind::None:
    case Kind::Taken:
    case Kind::ToOutput:
        break;
    }
}

} // namespace ghostnote::app
