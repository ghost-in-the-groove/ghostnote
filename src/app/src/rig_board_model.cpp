// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_board_model.hpp"

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>

#include "mix_lane.hpp"
#include "rig_costs.hpp"
#include <QList>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ghostnote::app {

BoardCategory boardCategoryOf(core::EffectKind kind) noexcept {
    using core::EffectKind;
    switch (kind) {
    case EffectKind::Overdrive:
    case EffectKind::Distortion:
    case EffectKind::Fuzz:
    case EffectKind::Saturation:
        return BoardCategory::Drive;
    case EffectKind::Compressor:
    case EffectKind::Limiter:
    case EffectKind::Multiband:
    case EffectKind::TransientShaper:
    case EffectKind::Gate:
        return BoardCategory::Dynamics;
    case EffectKind::Equalizer:
    case EffectKind::Wah:
        return BoardCategory::Filter;
    case EffectKind::Octaver:
    case EffectKind::Whammy:
        return BoardCategory::Pitch;
    case EffectKind::Chorus:
    case EffectKind::Flanger:
    case EffectKind::Phaser:
    case EffectKind::Tremolo:
    case EffectKind::Rotary:
        return BoardCategory::Modulation;
    case EffectKind::Delay:
        return BoardCategory::Delay;
    case EffectKind::Reverb:
        return BoardCategory::Reverb;
    case EffectKind::Amp:
    case EffectKind::Capture:
        return BoardCategory::Amp;
    case EffectKind::Cabinet:
        return BoardCategory::Cabinet;
    case EffectKind::Utility:
    case EffectKind::Volume:
    case EffectKind::Split:
    case EffectKind::Mix:
        return BoardCategory::Utility;
    }
    return BoardCategory::Utility;
}

namespace {

// "A, B and C": the names a screen reader says of a block's neighbours.
QString joined(const QStringList& names) {
    if (names.size() <= 1) {
        return names.value(0);
    }
    return names.first(names.size() - 1).join(QStringLiteral(", ")) + RigBoardModel::tr(" and ") +
           names.last();
}

} // namespace

RigBoardModel::RigBoardModel(QObject* parent) : QAbstractListModel(parent) {}

RigBoardModel::~RigBoardModel() = default;

QString RigBoardModel::nameOfKind(core::EffectKind kind) {
    return formatEffectName(kind);
}

QString RigBoardModel::nameOf(const Card& card) const {
    switch (card.role) {
    case BoardRole::Input:
        return tr("Input");
    case BoardRole::Output:
        return tr("Output");
    case BoardRole::Block:
        break;
    }
    return nameOfKind(card.kind);
}

void RigBoardModel::setEditor(RigEditor* editor) {
    if (editor_ == editor) {
        return;
    }
    for (const QMetaObject::Connection& connection : std::as_const(connections_)) {
        QObject::disconnect(connection);
    }
    connections_.clear();
    editor_ = editor;
    if (editor != nullptr) {
        connections_.append(connect(editor, &RigEditor::rigSynced, this, &RigBoardModel::refresh));
        connections_.append(
            connect(editor, &EffectEditor::currentChanged, this, &RigBoardModel::followEditor));
        connections_.append(
            connect(editor, &RigEditor::rangeChanged, this, [this] { refreshRange(false); }));
        connections_.append(
            connect(editor->costs(), &RigCosts::changed, this, &RigBoardModel::refreshCosts));
    }
    refresh();
    emit editorChanged();
}

void RigBoardModel::setMetric(float BoardMetrics::* member, qreal value) {
    const auto wanted = static_cast<float>(value);
    if (metrics_.*member == wanted) {
        return;
    }
    metrics_.*member = wanted;
    // A taller or wider card moves its pins even when its top-left corner stays put.
    if (member == &BoardMetrics::cardHeight || member == &BoardMetrics::cardWidth) {
        drawn_.clear();
    }
    emit metricsChanged();
    refresh();
}

QRectF RigBoardModel::cursorRect() const {
    return cursor_ >= 0 ? cursorRect_ : QRectF();
}

bool RigBoardModel::cursorOnBlock() const {
    return cursor_ >= 0 && cards_[static_cast<std::size_t>(cursor_)].role == BoardRole::Block;
}

// ---- Reading the rig ---------------------------------------------------------------------

std::vector<RigBoardModel::Card> RigBoardModel::cardsOf(const core::Rig& rig,
                                                        const RigBoard& board) const {
    std::vector<Card> cards(board.nodes.size());
    for (std::size_t n = 0; n < cards.size(); ++n) {
        const BoardNode& node = board.nodes[n];
        Card& card = cards[n];
        card.role = node.role;
        card.id = node.id;
        const BoardRect rect = cardRect(board, metrics_, n);
        card.x = rect.x;
        card.y = rect.y;
        if (const std::optional<std::size_t> block = board.blockOf(n)) {
            const core::RigBlock& held = rig.blocks[*block];
            card.row = static_cast<int>(*block);
            card.kind = held.effect.kind;
            // What the card shows is what the editor's rows say, which have
            // the snapshot's values in them.
            const QModelIndex at = editor_->index(card.row);
            card.bypassed = editor_->data(at, EffectEditor::BypassedRole).toBool();
            card.audible = editor_->data(at, EffectEditor::AudibleRole).toBool();
            card.moves = editor_->data(at, EffectEditor::MovesRole).toBool();
            card.missing = std::ranges::any_of(
                held.files, [](const core::AssetRef& file) { return file && file->missing(); });
        } else {
            card.audible = true;
        }
    }
    // What a screen reader says: "Overdrive, on, 2 of 6, from Gate, to Crunch amp".
    const auto namesOf = [&](std::span<const std::size_t> nodes) {
        QStringList names;
        names.reserve(static_cast<qsizetype>(nodes.size()));
        for (const std::size_t node : nodes) {
            names.push_back(node == 0                ? tr("the rig's input")
                            : node == board.output() ? tr("the rig's output")
                                                     : nameOfKind(cards[node].kind));
        }
        return joined(names);
    };
    for (const ReaderEntry& entry : board.runningOrder()) {
        Card& card = cards[entry.node];
        QString said = tr("%1, %2, %3 of %4, from %5, to %6")
                           .arg(nameOfKind(card.kind), card.bypassed ? tr("off") : tr("on"))
                           .arg(entry.place)
                           .arg(entry.of)
                           .arg(namesOf(entry.from), namesOf(entry.to));
        if (card.missing) {
            said += tr(", a file is missing");
        }
        card.speech = std::move(said);
    }
    cards.front().speech = tr("Input, to %1").arg(namesOf(board.targetsOf(0)));
    cards.back().speech = tr("Output, from %1").arg(namesOf(board.sourcesOf(board.output())));
    return cards;
}

void RigBoardModel::refresh() {
    const core::Rig* rig = editor_ ? editor_->boardRig() : nullptr;
    // Playing, or an edit elsewhere in the song: the rig is the one it was,
    // and nothing below runs for it.
    RigBoard board;
    std::vector<Card> fresh;
    if (rig != nullptr && editor_->count() == static_cast<int>(rig->blocks.size())) {
        board = rigBoardLayout(*rig, false);
        fresh = cardsOf(*rig, board);
    }
    const int hadBlocks = blocks();
    const int hadRevision = revision_;
    board_ = std::move(board);
    const BoardPoint size = board_.nodes.empty() ? BoardPoint{} : boardSize(board_, metrics_);
    apply(std::move(fresh));
    if (blocks() != hadBlocks) {
        emit blocksChanged();
    }
    if (size != size_) {
        size_ = size;
        emit sizeChanged();
    }
    if (revision_ != hadRevision) {
        emit revisionChanged();
    }
    followEditor();
    refreshRange(true);
}

void RigBoardModel::refreshCosts() {
    if (!cards_.empty()) {
        emit dataChanged(
            index(0), index(static_cast<int>(cards_.size()) - 1),
            {ShareRole, ClippedRole, CostTextRole, CostTipRole, CostLoudRole, ClipTipRole});
    }
}

void RigBoardModel::refreshRange(bool force) {
    const int from = editor_ ? editor_->rangeFrom() : -1;
    const int to = editor_ ? editor_->rangeTo() : -1;
    if (!force && from == rangeFrom_ && to == rangeTo_) {
        return;
    }
    const bool had = rangeFrom_ >= 0;
    rangeFrom_ = from;
    rangeTo_ = to;
    if ((had || from >= 0) && !cards_.empty()) {
        emit dataChanged(index(0), index(static_cast<int>(cards_.size()) - 1), {InRangeRole});
    }
}

void RigBoardModel::apply(std::vector<Card> fresh) {
    bool shaped = fresh.size() != cards_.size();
    bool changed = shaped;
    // The cards a block's going takes out, back to front.
    for (std::size_t at = cards_.size(); at-- > 0;) {
        const Key key = keyOf(cards_[at]);
        const bool stays =
            std::ranges::any_of(fresh, [&](const Card& card) { return keyOf(card) == key; });
        if (!stays) {
            beginRemoveRows({}, static_cast<int>(at), static_cast<int>(at));
            cards_.erase(cards_.begin() + static_cast<std::ptrdiff_t>(at));
            endRemoveRows();
            changed = true;
        }
    }
    for (std::size_t at = 0; at < fresh.size(); ++at) {
        const Key key = keyOf(fresh[at]);
        if (at < cards_.size() && keyOf(cards_[at]) == key) {
            continue;
        }
        const auto from =
            std::find_if(cards_.begin() + static_cast<std::ptrdiff_t>(std::min(at, cards_.size())),
                         cards_.end(), [&](const Card& card) { return keyOf(card) == key; });
        if (from != cards_.end()) {
            // A block that moved in the list: its card goes with it.
            const auto was = static_cast<int>(from - cards_.begin());
            beginMoveRows({}, was, was, {}, static_cast<int>(at));
            Card moved = std::move(*from);
            cards_.erase(from);
            cards_.insert(cards_.begin() + static_cast<std::ptrdiff_t>(at), std::move(moved));
            endMoveRows();
            shaped = true;
        } else {
            beginInsertRows({}, static_cast<int>(at), static_cast<int>(at));
            cards_.insert(cards_.begin() + static_cast<std::ptrdiff_t>(at), fresh[at]);
            endInsertRows();
        }
        changed = true;
    }
    // What differs, row by row.
    for (std::size_t at = 0; at < fresh.size(); ++at) {
        if (cards_[at] == fresh[at]) {
            continue;
        }
        if (cards_[at].x != fresh[at].x || cards_[at].y != fresh[at].y) {
            shaped = true;
        }
        cards_[at] = std::move(fresh[at]);
        emit dataChanged(index(static_cast<int>(at)), index(static_cast<int>(at)));
    }
    // The cables are routed again only when a card moved, came or went, or a
    // cable changed; a switch turned or a name changed leaves them as they are.
    std::vector<Shape> now;
    now.reserve(board_.cables.size());
    for (const BoardCable& cable : board_.cables) {
        now.push_back({.from = cable.from,
                       .to = cable.to,
                       .fromPort = cable.fromPort,
                       .toPort = cable.toPort,
                       .runRow = cable.runRow,
                       .stereo = cable.stereo,
                       .summed = cable.summed});
    }
    if (shaped || changed || now != drawn_) {
        ++revision_;
    }
    if (shaped || now != drawn_) {
        drawn_ = std::move(now);
        routeCables(board_, metrics_, routes_);
        ++routed_;
        emit cablesChanged();
    }
}

// ---- The cursor --------------------------------------------------------------------------

void RigBoardModel::followEditor() {
    std::optional<Key> key = cursorKey_;
    const int id = editor_ ? editor_->currentId() : 0;
    if (id > 0) {
        key = Key{BoardRole::Block, static_cast<core::RigBlockId>(id)};
    } else if (key && key->role == BoardRole::Block) {
        key.reset(); // the block it was on is gone and none took its place
    }
    moveCursorTo(key);
}

void RigBoardModel::moveCursorTo(std::optional<Key> key) {
    int at = -1;
    if (key) {
        const auto found =
            std::ranges::find_if(cards_, [&](const Card& card) { return keyOf(card) == *key; });
        if (found != cards_.end()) {
            at = static_cast<int>(found - cards_.begin());
        } else {
            key.reset();
        }
    }
    const QRectF rect = at >= 0 ? QRectF(static_cast<qreal>(cards_[static_cast<std::size_t>(at)].x),
                                         static_cast<qreal>(cards_[static_cast<std::size_t>(at)].y),
                                         cardWidth(), cardHeight())
                                : QRectF();
    cursorKey_ = key;
    if (at != cursor_ || rect != cursorRect_) {
        cursor_ = at;
        cursorRect_ = rect;
        emit cursorChanged();
    }
}

int RigBoardModel::nodeAt(qreal x, qreal y) const {
    if (board_.nodes.empty()) {
        return -1;
    }
    const BoardHit hit = boardHit(board_, metrics_, routes_,
                                  {.x = static_cast<float>(x), .y = static_cast<float>(y)}, 0.0f);
    switch (hit.kind) {
    case BoardHitKind::Block:
    case BoardHitKind::OutputPin:
    case BoardHitKind::InputPin:
        return static_cast<int>(hit.node);
    case BoardHitKind::Cable:
    case BoardHitKind::Nothing:
        break;
    }
    return -1;
}

bool RigBoardModel::select(int node) {
    if (node < 0 || static_cast<std::size_t>(node) >= cards_.size() || editor_ == nullptr) {
        return false;
    }
    const Card& card = cards_[static_cast<std::size_t>(node)];
    const Key key = keyOf(card);
    // The editor's current block is the one the commands act on; an end is no
    // block, so none is current while the cursor is on one.
    cursorKey_ = key;
    editor_->clearRange();
    editor_->setCurrent(card.role == BoardRole::Block ? card.row : -1);
    moveCursorTo(key);
    return true;
}

std::optional<std::size_t> RigBoardModel::neighbour(int direction) const {
    const BoardNeighbours& near = board_.neighbours[static_cast<std::size_t>(cursor_)];
    return direction == 0   ? near.left
           : direction == 1 ? near.right
           : direction == 2 ? near.up
                            : near.down;
}

bool RigBoardModel::step(int direction) {
    if (cards_.empty()) {
        return false;
    }
    if (cursor_ < 0) {
        return select(blocks() > 0 ? 1 : 0);
    }
    const std::optional<std::size_t> target = neighbour(direction);
    return target && select(static_cast<int>(*target));
}

bool RigBoardModel::extend(int node) {
    if (node < 0 || static_cast<std::size_t>(node) >= cards_.size() || editor_ == nullptr ||
        !cursorOnBlock()) {
        return false;
    }
    const Card& card = cards_[static_cast<std::size_t>(node)];
    return card.role == BoardRole::Block && editor_->extendTo(card.row);
}

bool RigBoardModel::extendStep(int direction) {
    if (!cursorOnBlock()) {
        return false;
    }
    const std::optional<std::size_t> target = neighbour(direction);
    return target && extend(static_cast<int>(*target));
}

bool RigBoardModel::openCursor() {
    if (!cursorOnBlock() || editor_ == nullptr) {
        return false;
    }
    editor_->setOpenId(static_cast<int>(cards_[static_cast<std::size_t>(cursor_)].id));
    return true;
}

bool RigBoardModel::toggleCursor() {
    if (!cursorOnBlock() || editor_ == nullptr) {
        return false;
    }
    const Card& card = cards_[static_cast<std::size_t>(cursor_)];
    editor_->setBypassed(card.row, !card.bypassed);
    return true;
}

bool RigBoardModel::removeCursor() {
    if (!cursorOnBlock() || editor_ == nullptr) {
        return false;
    }
    editor_->remove(cards_[static_cast<std::size_t>(cursor_)].row);
    return true;
}

bool RigBoardModel::addAfterCursor(const QString& kind) {
    if (editor_ == nullptr) {
        return false;
    }
    int row = editor_->count();
    if (cursor_ >= 0) {
        const Card& card = cards_[static_cast<std::size_t>(cursor_)];
        row = card.role == BoardRole::Input ? -1 : card.role == BoardRole::Block ? card.row : row;
    }
    return editor_->addAfter(kind, row);
}

QVariantList RigBoardModel::blockKinds() {
    struct Entry {
        core::EffectKind kind;
        BoardCategory category;
        QString name;
    };
    std::vector<Entry> entries;
    for (std::uint8_t i = 0; i <= static_cast<std::uint8_t>(core::EffectKind::Whammy); ++i) {
        const auto kind = static_cast<core::EffectKind>(i);
        if (kind == core::EffectKind::Split || kind == core::EffectKind::Mix) {
            continue;
        }
        entries.push_back({kind, boardCategoryOf(kind), nameOfKind(kind)});
    }
    std::ranges::stable_sort(entries, [](const Entry& a, const Entry& b) {
        return a.category != b.category ? a.category < b.category : a.name < b.name;
    });
    QVariantList list;
    list.reserve(static_cast<qsizetype>(entries.size()));
    for (const Entry& entry : entries) {
        list.push_back(QVariantMap{
            {QStringLiteral("kind"), QString::fromUtf8(core::nameOf(entry.kind))},
            {QStringLiteral("name"), entry.name},
            {QStringLiteral("category"), static_cast<int>(entry.category)},
        });
    }
    return list;
}

QStringList RigBoardModel::categoryNames() {
    return {tr("Drive"),      tr("Dynamics"), tr("Filter and wah"), tr("Pitch"),
            tr("Modulation"), tr("Delay"),    tr("Reverb"),         tr("Amp"),
            tr("Cabinet"),    tr("Utility")};
}

QVariantList RigBoardModel::pinsOf(int node) const {
    QVariantList pins;
    if (node < 0 || static_cast<std::size_t>(node) >= board_.nodes.size()) {
        return pins;
    }
    const auto at = static_cast<std::size_t>(node);
    const BoardNode& card = board_.nodes[at];
    if (card.role == BoardRole::Output) {
        return pins; // what ends the rig takes the last block's sound, not a cable
    }
    const auto add = [&](BoardPoint where, bool input, int port, bool used) {
        pins.push_back(QVariantMap{{QStringLiteral("x"), static_cast<qreal>(where.x)},
                                   {QStringLiteral("y"), static_cast<qreal>(where.y)},
                                   {QStringLiteral("input"), input},
                                   {QStringLiteral("port"), port},
                                   {QStringLiteral("used"), used}});
    };
    for (std::uint8_t port = 0; port < card.inputs; ++port) {
        const bool used = std::ranges::any_of(board_.cables, [&](const BoardCable& cable) {
            return cable.to == at && cable.toPort == port;
        });
        add(inputPin(board_, metrics_, at, port), true, port, used);
    }
    for (std::uint8_t port = 0; port < card.outputs; ++port) {
        const bool used = std::ranges::any_of(board_.cables, [&](const BoardCable& cable) {
            return cable.from == at && cable.fromPort == port;
        });
        add(outputPin(board_, metrics_, at, port), false, port, used);
    }
    return pins;
}

// ---- QAbstractListModel -----------------------------------------------------------------

int RigBoardModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(cards_.size());
}

QVariant RigBoardModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 ||
        static_cast<std::size_t>(index.row()) >= cards_.size()) {
        return {};
    }
    const Card& card = cards_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case TypeRole:
        return card.role == BoardRole::Input    ? QStringLiteral("input")
               : card.role == BoardRole::Output ? QStringLiteral("output")
                                                : QStringLiteral("block");
    case IdRole:
        return static_cast<int>(card.id);
    case RowRole:
        return card.row;
    case KindRole:
        return QString::fromUtf8(core::nameOf(card.kind));
    case NameRole:
        return nameOf(card);
    case CategoryRole:
        return static_cast<int>(boardCategoryOf(card.kind));
    case BypassedRole:
        return card.bypassed;
    case AudibleRole:
        return card.audible;
    case MovesRole:
        return card.moves;
    case MissingRole:
        return card.missing;
    case XRole:
        return static_cast<qreal>(card.x);
    case YRole:
        return static_cast<qreal>(card.y);
    case SpeechRole:
        return card.speech;
    case ShareRole:
        return card.role == BoardRole::Block && editor_ != nullptr
                   ? editor_->costs()->shareOf(card.id).value_or(-1.0)
                   : -1.0;
    case ClippedRole:
        return editor_ != nullptr && card.role != BoardRole::Output &&
               editor_->costs()->clippedOf(card.role == BoardRole::Block ? static_cast<int>(card.id)
                                                                         : 0);
    case CostTextRole:
        return card.role == BoardRole::Block && editor_ != nullptr
                   ? editor_->costs()->textOf(static_cast<int>(card.id))
                   : QString();
    case CostTipRole:
        return card.role == BoardRole::Block && editor_ != nullptr
                   ? editor_->costs()->tipOf(static_cast<int>(card.id))
                   : QString();
    case CostLoudRole: {
        if (card.role != BoardRole::Block || editor_ == nullptr) {
            return false;
        }
        const RigCosts* costs = editor_->costs();
        const std::optional<double> share = costs->shareOf(card.id);
        return costs->source() != RigCosts::Source::None && (!share || *share >= 0.001);
    }
    case ClipTipRole:
        return card.role != BoardRole::Output && editor_ != nullptr
                   ? editor_->costs()->clipTipOf(
                         card.role == BoardRole::Block ? static_cast<int>(card.id) : 0)
                   : QString();
    case InRangeRole:
        return card.role == BoardRole::Block && rangeFrom_ >= 0 && card.row >= rangeFrom_ &&
               card.row <= rangeTo_;
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> RigBoardModel::roleNames() const {
    return {
        {TypeRole, "type"},         {IdRole, "blockId"},        {RowRole, "row"},
        {KindRole, "kind"},         {NameRole, "name"},         {CategoryRole, "category"},
        {BypassedRole, "bypassed"}, {AudibleRole, "audible"},   {MovesRole, "moves"},
        {MissingRole, "missing"},   {XRole, "cardX"},           {YRole, "cardY"},
        {SpeechRole, "speech"},     {ShareRole, "share"},       {ClippedRole, "clipped"},
        {InRangeRole, "inRange"},   {CostTextRole, "costText"}, {CostTipRole, "costTip"},
        {CostLoudRole, "costLoud"}, {ClipTipRole, "clipTip"},
    };
}

} // namespace ghostnote::app
