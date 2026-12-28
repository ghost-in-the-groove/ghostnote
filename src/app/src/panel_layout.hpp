// SPDX-License-Identifier: AGPL-3.0-or-later
// Where each panel of the window docks, which one each edge shows, and which
// panels show in a window of their own (ADR-0421).
#pragma once

#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ghostnote::app {

class PanelLayout;

/// An edge of the score where panels dock: "left", "right" or "bottom". It
/// shows one of the panels docked in it at a time, or none; its rail holds a
/// button for each of its panels, in their order.
class PanelPlace : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name CONSTANT)
    /// Its panels in their order, those in a window of their own included:
    /// it is where they go back to.
    Q_PROPERTY(QStringList panels READ panels NOTIFY panelsChanged)
    /// Whether it shows a panel.
    Q_PROPERTY(bool open READ open WRITE setOpen NOTIFY openChanged)
    /// The panel it shows, or shows once it opens: one of its panels docked
    /// in it; "" while it has none.
    Q_PROPERTY(QString chosen READ chosen WRITE setChosen NOTIFY chosenChanged)
    /// The panel it shows now: `chosen` while open, "" otherwise.
    Q_PROPERTY(QString shown READ shown NOTIFY shownChanged)
    /// The panel on screen there: `shown`, unless it shows only with a song and
    /// none is open.
    Q_PROPERTY(QString visiblePanel READ visiblePanel NOTIFY visiblePanelChanged)
    /// The last one that was on screen, which stays while the edge closes.
    Q_PROPERTY(QString heldPanel READ heldPanel NOTIFY heldPanelChanged)
    /// At the left or the right, the width of `heldPanel`, in pixels: the one
    /// chosen for it or its own, both sides squeezed alike where they would
    /// leave the score no room; 0 at the bottom and while it has held none.
    Q_PROPERTY(int width READ width NOTIFY widthChanged)

public:
    PanelPlace(PanelLayout& layout, QString name);

    [[nodiscard]] QString name() const { return name_; }
    [[nodiscard]] QStringList panels() const { return panels_; }
    [[nodiscard]] bool open() const noexcept { return open_; }
    void setOpen(bool open);
    [[nodiscard]] QString chosen() const { return chosen_; }
    void setChosen(const QString& panel);
    [[nodiscard]] QString shown() const { return open_ ? chosen_ : QString(); }
    [[nodiscard]] QString visiblePanel() const { return visible_; }
    [[nodiscard]] QString heldPanel() const { return held_; }
    [[nodiscard]] int width() const noexcept { return width_; }

signals:
    void panelsChanged();
    void openChanged();
    void chosenChanged();
    void shownChanged();
    void visiblePanelChanged();
    void heldPanelChanged();
    void widthChanged();

private:
    friend class PanelLayout;
    PanelLayout& layout_;
    QString name_;
    // What it last announced (PanelLayout::publish()).
    QStringList panels_;
    bool open_ = false;
    QString chosen_;
    QString visible_;
    QString held_;
    int width_ = 0;
};

/// One panel: the edge it docks at, whether it shows, and whether it shows in
/// a window of its own instead.
class PanelEntry : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name CONSTANT)
    /// It shows only with a song open.
    Q_PROPERTY(bool needsSong READ needsSong CONSTANT)
    /// The edge it docks at, and goes back to from its window.
    Q_PROPERTY(QString place READ place NOTIFY placeChanged)
    /// Whether it shows, docked or in its window. Hidden, a panel in a window
    /// of its own goes back to its edge, hidden.
    Q_PROPERTY(bool open READ open WRITE setOpen NOTIFY openChanged)
    /// It shows in a window of its own.
    Q_PROPERTY(bool detached READ detached NOTIFY detachedChanged)
    /// It shows at its edge: open and not in a window of its own.
    Q_PROPERTY(bool docked READ docked NOTIFY dockedChanged)
    /// The width chosen for it at the left or the right, in pixels; 0 for its
    /// own.
    Q_PROPERTY(int width READ width WRITE setWidth NOTIFY widthChanged)
    /// The width it shows with, or would, at the left or the right beside what
    /// the other side shows (PanelPlace::width); 0 at the bottom. It is its own
    /// also while the edge shows another panel, so that what is hidden is not
    /// laid out for that one's width.
    Q_PROPERTY(int sideWidth READ sideWidth NOTIFY sideWidthChanged)
    /// Where its window was last, on the desktop; invalid until it has had
    /// one.
    Q_PROPERTY(QRect windowGeometry READ windowGeometry WRITE setWindowGeometry NOTIFY
                   windowGeometryChanged)
    /// The least width it takes at a side.
    Q_PROPERTY(int minimumWidth READ minimumWidth WRITE setMinimumWidth NOTIFY measuresChanged)
    /// Its width at a side before one is chosen; 0 for one that follows the
    /// window's width.
    Q_PROPERTY(int ownWidth READ ownWidth WRITE setOwnWidth NOTIFY measuresChanged)
    /// Squeezed narrower than this, it closes down to its minimum; 0 for never.
    Q_PROPERTY(int narrowestOpen READ narrowestOpen WRITE setNarrowestOpen NOTIFY measuresChanged)

public:
    PanelEntry(PanelLayout& layout, std::size_t index, QString name);

    [[nodiscard]] QString name() const { return name_; }
    [[nodiscard]] bool needsSong() const noexcept;
    [[nodiscard]] QString place() const { return place_; }
    [[nodiscard]] bool open() const noexcept { return open_; }
    void setOpen(bool open);
    [[nodiscard]] bool detached() const noexcept { return detached_; }
    [[nodiscard]] bool docked() const noexcept { return open_ && !detached_; }
    [[nodiscard]] int width() const noexcept { return width_; }
    void setWidth(int width);
    [[nodiscard]] int sideWidth() const noexcept { return sideWidth_; }
    [[nodiscard]] QRect windowGeometry() const { return windowGeometry_; }
    void setWindowGeometry(const QRect& geometry);
    [[nodiscard]] int minimumWidth() const;
    void setMinimumWidth(int width);
    [[nodiscard]] int ownWidth() const;
    void setOwnWidth(int width);
    [[nodiscard]] int narrowestOpen() const;
    void setNarrowestOpen(int width);

signals:
    void placeChanged();
    void openChanged();
    void detachedChanged();
    void dockedChanged();
    void widthChanged();
    void sideWidthChanged();
    void windowGeometryChanged();
    void measuresChanged();

private:
    friend class PanelLayout;
    PanelLayout& layout_;
    std::size_t index_;
    QString name_;
    // What it last announced (PanelLayout::publish()).
    QString place_;
    bool open_ = false;
    bool detached_ = false;
    bool docked_ = false;
    int width_ = 0;
    int sideWidth_ = 0;
    QRect windowGeometry_;
};

/// The panels of the window and where they are (ADR-0421). Each panel docks
/// at one edge of the score (the left, the right or the bottom), in an order,
/// and may be moved to another one or taken into a window of its own. Each
/// edge shows one of its docked panels at a time; a panel's window, closed,
/// sends it back to its edge, hidden. In a window that is not `roomy`, the
/// left and the right do not both show: opening one closes the other.
///
/// The panels are known here, each in one row (`kPanels`): the edge it starts
/// at, its widths at a side and the size of its window.
///
/// `state` holds all of it as text for the window's state: read back, a
/// panel it does not name docks where it starts, and what it names that is
/// not known is left out.
class PanelLayout : public QObject {
    Q_OBJECT
    Q_PROPERTY(PanelPlace* left READ left CONSTANT)
    Q_PROPERTY(PanelPlace* right READ right CONSTANT)
    Q_PROPERTY(PanelPlace* bottom READ bottom CONSTANT)
    Q_PROPERTY(PanelEntry* noteEffects READ noteEffects CONSTANT)
    Q_PROPERTY(PanelEntry* song READ song CONSTANT)
    Q_PROPERTY(PanelEntry* chat READ chat CONSTANT)
    Q_PROPERTY(PanelEntry* track READ track CONSTANT)
    Q_PROPERTY(PanelEntry* tuner READ tuner CONSTANT)
    Q_PROPERTY(PanelEntry* tracks READ tracks CONSTANT)
    Q_PROPERTY(PanelEntry* pianoRoll READ pianoRoll CONSTANT)
    Q_PROPERTY(PanelEntry* instrument READ instrument CONSTANT)
    Q_PROPERTY(PanelEntry* rig READ rig CONSTANT)
    Q_PROPERTY(PanelEntry* effects READ effects CONSTANT)
    /// Which tracks the score shows (ADR-0492).
    Q_PROPERTY(PanelEntry* sight READ sight CONSTANT)
    /// Every panel's name, in the order they are listed.
    Q_PROPERTY(QStringList names READ names CONSTANT)
    /// The panels in a window of their own, in the order they went into it.
    Q_PROPERTY(QStringList detached READ detachedPanels NOTIFY detachedPanelsChanged)
    /// Wide enough for a panel at the left and one at the right.
    Q_PROPERTY(bool roomy READ roomy WRITE setRoomy NOTIFY roomyChanged)
    /// The window's width, which the sides share with the score.
    Q_PROPERTY(int viewWidth READ viewWidth WRITE setViewWidth NOTIFY viewWidthChanged)
    /// What the two sides may take together: the rails and the score keep the
    /// rest. A narrowed window leaves the chosen widths as they are.
    Q_PROPERTY(int sideBudget READ sideBudget NOTIFY viewWidthChanged)
    /// A song is open.
    Q_PROPERTY(bool hasSong READ hasSong WRITE setHasSong NOTIFY hasSongChanged)
    /// All of it as text, for the window's state.
    Q_PROPERTY(QString state READ state WRITE setState NOTIFY stateChanged)

public:
    /// The edges, in the order of `kPlaceNames`.
    enum class Place : std::uint8_t { left, right, bottom };
    static constexpr std::array<const char*, 3> kPlaceNames{"left", "right", "bottom"};

    /// The least and the most width kept for a panel at the left or the right.
    static constexpr int kNarrowest = 200;
    /// The least of the note effects, which close down to a strip (ADR-0477).
    static constexpr int kStrip = 48;
    static constexpr int kWidest = 1600;

    /// What a panel is.
    struct Kind {
        const char* name;
        Place place;      ///< the edge it starts at
        int minimumWidth; ///< the least it takes at a side
        int width;        ///< at a side before one is chosen; 0: it follows the window's
        int windowWidth;  ///< of its own window at first; 0: its own width and a margin
        int windowHeight;
        bool needsSong; ///< it shows only with a song open
    };
    static constexpr std::array<Kind, 11> kPanels{{
        {"note-effects", Place::left, kStrip, 332, 0, 640, true},
        {"song", Place::right, 280, 320, 0, 680, true},
        {"track", Place::right, 280, 320, 0, 680, true},
        {"tuner", Place::right, 280, 0, 440, 600, false},
        {"tracks", Place::bottom, kNarrowest, 440, 760, 400, true},
        {"piano-roll", Place::bottom, kNarrowest, 440, 760, 400, true},
        {"instrument", Place::bottom, kNarrowest, 440, 760, 400, true},
        {"rig", Place::bottom, kNarrowest, 440, 760, 400, true},
        {"effects", Place::bottom, kNarrowest, 440, 760, 400, true},
        {"chat", Place::right, kNarrowest, 440, 420, 660, true},
        {"sight", Place::left, 68, 296, 0, 640, true},
    }};

    explicit PanelLayout(QObject* parent = nullptr);

    [[nodiscard]] PanelPlace* left() const { return places_[0]; }
    [[nodiscard]] PanelPlace* right() const { return places_[1]; }
    [[nodiscard]] PanelPlace* bottom() const { return places_[2]; }
    [[nodiscard]] PanelEntry* noteEffects() const { return entries_[0]; }
    [[nodiscard]] PanelEntry* song() const { return entries_[1]; }
    [[nodiscard]] PanelEntry* track() const { return entries_[2]; }
    [[nodiscard]] PanelEntry* tuner() const { return entries_[3]; }
    [[nodiscard]] PanelEntry* tracks() const { return entries_[4]; }
    [[nodiscard]] PanelEntry* pianoRoll() const { return entries_[5]; }
    [[nodiscard]] PanelEntry* instrument() const { return entries_[6]; }
    [[nodiscard]] PanelEntry* rig() const { return entries_[7]; }
    [[nodiscard]] PanelEntry* effects() const { return entries_[8]; }
    [[nodiscard]] PanelEntry* chat() const { return entries_[9]; }
    [[nodiscard]] PanelEntry* sight() const { return entries_[10]; }
    [[nodiscard]] QStringList names() const;
    [[nodiscard]] QStringList detachedPanels() const { return detachedPanels_; }
    [[nodiscard]] bool roomy() const noexcept { return roomy_; }
    void setRoomy(bool roomy);
    [[nodiscard]] int viewWidth() const noexcept { return viewWidth_; }
    void setViewWidth(int width);
    [[nodiscard]] int sideBudget() const noexcept;
    [[nodiscard]] bool hasSong() const noexcept { return hasSong_; }
    void setHasSong(bool hasSong);
    [[nodiscard]] QString state() const;
    void setState(const QString& state);

    /// Panel `name`, or null for a name not known.
    Q_INVOKABLE ghostnote::app::PanelEntry* panel(const QString& name) const;
    /// Edge `name`, or null for a name not known.
    Q_INVOKABLE ghostnote::app::PanelPlace* place(const QString& name) const;

    /// Shows panel `name`: in its window if it has one, otherwise at its edge
    /// instead of the panel the edge showed.
    Q_INVOKABLE void show(const QString& name);
    /// Hides panel `name`; one in a window of its own goes back to its edge.
    Q_INVOKABLE void hide(const QString& name);
    Q_INVOKABLE void toggle(const QString& name);
    /// Docks panel `name` at edge `place`, before the panel at `index` there
    /// (at the end for -1 or past it): shown there if it showed at its edge,
    /// and kept in its window if it has one.
    Q_INVOKABLE void moveTo(const QString& name, const QString& place, int index = -1);
    /// Shows panel `name` in a window of its own; its edge, if it showed it,
    /// closes.
    Q_INVOKABLE void detach(const QString& name);
    /// Puts panel `name` back at its edge from its window, shown.
    Q_INVOKABLE void dock(const QString& name);
    /// Every panel back at the edge it starts at, in the first order, as wide
    /// as its own; the windows close. Which edges show stays.
    Q_INVOKABLE void reset();
    /// `rect`, a window's place and size on the desktop, moved onto the
    /// screens as the main window is when it opens (WindowState::placed);
    /// `rect` itself when there is no screen.
    Q_INVOKABLE QRect onScreen(const QRect& rect) const;
    /// The size of panel `name`'s window the first time it has one.
    Q_INVOKABLE QSize firstSize(const QString& name) const;

signals:
    /// Panel `name` was asked for, whether or not it showed already: a lower
    /// panel folded to its tabs unfolds (ADR-0488).
    void asked(const QString& name);
    void detachedPanelsChanged();
    void roomyChanged();
    void viewWidthChanged();
    void hasSongChanged();
    void stateChanged();

private:
    friend class PanelPlace;
    friend class PanelEntry;

    // What is kept: per panel, its edge, its window and its sizes; per
    // edge, its order, the panel it shows and whether it is open.
    struct PanelData {
        Place place = Place::left;
        bool detached = false;
        int width = 0;
        QRect windowGeometry{};
    };
    struct PlaceData {
        std::vector<std::size_t> order;
        std::optional<std::size_t> chosen;
        bool open = false;
    };
    // What the window measured of a panel, which no reset takes back.
    struct Measures {
        int minimumWidth = 0;
        int ownWidth = 0;
        int narrowestOpen = 0;
    };

    [[nodiscard]] std::optional<std::size_t> indexOf(const QString& name) const;
    [[nodiscard]] static std::optional<Place> placeNamed(const QString& name);
    [[nodiscard]] PlaceData& at(Place place) { return data_[static_cast<std::size_t>(place)]; }
    [[nodiscard]] bool isOpen(std::size_t panel) const;
    void showAt(std::size_t panel);
    void hideAt(std::size_t panel);
    /// The first panel docked (not in a window) at `place`, if any.
    [[nodiscard]] std::optional<std::size_t> firstDocked(Place place) const;
    /// Keeps each edge's choice one of its docked panels, closing an edge
    /// left with none.
    void settle();
    void openPlace(Place place);
    void setPlaceOpen(Place place, bool open);
    void setChosen(Place place, const QString& name);
    void setPanelOpen(std::size_t panel, bool open);
    void setWidth(std::size_t panel, int width);
    void setWindowGeometry(std::size_t panel, const QRect& geometry);
    void setMeasure(std::size_t panel, int Measures::* measure, int value);
    void setDefaults();
    /// The width of `panel` at a side, with all the room it asks.
    [[nodiscard]] int sideWidth(std::size_t panel) const;
    /// The width of `panel` beside `other` on the other side.
    [[nodiscard]] int fittedWidth(std::optional<std::size_t> panel,
                                  std::optional<std::size_t> other) const;
    /// Brings what the edges show and how wide up to date; adds what changed
    /// to `changes`.
    void settleSides(std::vector<std::function<void()>>& changes);
    void publishSides();
    /// Announces what changed since it last did.
    void publish();

    std::array<PanelData, kPanels.size()> panels_{};
    std::array<PlaceData, kPlaceNames.size()> data_{};
    std::array<Measures, kPanels.size()> measures_{};
    std::vector<std::size_t> detachOrder_;
    std::array<PanelPlace*, kPlaceNames.size()> places_{};
    std::array<PanelEntry*, kPanels.size()> entries_{};
    QStringList detachedPanels_;
    bool roomy_ = true;
    int viewWidth_ = 0;
    bool hasSong_ = false;
    QString published_; ///< `state` as last announced
};

} // namespace ghostnote::app
