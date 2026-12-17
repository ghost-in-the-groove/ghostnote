// SPDX-License-Identifier: AGPL-3.0-or-later
// The board of a rig as the Rig tab shows it (ADR-0441, section 6): one row for
// each card (the rig's input, each block, the rig's output) with where it
// stands, what it says and what a screen reader says of it, the routes of the
// cables for the one scene-graph item that draws them, and the block the
// keyboard is on. Read from the rig's editor, which it follows; it holds no
// value of its own and every change goes through the editor's edits.
#pragma once

#include "rig_board_geometry.hpp"
#include "rig_board_layout.hpp"
#include "rig_editor.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QModelIndex>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

/// The groups of the bar of blocks, by which a card takes its colour and its
/// icon (ADR-0441, section 6).
enum class BoardCategory : std::uint8_t {
    Drive,
    Dynamics,
    Filter,
    Pitch,
    Modulation,
    Delay,
    Reverb,
    Amp,
    Cabinet,
    Utility,
};
inline constexpr std::size_t kBoardCategories = 10;

/// The group a kind of block belongs to.
[[nodiscard]] BoardCategory boardCategoryOf(core::EffectKind kind) noexcept;

/// The cards of a rig's board, in running order: the input, a row for each
/// block of the rig's list and the output. A row is told as one when a block
/// comes or goes, moves in the list or changes, so that the card of a block
/// stays as long as the block does, whatever happens around it; a card moved
/// by a layout is told as a change of its place, not made again.
///
/// The cursor is the card the keyboard is on: a block, which is the editor's
/// current block (the commands of Sound ▸ Rig act on it), or one of the two
/// ends. It is kept by the block's identifier, so it stays through an edit and
/// moves to the block that took its place when its own goes.
class RigBoardModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    /// The editor whose rig it shows; none, no rows.
    Q_PROPERTY(ghostnote::app::RigEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// The sizes of the board in pixels (BoardMetrics), from the theme.
    Q_PROPERTY(qreal cardWidth READ cardWidth WRITE setCardWidth NOTIFY metricsChanged)
    Q_PROPERTY(qreal cardHeight READ cardHeight WRITE setCardHeight NOTIFY metricsChanged)
    Q_PROPERTY(qreal columnPitch READ columnPitch WRITE setColumnPitch NOTIFY metricsChanged)
    Q_PROPERTY(qreal rowPitch READ rowPitch WRITE setRowPitch NOTIFY metricsChanged)
    Q_PROPERTY(qreal margin READ margin WRITE setMargin NOTIFY metricsChanged)
    Q_PROPERTY(qreal pinRadius READ pinRadius WRITE setPinRadius NOTIFY metricsChanged)
    /// How big the board is, margins included.
    Q_PROPERTY(qreal contentWidth READ contentWidth NOTIFY sizeChanged)
    Q_PROPERTY(qreal contentHeight READ contentHeight NOTIFY sizeChanged)
    /// How many blocks the rig holds.
    Q_PROPERTY(int blocks READ blocks NOTIFY blocksChanged)
    /// The card the keyboard is on, as its row; -1 for none, and its
    /// rectangle on the board, for the board to keep it in sight.
    Q_PROPERTY(int cursor READ cursor NOTIFY cursorChanged)
    Q_PROPERTY(QRectF cursorRect READ cursorRect NOTIFY cursorChanged)
    /// Whether the cursor is on a block (not on one of the ends).
    Q_PROPERTY(bool cursorOnBlock READ cursorOnBlock NOTIFY cursorChanged)

public:
    enum Role : int {
        TypeRole = Qt::UserRole + 1, ///< "input", "block" or "output"
        IdRole,                      ///< the block's identifier in its rig; 0 for an end
        RowRole,                     ///< its place in the editor's list; -1 for an end
        KindRole,                    ///< the kind's name in the native format
        NameRole,                    ///< what the card is called
        CategoryRole,                ///< BoardCategory, as a number
        BypassedRole,                ///< heard as if it were not there
        AudibleRole,                 ///< it changes the sound
        MovesRole,                   ///< some of its parameters change during the song
        MissingRole,                 ///< a file it plays is not here
        XRole,                       ///< where the card stands, in pixels
        YRole,
        SpeechRole,   ///< what a screen reader says of it
        ShareRole,    ///< its share of the processor, 0 to 1; -1 while none is known
        ClippedRole,  ///< its output went past full scale, and the light not cleared
        InRangeRole,  ///< one of several blocks chosen together (see RigEditor::extendTo)
        CostTextRole, ///< its share in words ("3 %", "about 3 %", "light"); empty for none
        CostTipRole,  ///< what the share is, measured or predicted
        CostLoudRole, ///< the share is worth a word on the card: more than light, or unknown
        ClipTipRole,  ///< what the clip light says
    };

    explicit RigBoardModel(QObject* parent = nullptr);
    ~RigBoardModel() override;

    [[nodiscard]] RigEditor* editor() const noexcept { return editor_; }
    void setEditor(RigEditor* editor);

    [[nodiscard]] qreal cardWidth() const noexcept {
        return static_cast<qreal>(metrics_.cardWidth);
    }
    [[nodiscard]] qreal cardHeight() const noexcept {
        return static_cast<qreal>(metrics_.cardHeight);
    }
    [[nodiscard]] qreal columnPitch() const noexcept {
        return static_cast<qreal>(metrics_.columnPitch);
    }
    [[nodiscard]] qreal rowPitch() const noexcept { return static_cast<qreal>(metrics_.rowPitch); }
    [[nodiscard]] qreal margin() const noexcept { return static_cast<qreal>(metrics_.margin); }
    [[nodiscard]] qreal pinRadius() const noexcept {
        return static_cast<qreal>(metrics_.pinRadius);
    }
    void setCardWidth(qreal value) { setMetric(&BoardMetrics::cardWidth, value); }
    void setCardHeight(qreal value) { setMetric(&BoardMetrics::cardHeight, value); }
    void setColumnPitch(qreal value) { setMetric(&BoardMetrics::columnPitch, value); }
    void setRowPitch(qreal value) { setMetric(&BoardMetrics::rowPitch, value); }
    void setMargin(qreal value) { setMetric(&BoardMetrics::margin, value); }
    void setPinRadius(qreal value) { setMetric(&BoardMetrics::pinRadius, value); }

    [[nodiscard]] qreal contentWidth() const noexcept { return static_cast<qreal>(size_.x); }
    [[nodiscard]] qreal contentHeight() const noexcept { return static_cast<qreal>(size_.y); }
    [[nodiscard]] int blocks() const noexcept {
        return cards_.size() < 2 ? 0 : static_cast<int>(cards_.size()) - 2;
    }
    [[nodiscard]] int cursor() const noexcept { return cursor_; }
    [[nodiscard]] QRectF cursorRect() const;
    [[nodiscard]] bool cursorOnBlock() const;

    /// The cables of the board, routed on the pixels of the metrics, in the
    /// order of the board's cables, for the item that draws them.
    [[nodiscard]] std::span<const CableRoute> routes() const noexcept { return routes_; }
    /// The board laid out, as the rig stands.
    [[nodiscard]] const RigBoard& board() const noexcept { return board_; }
    [[nodiscard]] const BoardMetrics& metrics() const noexcept { return metrics_; }
    /// How many times the cables were routed again: they are not when an edit
    /// leaves the cards and the cables where they were.
    [[nodiscard]] int routed() const noexcept { return routed_; }

    // ---- What the pointer and the keyboard do --------------------------------------------
    /// The card at a point of the board, or -1 for none (a cable, the ground).
    Q_INVOKABLE [[nodiscard]] int nodeAt(qreal x, qreal y) const;
    /// Puts the cursor on card `node`: a block is the editor's current one, an
    /// end leaves none current. Returns whether there is such a card.
    Q_INVOKABLE bool select(int node);
    /// Moves the cursor along the cables (0 left, 1 right) or to another path
    /// (2 up, 3 down); with none, onto the first block. Returns whether it
    /// moved.
    Q_INVOKABLE bool step(int direction);
    /// The same two, keeping where the choice was as the other end of the blocks
    /// chosen (Shift+click, Shift+arrows): `extend` to a block's card, `extendStep`
    /// along the cables. Only blocks join a range; an end is not one.
    Q_INVOKABLE bool extend(int node);
    Q_INVOKABLE bool extendStep(int direction);
    /// Opens the full view of the block the cursor is on; nothing on an end.
    Q_INVOKABLE bool openCursor();
    /// Turns the cursor's block off or on, written as the strip's switch writes it.
    Q_INVOKABLE bool toggleCursor();
    /// Takes the cursor's block out of the rig: "Remove block".
    Q_INVOKABLE bool removeCursor();
    /// Adds a block of `kind` (its name in the native format) after the card
    /// the cursor is on: into the cable that leaves it; after the input for
    /// the input, last for the output or no cursor: "Add block". The block
    /// becomes the cursor's.
    Q_INVOKABLE bool addAfterCursor(const QString& kind);
    /// The kinds of block the bar offers, each a map of `kind` (its name in
    /// the native format), `name` and `category` (a BoardCategory as a number),
    /// by category and then by name; a split and a mix are not among them, a
    /// path is added as a whole.
    Q_INVOKABLE [[nodiscard]] static QVariantList blockKinds();
    /// The categories' names, in the order of BoardCategory.
    Q_INVOKABLE [[nodiscard]] static QStringList categoryNames();
    /// The places on card `node` where a cable may be taken or dropped: each a
    /// map of `x`, `y` (on the board), `input`, `port` and `used`.
    Q_INVOKABLE [[nodiscard]] QVariantList pinsOf(int node) const;
    /// How many times the cards or the cables changed shape: a card came,
    /// went or moved, or a cable changed. A drag in course is given up when it
    /// does.
    [[nodiscard]] int revision() const noexcept { return revision_; }

    // ---- QAbstractListModel ----------------------------------------------------------------
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void editorChanged();
    void metricsChanged();
    void sizeChanged();
    void blocksChanged();
    void cursorChanged();
    /// The cards or the cables moved, came, went or turned into another
    /// kind of signal (one or two lines): the cables are to be drawn again.
    void cablesChanged();
    /// The cards or the cables changed shape (revision()).
    void revisionChanged();

private:
    /// What a card keeps: all the model answers of a row.
    struct Card {
        BoardRole role = BoardRole::Block;
        core::RigBlockId id = 0;
        int row = -1;
        core::EffectKind kind = core::EffectKind::Utility;
        bool bypassed = false;
        bool audible = false;
        bool moves = false;
        bool missing = false;
        float x = 0.0f;
        float y = 0.0f;
        QString speech;

        friend bool operator==(const Card&, const Card&) = default;
    };
    /// Which card: an end, or a block by its identifier.
    struct Key {
        BoardRole role = BoardRole::Block;
        core::RigBlockId id = 0;

        friend bool operator==(const Key&, const Key&) = default;
    };
    [[nodiscard]] static Key keyOf(const Card& card) noexcept { return {card.role, card.id}; }

    void setMetric(float BoardMetrics::* member, qreal value);
    /// Reads the editor's rig again and tells the views what differs.
    void refresh();
    /// What the cards of `board` are, with the editor's rows for their state.
    [[nodiscard]] std::vector<Card> cardsOf(const core::Rig& rig, const RigBoard& board) const;
    /// Makes the rows `fresh`: removals first, then each place in order takes
    /// a row that stands there, moves one in or makes one; rows that differ
    /// are told as changed.
    void apply(std::vector<Card> fresh);
    /// The cursor follows the editor's current block, or stays on its end.
    void followEditor();
    /// Tells the views which cards are chosen together, when that changed or
    /// `force` (the rows moved).
    void refreshRange(bool force);
    /// The costs or the clips changed: the cards say so.
    void refreshCosts();
    [[nodiscard]] std::optional<std::size_t> neighbour(int direction) const;
    void moveCursorTo(std::optional<Key> key);
    [[nodiscard]] QString nameOf(const Card& card) const;
    [[nodiscard]] static QString nameOfKind(core::EffectKind kind);

    QPointer<RigEditor> editor_;
    std::vector<Card> cards_;
    RigBoard board_;
    std::vector<CableRoute> routes_;
    BoardMetrics metrics_;
    BoardPoint size_;
    std::optional<Key> cursorKey_;
    int cursor_ = -1;
    int rangeFrom_ = -1;
    int rangeTo_ = -1;
    QRectF cursorRect_;
    int routed_ = 0;
    int revision_ = 0;
    // What the cables were routed from, to tell whether an edit moved any.
    struct Shape {
        std::size_t from = 0;
        std::size_t to = 0;
        std::uint8_t fromPort = 0;
        std::uint8_t toPort = 0;
        std::int32_t runRow = 0;
        bool stereo = false;
        bool summed = false;

        friend bool operator==(const Shape&, const Shape&) = default;
    };
    std::vector<Shape> drawn_;
    QList<QMetaObject::Connection> connections_;
};

} // namespace ghostnote::app
