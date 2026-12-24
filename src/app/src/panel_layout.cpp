// SPDX-License-Identifier: AGPL-3.0-or-later
#include "panel_layout.hpp"

#include "window_state.hpp"
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QScreen>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ghostnote::app {

namespace {

const QString kPlaces = QStringLiteral("places");
const QString kPanelsKey = QStringLiteral("panels");
const QString kChosen = QStringLiteral("chosen");
const QString kOpen = QStringLiteral("open");
const QString kWindows = QStringLiteral("windows");
const QString kWidth = QStringLiteral("width");
const QString kGeometry = QStringLiteral("geometry");

// The panel each edge shows once it opens, at first.
constexpr std::array<std::size_t, 3> kFirstChosen{0, 1, 5};

QJsonArray rectArray(const QRect& rect) {
    return QJsonArray{rect.x(), rect.y(), rect.width(), rect.height()};
}

QRect arrayRect(const QJsonValue& value) {
    const QJsonArray array = value.toArray();
    if (array.size() != 4) {
        return {};
    }
    const QRect rect(array.at(0).toInt(), array.at(1).toInt(), array.at(2).toInt(),
                     array.at(3).toInt());
    return rect.width() > 0 && rect.height() > 0 ? rect : QRect();
}

// The margin of a panel's first window round the panel's own width.
constexpr int kWindowMargin = 20;

int keptWidth(std::size_t panel, int width) {
    const int narrowest =
        std::min(PanelLayout::kPanels[panel].minimumWidth, PanelLayout::kNarrowest);
    return width <= 0 ? 0 : std::clamp(width, narrowest, PanelLayout::kWidest);
}

} // namespace

PanelPlace::PanelPlace(PanelLayout& layout, QString name)
    : QObject(&layout), layout_(layout), name_(std::move(name)) {}

void PanelPlace::setOpen(bool open) {
    const auto place = PanelLayout::placeNamed(name_);
    if (place.has_value()) {
        layout_.setPlaceOpen(*place, open);
    }
}

void PanelPlace::setChosen(const QString& panel) {
    const auto place = PanelLayout::placeNamed(name_);
    if (place.has_value()) {
        layout_.setChosen(*place, panel);
    }
}

PanelEntry::PanelEntry(PanelLayout& layout, std::size_t index, QString name)
    : QObject(&layout), layout_(layout), index_(index), name_(std::move(name)) {}

void PanelEntry::setOpen(bool open) {
    layout_.setPanelOpen(index_, open);
}

void PanelEntry::setWidth(int width) {
    layout_.setWidth(index_, width);
}

void PanelEntry::setWindowGeometry(const QRect& geometry) {
    layout_.setWindowGeometry(index_, geometry);
}

int PanelEntry::minimumWidth() const {
    return layout_.measures_[index_].minimumWidth;
}

void PanelEntry::setMinimumWidth(int width) {
    layout_.setMeasure(index_, &PanelLayout::Measures::minimumWidth, width);
}

int PanelEntry::ownWidth() const {
    return layout_.measures_[index_].ownWidth;
}

void PanelEntry::setOwnWidth(int width) {
    layout_.setMeasure(index_, &PanelLayout::Measures::ownWidth, width);
}

int PanelEntry::narrowestOpen() const {
    return layout_.measures_[index_].narrowestOpen;
}

void PanelEntry::setNarrowestOpen(int width) {
    layout_.setMeasure(index_, &PanelLayout::Measures::narrowestOpen, width);
}

PanelLayout::PanelLayout(QObject* parent) : QObject(parent) {
    for (std::size_t at = 0; at < kPlaceNames.size(); ++at) {
        places_[at] = new PanelPlace(*this, QString::fromLatin1(kPlaceNames[at]));
    }
    for (std::size_t at = 0; at < kPanels.size(); ++at) {
        entries_[at] = new PanelEntry(*this, at, QString::fromLatin1(kPanels[at].name));
        measures_[at] = {.minimumWidth = kPanels[at].minimumWidth, .ownWidth = kPanels[at].width};
    }
    setDefaults();
    publish();
}

QStringList PanelLayout::names() const {
    QStringList names;
    names.reserve(static_cast<qsizetype>(kPanels.size()));
    for (const Kind& kind : kPanels) {
        names.append(QString::fromLatin1(kind.name));
    }
    return names;
}

std::optional<std::size_t> PanelLayout::indexOf(const QString& name) const {
    for (std::size_t at = 0; at < kPanels.size(); ++at) {
        if (name == QLatin1StringView(kPanels[at].name)) {
            return at;
        }
    }
    return std::nullopt;
}

std::optional<PanelLayout::Place> PanelLayout::placeNamed(const QString& name) {
    for (std::size_t at = 0; at < kPlaceNames.size(); ++at) {
        if (name == QLatin1StringView(kPlaceNames[at])) {
            return static_cast<Place>(at);
        }
    }
    return std::nullopt;
}

PanelEntry* PanelLayout::panel(const QString& name) const {
    const auto index = indexOf(name);
    return index.has_value() ? entries_[*index] : nullptr;
}

PanelPlace* PanelLayout::place(const QString& name) const {
    const auto at = placeNamed(name);
    return at.has_value() ? places_[static_cast<std::size_t>(*at)] : nullptr;
}

bool PanelLayout::isOpen(std::size_t panel) const {
    const PanelData& data = panels_[panel];
    if (data.detached) {
        return true;
    }
    const PlaceData& place = data_[static_cast<std::size_t>(data.place)];
    return place.open && place.chosen == panel;
}

std::optional<std::size_t> PanelLayout::firstDocked(Place place) const {
    for (const std::size_t panel : data_[static_cast<std::size_t>(place)].order) {
        if (!panels_[panel].detached) {
            return panel;
        }
    }
    return std::nullopt;
}

void PanelLayout::settle() {
    for (std::size_t at = 0; at < data_.size(); ++at) {
        PlaceData& place = data_[at];
        const auto chosen = place.chosen;
        const bool valid = chosen.has_value() && !panels_[*chosen].detached &&
                           std::ranges::find(place.order, *chosen) != place.order.end();
        if (!valid) {
            place.chosen = firstDocked(static_cast<Place>(at));
        }
        if (!place.chosen.has_value()) {
            place.open = false;
        }
    }
}

void PanelLayout::openPlace(Place place) {
    PlaceData& data = at(place);
    if (!data.chosen.has_value()) {
        return;
    }
    data.open = true;
    if (!roomy_ && place != Place::bottom) {
        at(place == Place::left ? Place::right : Place::left).open = false;
    }
}

void PanelLayout::showAt(std::size_t panel) {
    PanelData& data = panels_[panel];
    if (data.detached) {
        return;
    }
    at(data.place).chosen = panel;
    openPlace(data.place);
}

void PanelLayout::hideAt(std::size_t panel) {
    PanelData& data = panels_[panel];
    if (data.detached) {
        data.detached = false;
        std::erase(detachOrder_, panel);
        return;
    }
    PlaceData& place = at(data.place);
    if (place.open && place.chosen == panel) {
        place.open = false;
    }
}

void PanelLayout::show(const QString& name) {
    if (const auto panel = indexOf(name)) {
        setPanelOpen(*panel, true);
    }
}

void PanelLayout::hide(const QString& name) {
    if (const auto panel = indexOf(name)) {
        hideAt(*panel);
        settle();
        publish();
    }
}

void PanelLayout::toggle(const QString& name) {
    if (const auto panel = indexOf(name)) {
        setPanelOpen(*panel, !isOpen(*panel));
    }
}

void PanelLayout::moveTo(const QString& name, const QString& placeName, int index) {
    const auto panel = indexOf(name);
    const auto place = placeNamed(placeName);
    if (!panel.has_value() || !place.has_value()) {
        return;
    }
    PanelData& data = panels_[*panel];
    const bool shownDocked = !data.detached && isOpen(*panel);
    PlaceData& from = at(data.place);
    std::erase(from.order, *panel);
    if (from.chosen == *panel) {
        from.chosen.reset();
        if (shownDocked) {
            from.open = false;
        }
    }
    PlaceData& to = at(*place);
    const auto before =
        index < 0 ? to.order.size() : std::min(static_cast<std::size_t>(index), to.order.size());
    to.order.insert(to.order.begin() + static_cast<std::ptrdiff_t>(before), *panel);
    data.place = *place;
    settle();
    if (shownDocked) {
        showAt(*panel);
    }
    publish();
    if (shownDocked) {
        emit asked(name);
    }
}

void PanelLayout::detach(const QString& name) {
    const auto panel = indexOf(name);
    if (!panel.has_value() || panels_[*panel].detached) {
        return;
    }
    hideAt(*panel);
    panels_[*panel].detached = true;
    detachOrder_.push_back(*panel);
    settle();
    publish();
}

void PanelLayout::dock(const QString& name) {
    const auto panel = indexOf(name);
    if (!panel.has_value()) {
        return;
    }
    if (panels_[*panel].detached) {
        panels_[*panel].detached = false;
        std::erase(detachOrder_, *panel);
    }
    showAt(*panel);
    settle();
    publish();
}

void PanelLayout::reset() {
    std::array<std::optional<std::size_t>, kPlaceNames.size()> chosen{};
    std::array<bool, kPlaceNames.size()> open{};
    for (std::size_t at = 0; at < data_.size(); ++at) {
        chosen[at] = data_[at].chosen;
        open[at] = data_[at].open;
    }
    std::array<QRect, kPanels.size()> windows{};
    for (std::size_t at = 0; at < panels_.size(); ++at) {
        windows[at] = panels_[at].windowGeometry;
    }
    setDefaults();
    for (std::size_t at = 0; at < data_.size(); ++at) {
        PlaceData& place = data_[at];
        if (chosen[at].has_value() &&
            std::ranges::find(place.order, *chosen[at]) != place.order.end()) {
            place.chosen = chosen[at];
        }
        place.open = open[at];
    }
    for (std::size_t at = 0; at < panels_.size(); ++at) {
        panels_[at].windowGeometry = windows[at];
    }
    settle();
    publish();
}

QRect PanelLayout::onScreen(const QRect& rect) const {
    const QList<QScreen*> screens = QGuiApplication::screens();
    std::vector<QRect> free;
    if (QScreen* primary = QGuiApplication::primaryScreen()) {
        free.push_back(primary->availableGeometry());
    }
    for (QScreen* screen : screens) {
        if (screen != QGuiApplication::primaryScreen()) {
            free.push_back(screen->availableGeometry());
        }
    }
    const QRect placed = WindowState::placed(rect, free);
    return placed.isValid() ? placed : rect;
}

void PanelLayout::setDefaults() {
    for (std::size_t at = 0; at < data_.size(); ++at) {
        data_[at] = PlaceData{};
        data_[at].chosen = kFirstChosen[at];
    }
    for (std::size_t at = 0; at < kPanels.size(); ++at) {
        panels_[at] = PanelData{.place = kPanels[at].place};
        data_[static_cast<std::size_t>(kPanels[at].place)].order.push_back(at);
    }
    data_[static_cast<std::size_t>(Place::left)].open = true;
    detachOrder_.clear();
}

void PanelLayout::setPlaceOpen(Place place, bool open) {
    if (open) {
        openPlace(place);
    } else {
        at(place).open = false;
    }
    settle();
    publish();
}

void PanelLayout::setChosen(Place place, const QString& name) {
    const auto panel = indexOf(name);
    if (!panel.has_value() || panels_[*panel].place != place || panels_[*panel].detached) {
        return;
    }
    at(place).chosen = *panel;
    publish();
}

void PanelLayout::setPanelOpen(std::size_t panel, bool open) {
    if (open) {
        showAt(panel);
    } else {
        hideAt(panel);
    }
    settle();
    publish();
    if (open) {
        emit asked(QString::fromLatin1(kPanels[panel].name));
    }
}

void PanelLayout::setWidth(std::size_t panel, int width) {
    panels_[panel].width = keptWidth(panel, width);
    publish();
}

void PanelLayout::setWindowGeometry(std::size_t panel, const QRect& geometry) {
    panels_[panel].windowGeometry =
        geometry.width() > 0 && geometry.height() > 0 ? geometry : QRect();
    publish();
}

void PanelLayout::setRoomy(bool roomy) {
    if (roomy == roomy_) {
        return;
    }
    roomy_ = roomy;
    // Narrowed with both sides open, the window keeps the right one.
    if (!roomy_ && at(Place::left).open && at(Place::right).open) {
        at(Place::left).open = false;
    }
    emit roomyChanged();
    publish();
}

void PanelLayout::setMeasure(std::size_t panel, int Measures::* measure, int value) {
    int& kept = measures_[panel].*measure;
    if (kept == value) {
        return;
    }
    kept = value;
    emit entries_[panel]->measuresChanged();
    publishSides();
}

void PanelLayout::setViewWidth(int width) {
    if (width == viewWidth_) {
        return;
    }
    viewWidth_ = width;
    emit viewWidthChanged();
    publishSides();
}

void PanelLayout::setHasSong(bool hasSong) {
    if (hasSong == hasSong_) {
        return;
    }
    hasSong_ = hasSong;
    emit hasSongChanged();
    publishSides();
}

int PanelLayout::sideBudget() const noexcept {
    constexpr int kForTheRest = 400;
    constexpr int kLeast = 320;
    return std::max(kLeast, viewWidth_ - kForTheRest);
}

int PanelLayout::sideWidth(std::size_t panel) const {
    const Measures& measures = measures_[panel];
    const int chosen = panels_[panel].width;
    if (chosen > 0) {
        return std::max(measures.minimumWidth, chosen);
    }
    if (measures.ownWidth > 0) {
        return measures.ownWidth;
    }
    // The tuner is read from a metre, so it is wider in a wide window
    // (ADR-0290): 320 up to a window 1280 wide, 440 from 1600, and in
    // proportion between.
    const double between = 320.0 + ((viewWidth_ - 1280) * (440.0 - 320.0) / (1600.0 - 1280.0));
    return static_cast<int>(std::lround(std::clamp(between, 320.0, 440.0)));
}

int PanelLayout::fittedWidth(std::optional<std::size_t> panel,
                             std::optional<std::size_t> other) const {
    if (!panel.has_value()) {
        return 0;
    }
    const int preferred = sideWidth(*panel);
    const int least = measures_[*panel].minimumWidth;
    const int otherLeast = other.has_value() ? measures_[*other].minimumWidth : 0;
    const int spare = sideBudget() - least - otherLeast;
    const int extra = preferred - least;
    const int total = extra + (other.has_value() ? sideWidth(*other) - otherLeast : 0);
    if (total <= spare || total <= 0) {
        return preferred;
    }
    const int fitted = least + (extra * std::max(0, spare) / total);
    return fitted < measures_[*panel].narrowestOpen ? least : fitted;
}

QSize PanelLayout::firstSize(const QString& name) const {
    const auto panel = indexOf(name);
    if (!panel.has_value()) {
        return {};
    }
    const Kind& kind = kPanels[*panel];
    return {kind.windowWidth > 0 ? kind.windowWidth : measures_[*panel].ownWidth + kWindowMargin,
            kind.windowHeight};
}

void PanelLayout::settleSides(std::vector<std::function<void()>>& changes) {
    std::array<std::optional<std::size_t>, kPlaceNames.size()> visible{};
    for (std::size_t at = 0; at < data_.size(); ++at) {
        const PlaceData& data = data_[at];
        if (data.open && data.chosen.has_value() &&
            (hasSong_ || !kPanels[*data.chosen].needsSong)) {
            visible[at] = data.chosen;
        }
    }
    // Beside what the other side shows; no width at the bottom.
    const auto widthAt = [&](Place side, std::optional<std::size_t> panel) {
        return side == Place::bottom
                   ? 0
                   : fittedWidth(panel, visible[static_cast<std::size_t>(
                                            side == Place::left ? Place::right : Place::left)]);
    };
    for (std::size_t panel = 0; panel < entries_.size(); ++panel) {
        PanelEntry& entry = *entries_[panel];
        const int width = widthAt(panels_[panel].place, panel);
        if (width != entry.sideWidth_) {
            entry.sideWidth_ = width;
            changes.emplace_back([&entry] { emit entry.sideWidthChanged(); });
        }
    }
    for (std::size_t at = 0; at < data_.size(); ++at) {
        PanelPlace& place = *places_[at];
        const QString now =
            visible[at].has_value() ? QString::fromLatin1(kPanels[*visible[at]].name) : QString();
        if (now != place.visible_) {
            place.visible_ = now;
            changes.emplace_back([&place] { emit place.visiblePanelChanged(); });
        }
        if (!now.isEmpty() && now != place.held_) {
            place.held_ = now;
            changes.emplace_back([&place] { emit place.heldPanelChanged(); });
        }
        const int width = widthAt(static_cast<Place>(at), indexOf(place.held_));
        if (width != place.width_) {
            place.width_ = width;
            changes.emplace_back([&place] { emit place.widthChanged(); });
        }
    }
}

void PanelLayout::publishSides() {
    std::vector<std::function<void()>> changes;
    settleSides(changes);
    for (const auto& change : changes) {
        change();
    }
}

QString PanelLayout::state() const {
    QJsonObject places;
    for (std::size_t at = 0; at < data_.size(); ++at) {
        const PlaceData& place = data_[at];
        QJsonArray order;
        for (const std::size_t panel : place.order) {
            order.append(QString::fromLatin1(kPanels[panel].name));
        }
        QJsonObject object{{kPanelsKey, order}, {kOpen, place.open}};
        if (place.chosen.has_value()) {
            object.insert(kChosen, QString::fromLatin1(kPanels[*place.chosen].name));
        }
        places.insert(QString::fromLatin1(kPlaceNames[at]), object);
    }
    QJsonArray windows;
    for (const std::size_t panel : detachOrder_) {
        windows.append(QString::fromLatin1(kPanels[panel].name));
    }
    QJsonObject panels;
    for (std::size_t at = 0; at < panels_.size(); ++at) {
        const PanelData& data = panels_[at];
        QJsonObject object;
        if (data.width > 0) {
            object.insert(kWidth, data.width);
        }
        if (data.windowGeometry.isValid()) {
            object.insert(kGeometry, rectArray(data.windowGeometry));
        }
        if (!object.isEmpty()) {
            panels.insert(QString::fromLatin1(kPanels[at].name), object);
        }
    }
    const QJsonObject root{{kPlaces, places}, {kWindows, windows}, {kPanelsKey, panels}};
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void PanelLayout::setState(const QString& text) {
    setDefaults();
    const QJsonObject root = QJsonDocument::fromJson(text.toUtf8()).object();
    const QJsonObject places = root.value(kPlaces).toObject();
    std::array<bool, kPanels.size()> placed{};
    for (std::size_t at = 0; at < data_.size(); ++at) {
        data_[at].order.clear();
    }
    // The panels each edge names, in its order; then the others where they
    // start.
    for (std::size_t at = 0; at < data_.size(); ++at) {
        const QJsonArray order = places.value(QString::fromLatin1(kPlaceNames[at]))
                                     .toObject()
                                     .value(kPanelsKey)
                                     .toArray();
        for (const QJsonValue& value : order) {
            const auto panel = indexOf(value.toString());
            if (panel.has_value() && !placed[*panel]) {
                placed[*panel] = true;
                panels_[*panel].place = static_cast<Place>(at);
                data_[at].order.push_back(*panel);
            }
        }
    }
    // A saved combined inspector keeps its shortcut, window and position as Song.
    // Place Track beside it once, respecting any later move of either panel.
    const auto song = *indexOf(QStringLiteral("song"));
    const auto track = *indexOf(QStringLiteral("track"));
    const bool combined = placed[song] && !placed[track];
    if (combined) {
        placed[track] = true;
        panels_[track].place = panels_[song].place;
        auto& order = data_[static_cast<std::size_t>(panels_[song].place)].order;
        order.insert(std::ranges::find(order, song) + 1, track);
    }
    for (std::size_t at = 0; at < kPanels.size(); ++at) {
        if (!placed[at]) {
            panels_[at].place = kPanels[at].place;
            data_[static_cast<std::size_t>(kPanels[at].place)].order.push_back(at);
        }
    }
    for (const QJsonValue& value : root.value(kWindows).toArray()) {
        const auto panel = indexOf(value.toString());
        if (panel.has_value() && !panels_[*panel].detached) {
            panels_[*panel].detached = true;
            detachOrder_.push_back(*panel);
        }
    }
    const QJsonObject panels = root.value(kPanelsKey).toObject();
    for (std::size_t at = 0; at < kPanels.size(); ++at) {
        const QJsonObject object = panels.value(QString::fromLatin1(kPanels[at].name)).toObject();
        panels_[at].width = keptWidth(at, object.value(kWidth).toInt());
        panels_[at].windowGeometry = arrayRect(object.value(kGeometry));
    }
    if (combined) {
        panels_[track].width = panels_[song].width;
    }
    for (std::size_t at = 0; at < data_.size(); ++at) {
        const QJsonObject object = places.value(QString::fromLatin1(kPlaceNames[at])).toObject();
        if (object.contains(kChosen)) {
            data_[at].chosen = indexOf(object.value(kChosen).toString());
        }
        if (object.contains(kOpen)) {
            data_[at].open = object.value(kOpen).toBool();
        }
    }
    if (!roomy_ && data_[0].open && data_[1].open) {
        data_[0].open = false;
    }
    settle();
    publish();
}

void PanelLayout::publish() {
    // Every value is brought up to date first, then announced, so that what
    // a signal wakes reads the whole new layout.
    std::vector<std::function<void()>> changes;
    for (std::size_t at = 0; at < data_.size(); ++at) {
        PanelPlace& place = *places_[at];
        const PlaceData& data = data_[at];
        QStringList panels;
        panels.reserve(static_cast<qsizetype>(data.order.size()));
        for (const std::size_t panel : data.order) {
            panels.append(QString::fromLatin1(kPanels[panel].name));
        }
        const QString chosen =
            data.chosen.has_value() ? QString::fromLatin1(kPanels[*data.chosen].name) : QString();
        const QString shownBefore = place.shown();
        if (panels != place.panels_) {
            place.panels_ = panels;
            changes.emplace_back([&place] { emit place.panelsChanged(); });
        }
        if (chosen != place.chosen_) {
            place.chosen_ = chosen;
            changes.emplace_back([&place] { emit place.chosenChanged(); });
        }
        if (data.open != place.open_) {
            place.open_ = data.open;
            changes.emplace_back([&place] { emit place.openChanged(); });
        }
        if (place.shown() != shownBefore) {
            changes.emplace_back([&place] { emit place.shownChanged(); });
        }
    }
    for (std::size_t at = 0; at < panels_.size(); ++at) {
        PanelEntry& entry = *entries_[at];
        const PanelData& data = panels_[at];
        const QString placeName =
            QString::fromLatin1(kPlaceNames[static_cast<std::size_t>(data.place)]);
        const bool open = isOpen(at);
        const bool docked = open && !data.detached;
        if (placeName != entry.place_) {
            entry.place_ = placeName;
            changes.emplace_back([&entry] { emit entry.placeChanged(); });
        }
        if (open != entry.open_) {
            entry.open_ = open;
            changes.emplace_back([&entry] { emit entry.openChanged(); });
        }
        if (data.detached != entry.detached_) {
            entry.detached_ = data.detached;
            changes.emplace_back([&entry] { emit entry.detachedChanged(); });
        }
        if (docked != entry.docked_) {
            entry.docked_ = docked;
            changes.emplace_back([&entry] { emit entry.dockedChanged(); });
        }
        if (data.width != entry.width_) {
            entry.width_ = data.width;
            changes.emplace_back([&entry] { emit entry.widthChanged(); });
        }
        if (data.windowGeometry != entry.windowGeometry_) {
            entry.windowGeometry_ = data.windowGeometry;
            changes.emplace_back([&entry] { emit entry.windowGeometryChanged(); });
        }
    }
    QStringList detached;
    detached.reserve(static_cast<qsizetype>(detachOrder_.size()));
    for (const std::size_t panel : detachOrder_) {
        detached.append(QString::fromLatin1(kPanels[panel].name));
    }
    if (detached != detachedPanels_) {
        detachedPanels_ = detached;
        changes.emplace_back([this] { emit detachedPanelsChanged(); });
    }
    settleSides(changes);
    const QString now = state();
    if (now != published_) {
        published_ = now;
        changes.emplace_back([this] { emit stateChanged(); });
    }
    for (const auto& change : changes) {
        change();
    }
}

} // namespace ghostnote::app
