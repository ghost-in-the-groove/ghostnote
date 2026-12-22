// SPDX-License-Identifier: AGPL-3.0-or-later
// Where each panel of the window docks, which one each edge shows, and which
// panels show in a window of their own (ADR-0421).
#pragma once

#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>

#include <array>
#include <cstddef>
#include <cstdint>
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

public:
    PanelPlace(PanelLayout& layout, QString name);

    [[nodiscard]] QString name() const { return name_; }
    [[nodiscard]] QStringList panels() const { return panels_; }
    [[nodiscard]] bool open() const noexcept { return open_; }
    void setOpen(bool open);
    [[nodiscard]] QString chosen() const { return chosen_; }
    void setChosen(const QString& panel);
    [[nodiscard]] QString shown() const { return open_ ? chosen_ : QString(); }

signals:
    void panelsChanged();
    void openChanged();
    void chosenChanged();
    void shownChanged();

private:
    friend class PanelLayout;
    PanelLayout& layout_;
    QString name_;
    // What it last announced (PanelLayout::publish()).
    QStringList panels_;
    bool open_ = false;
    QString chosen_;
};

/// One panel: the edge it docks at, whether it shows, and whether it shows in
/// a window of its own instead.
class PanelEntry : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name CONSTANT)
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
    /// Where its window was last, on the desktop; invalid until it has had
    /// one.
    Q_PROPERTY(QRect windowGeometry READ windowGeometry WRITE setWindowGeometry NOTIFY
                   windowGeometryChanged)

public:
    PanelEntry(PanelLayout& layout, std::size_t index, QString name);

    [[nodiscard]] QString name() const { return name_; }
    [[nodiscard]] QString place() const { return place_; }
    [[nodiscard]] bool open() const noexcept { return open_; }
    void setOpen(bool open);
    [[nodiscard]] bool detached() const noexcept { return detached_; }
    [[nodiscard]] bool docked() const noexcept { return open_ && !detached_; }
    [[nodiscard]] int width() const noexcept { return width_; }
    void setWidth(int width);
    [[nodiscard]] QRect windowGeometry() const { return windowGeometry_; }
    void setWindowGeometry(const QRect& geometry);

signals:
    void placeChanged();
    void openChanged();
    void detachedChanged();
    void dockedChanged();
    void widthChanged();
    void windowGeometryChanged();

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
    QRect windowGeometry_;
};

/// The panels of the window and where they are (ADR-0421). Each panel docks
/// at one edge of the score (the left, the right or the bottom), in an order,
/// and may be moved to another one or taken into a window of its own. Each
/// edge shows one of its docked panels at a time; a panel's window, closed,
/// sends it back to its edge, hidden. In a window that is not `roomy`, the
/// left and the right do not both show: opening one closes the other.
///
/// The panels are known here, each with the edge it starts at:
/// "note-effects" at the left; "song", "track", "tuner" and "chat" at the right; "tracks",
/// "piano-roll", "instrument", "rig" and "effects" at the bottom.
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
    /// Every panel's name, in the order they are listed.
    Q_PROPERTY(QStringList names READ names CONSTANT)
    /// The panels in a window of their own, in the order they went into it.
    Q_PROPERTY(QStringList detached READ detachedPanels NOTIFY detachedPanelsChanged)
    /// Wide enough for a panel at the left and one at the right.
    Q_PROPERTY(bool roomy READ roomy WRITE setRoomy NOTIFY roomyChanged)
    /// All of it as text, for the window's state.
    Q_PROPERTY(QString state READ state WRITE setState NOTIFY stateChanged)

public:
    /// The edges, in the order of `kPlaceNames`.
    enum class Place : std::uint8_t { left, right, bottom };
    static constexpr std::array<const char*, 3> kPlaceNames{"left", "right", "bottom"};

    /// A panel and the edge it starts at.
    struct Home {
        const char* name;
        Place place;
    };
    static constexpr std::array<Home, 10> kPanels{{
        {"note-effects", Place::left},
        {"song", Place::right},
        {"track", Place::right},
        {"tuner", Place::right},
        {"tracks", Place::bottom},
        {"piano-roll", Place::bottom},
        {"instrument", Place::bottom},
        {"rig", Place::bottom},
        {"effects", Place::bottom},
        {"chat", Place::right},
    }};
    /// The least and the most width kept for a panel at the left or the right.
    static constexpr int kNarrowest = 200;
    /// The least of the note effects, which close down to a strip (ADR-0477).
    static constexpr int kStrip = 48;
    static constexpr int kWidest = 1600;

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
    [[nodiscard]] QStringList names() const;
    [[nodiscard]] QStringList detachedPanels() const { return detachedPanels_; }
    [[nodiscard]] bool roomy() const noexcept { return roomy_; }
    void setRoomy(bool roomy);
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

signals:
    void detachedPanelsChanged();
    void roomyChanged();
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
    void setDefaults();
    /// Announces what changed since it last did.
    void publish();

    std::array<PanelData, kPanels.size()> panels_{};
    std::array<PlaceData, kPlaceNames.size()> data_{};
    std::vector<std::size_t> detachOrder_;
    std::array<PanelPlace*, kPlaceNames.size()> places_{};
    std::array<PanelEntry*, kPanels.size()> entries_{};
    QStringList detachedPanels_;
    bool roomy_ = true;
    QString published_; ///< `state` as last announced
};

} // namespace ghostnote::app
