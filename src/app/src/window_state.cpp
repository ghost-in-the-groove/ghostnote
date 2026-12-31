// SPDX-License-Identifier: AGPL-3.0-or-later
#include "window_state.hpp"

#include "score_style_settings.hpp"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QList>
#include <QPoint>
#include <QRegion>
#include <QScreen>
#include <QSettings>

#include <algorithm>
#include <memory>

namespace ghostnote::app {

namespace {

const QString kGroup = QStringLiteral("window");
const QString kGeometry = QStringLiteral("geometry");
const QString kMaximized = QStringLiteral("maximized");
const QString kPanels = QStringLiteral("panels");
const QString kLowerLanes = QStringLiteral("lowerLanes");
const QString kLowerEffect = QStringLiteral("lowerEffect");
const QString kLowerRig = QStringLiteral("lowerRig");
const QString kZoom = QStringLiteral("zoom");
const QString kLastSong = QStringLiteral("lastSong");
const QString kLastMeasure = QStringLiteral("lastMeasure");

// A key of the table as a settings key.
QString keyOf(const preferences::Preference& preference) {
    return QString::fromLatin1(preference.key.data(),
                               static_cast<qsizetype>(preference.key.size()));
}

std::unique_ptr<QSettings> settingsAt(const QString& file) {
    return file.isEmpty() ? std::make_unique<QSettings>()
                          : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

qint64 area(const QRect& rect) {
    return rect.isValid() ? qint64{rect.width()} * rect.height() : 0;
}

} // namespace

WindowState::WindowState(QObject* parent) : QObject(parent) {
    connect(this, &WindowState::engravingChanged, this, &WindowState::style);
    connect(this, &WindowState::symbolsChanged, this, &WindowState::style);
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMilliseconds);
    connect(&settle_, &QTimer::timeout, this, &WindowState::settled);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &WindowState::save);
}

void WindowState::setSettingsFile(const QString& file) {
    if (file != settingsFile_) {
        settingsFile_ = file;
        emit settingsFileChanged();
    }
}

void WindowState::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        read();
        putBack();
    }
    emit rememberChanged();
}

void WindowState::setAppWindow(QWindow* window) {
    if (window == window_) {
        return;
    }
    if (window_ != nullptr) {
        disconnect(window_, nullptr, this, nullptr);
    }
    window_ = window;
    if (window_ != nullptr) {
        style();
        for (const auto signal : {&QWindow::xChanged, &QWindow::yChanged, &QWindow::widthChanged,
                                  &QWindow::heightChanged}) {
            connect(window_, signal, this, [this] { settle_.start(); });
        }
        connect(window_, &QWindow::visibilityChanged, this, &WindowState::follow);
        putBack();
    }
    emit appWindowChanged();
}

void WindowState::style() {
    if (auto* live = ScoreStyleSettings::forWindow(window_)) {
        live->setStyle(engraving_);
        live->setSymbols(notation::SymbolColours::parse(symbolColours_.toStdString())
                             .value_or(notation::SymbolColours{}));
    }
}

void WindowState::setZoomFit(const QString& fit) {
    setName(zoomFit_, "zoomFit", fit, &WindowState::stateChanged);
}

template <typename T>
void WindowState::set(T& member, const T& value, void (WindowState::*changed)()) {
    if (value != member) {
        member = value;
        emit(this->*changed)();
    }
}

void WindowState::setNumber(int& member, std::string_view key, int value,
                            void (WindowState::*changed)()) {
    if (const auto accepted = preferences::get(key).acceptNumber(value)) {
        set(member, *accepted, changed);
    }
}

void WindowState::setName(QString& member, std::string_view key, const QString& value,
                          void (WindowState::*changed)()) {
    const QByteArray name = value.toLatin1();
    // Latin-1 turns a character it lacks into '?': a name of the table never has one.
    if (name.size() == value.size() &&
        preferences::get(key).acceptName(
            std::string_view(name.constData(), static_cast<std::size_t>(name.size())))) {
        set(member, value, changed);
    }
}

void WindowState::setLanguage(const QString& language) {
    setName(language_, "language", language, &WindowState::generalChanged);
}

void WindowState::setCaretLook(const QString& look) {
    setName(caretLook_, "caretLook", look, &WindowState::scoreMarksChanged);
}

void WindowState::setStartWith(const QString& what) {
    setName(startWith_, "startWith", what, &WindowState::generalChanged);
}

void WindowState::setMetronomeVolume(int volume) {
    setNumber(metronomeVolume_, "metronomeVolume", volume, &WindowState::generalChanged);
}

void WindowState::setMeasureWidth(int percent) {
    setNumber(measureWidth_, "measureWidth", percent, &WindowState::generalChanged);
}

void WindowState::setInterfaceScale(int percent) {
    setNumber(interfaceScale_, "interfaceScale", percent, &WindowState::interfaceScaleChanged);
}

void WindowState::setLowerPanelHeight(int height) {
    setNumber(lowerPanelHeight_, "lowerPanelHeight", height, &WindowState::lowerPanelHeightChanged);
}

QVariantMap WindowState::preference(const QString& key) {
    const QByteArray name = key.toLatin1();
    const auto* found = preferences::find(
        std::string_view(name.constData(), static_cast<std::size_t>(name.size())));
    return found != nullptr ? preferences::describe(*found) : QVariantMap{};
}

QVariantList WindowState::preferences() {
    return preferences::describeAll();
}
QString WindowState::scoreStyle() const {
    return QString::fromLatin1(engraving_.spec().name.data());
}

QString WindowState::staffStroke() const {
    return QString::fromLatin1(engraving_.strokeName().data());
}

void WindowState::setScoreStyle(const QString& name) {
    if (auto style = notation::ScoreStyle::named(name.toStdString(), engraving_.strokeName())) {
        set(engraving_, *style, &WindowState::engravingChanged);
    }
}

void WindowState::setStaffStroke(const QString& stroke) {
    if (auto style = notation::ScoreStyle::named(engraving_.spec().name, stroke.toStdString())) {
        set(engraving_, *style, &WindowState::engravingChanged);
    }
}

void WindowState::setHorizontalReading(bool on) {
    set(horizontalReading_, on, &WindowState::horizontalReadingChanged);
}
void WindowState::setContinuous(bool on) {
    set(continuous_, on, &WindowState::continuousChanged);
}
void WindowState::setNoteTechniques(bool on) {
    set(noteTechniques_, on, &WindowState::noteTechniquesChanged);
}
void WindowState::setLayoutMarks(bool on) {
    set(layoutMarks_, on, &WindowState::layoutMarksChanged);
}
void WindowState::setDimInactiveVoices(bool on) {
    set(dimInactiveVoices_, on, &WindowState::dimInactiveVoicesChanged);
}
void WindowState::setMouseWriting(bool on) {
    set(writing_.mouse, on, &WindowState::writingChanged);
}
void WindowState::setWritingPreview(bool on) {
    set(writing_.preview, on, &WindowState::writingChanged);
}
void WindowState::setWritingKeys(bool on) {
    set(writing_.keys, on, &WindowState::writingChanged);
}
void WindowState::setWritingAdvance(bool on) {
    set(writing_.advance, on, &WindowState::writingChanged);
}
void WindowState::setWritingNotices(const QString& notices) {
    setName(writing_.notices, "writingNotices", notices, &WindowState::writingChanged);
}
void WindowState::setNoteDrag(const QString& drag) {
    setName(writing_.drag, "noteDrag", drag, &WindowState::writingChanged);
}
void WindowState::setStringProposal(const QString& string) {
    setName(writing_.string, "stringProposal", string, &WindowState::writingChanged);
}
void WindowState::setTakenString(const QString& taken) {
    setName(writing_.taken, "takenString", taken, &WindowState::writingChanged);
}
void WindowState::setOverChord(const QString& chord) {
    setName(writing_.chord, "overChord", chord, &WindowState::writingChanged);
}
void WindowState::setStaffDigits(const QString& digits) {
    setName(writing_.digits, "staffDigits", digits, &WindowState::writingChanged);
}
void WindowState::setFillOnWriteAdvance(bool on) {
    set(fillOnWriteAdvance_, on, &WindowState::fillOnWriteAdvanceChanged);
}

void WindowState::setShowVoiceGaps(bool on) {
    set(showVoiceGaps_, on, &WindowState::showVoiceGapsChanged);
}

void WindowState::setExtendOnWriteAdvance(bool on) {
    set(extendOnWriteAdvance_, on, &WindowState::extendOnWriteAdvanceChanged);
}

void WindowState::setMasterPosition(const QString& position) {
    setName(masterPosition_, "masterPosition", position, &WindowState::masterPositionChanged);
}
void WindowState::setLowerTabStyle(const QString& style) {
    setName(lowerTabStyle_, "lowerTabStyle", style, &WindowState::lowerPanelLookChanged);
}
void WindowState::setLowerFoldButton(const QString& look) {
    setName(lowerFoldButton_, "lowerFoldButton", look, &WindowState::lowerPanelLookChanged);
}
void WindowState::setTracksRowHeight(int height) {
    setNumber(tracksRowHeight_, "tracksRowHeight", height, &WindowState::tracksRowHeightChanged);
}
void WindowState::setSecondDigit(int milliseconds) {
    setNumber(secondDigit_, "secondDigit", milliseconds, &WindowState::secondDigitChanged);
}

void WindowState::setAppearance(const QString& appearance) {
    setName(appearance_, "appearance", appearance, &WindowState::stateChanged);
}

void WindowState::read() {
    const auto settings = settingsAt(settingsFile_);
    settings->beginGroup(kGroup);
    restored_ = !settings->childKeys().isEmpty();
    geometry_ = settings->value(kGeometry).toRect();
    maximized_ = settings->value(kMaximized, false).toBool();
    panels_ = settings->value(kPanels, panels_).toString();
    lowerLanes_ = settings->value(kLowerLanes, lowerLanes_).toString();
    lowerEffect_ = settings->value(kLowerEffect, lowerEffect_).toString();
    lowerRig_ = settings->value(kLowerRig, lowerRig_).toString();
    zoom_ = settings->value(kZoom, zoom_).toDouble();
    lastSong_ = settings->value(kLastSong, lastSong_).toString();
    lastMeasure_ = settings->value(kLastMeasure, lastMeasure_).toInt();
    // What was kept is put through each preference's setter, which announces
    // it alone; a key not kept leaves the value as it is.
    for (const preferences::Preference& preference : preferences::kAll) {
        const QVariant stored = settings->value(keyOf(preference));
        if (stored.isValid()) {
            setProperty(preference.key.data(), preferences::readBack(preference, stored));
        }
    }
    kept_.clear();
    const QVariantMap now = values();
    for (const QString& key : settings->childKeys()) {
        if (const auto found = now.constFind(key); found != now.constEnd()) {
            kept_.insert(key, *found);
        }
    }
    emit geometryChanged();
    emit stateChanged();
}

QVariantMap WindowState::values() const {
    QVariantMap values{{kMaximized, maximized_},   {kPanels, panels_},
                       {kLowerLanes, lowerLanes_}, {kLowerEffect, lowerEffect_},
                       {kLowerRig, lowerRig_},     {kZoom, zoom_},
                       {kLastSong, lastSong_},     {kLastMeasure, lastMeasure_}};
    if (geometry_.isValid()) {
        values.insert(kGeometry, geometry_);
    }
    for (const preferences::Preference& preference : preferences::kAll) {
        values.insert(keyOf(preference), property(preference.key.data()));
    }
    return values;
}

void WindowState::save() {
    if (!remember_) {
        return;
    }
    // Only what changed here: another program open at once keeps its own.
    const auto settings = settingsAt(settingsFile_);
    settings->beginGroup(kGroup);
    const QVariantMap now = values();
    for (auto it = now.constBegin(); it != now.constEnd(); ++it) {
        const auto was = kept_.constFind(it.key());
        if (was == kept_.constEnd() || *was != *it) {
            settings->setValue(it.key(), *it);
        }
    }
    kept_ = now;
}

// Once the state is read and there is a window, the window goes back to
// where it was, once.
void WindowState::putBack() {
    if (!remember_ || window_ == nullptr || wentBack_) {
        return;
    }
    wentBack_ = true;
    QList<QRect> screens;
    if (const QScreen* primary = QGuiApplication::primaryScreen(); primary != nullptr) {
        screens.append(primary->availableGeometry());
    }
    for (const QScreen* screen : QGuiApplication::screens()) {
        if (screen != QGuiApplication::primaryScreen()) {
            screens.append(screen->availableGeometry());
        }
    }
    const QRect place = placed(geometry_, screens);
    if (place.isValid()) {
        window_->setGeometry(place);
        // On a screen of another scale than the one the window was made on,
        // the system scales its size and frame again as it moves there, a
        // few pixels off each time: placed once more when it shows there.
        const auto again = [this, place] {
            QTimer::singleShot(0, this, [this, place] {
                if (window_ != nullptr && window_->visibility() == QWindow::Windowed &&
                    window_->geometry() != place) {
                    window_->setGeometry(place);
                }
            });
        };
        if (window_->isVisible()) {
            again();
        } else {
            connect(window_, &QWindow::visibleChanged, this, again, Qt::SingleShotConnection);
        }
    }
    if (maximized_) {
        window_->showMaximized();
    }
}

void WindowState::follow() {
    switch (window_ != nullptr ? window_->visibility() : QWindow::Hidden) {
    case QWindow::Maximized:
        // The size it was maximized to is not its own.
        settle_.stop();
        if (!maximized_) {
            maximized_ = true;
            emit geometryChanged();
        }
        break;
    case QWindow::FullScreen:
        settle_.stop();
        break;
    case QWindow::Windowed:
        if (maximized_) {
            maximized_ = false;
            emit geometryChanged();
        }
        settle_.start();
        break;
    default: // hidden or minimized: as it was before
        break;
    }
}

void WindowState::settled() {
    if (window_ == nullptr || window_->visibility() != QWindow::Windowed) {
        return;
    }
    const QRect geometry = window_->geometry();
    if (geometry != geometry_) {
        geometry_ = geometry;
        emit geometryChanged();
    }
}

QRect WindowState::placed(const QRect& saved, std::span<const QRect> screens) {
    if (!saved.isValid() || screens.empty()) {
        return {};
    }
    QRegion free;
    for (const QRect& screen : screens) {
        free += screen;
    }
    if (QRegion(saved).subtracted(free).isEmpty()) {
        return saved;
    }
    // The screen it was mostly on, or the primary one.
    const auto most = std::ranges::max_element(
        screens, {}, [&saved](const QRect& screen) { return area(saved.intersected(screen)); });
    const QRect screen = area(saved.intersected(*most)) > 0 ? *most : screens.front();
    const QSize room = screen.size() - kFrameRoom;
    QRect place(QPoint(), saved.size().boundedTo(room));
    place.moveCenter(screen.center());
    return place;
}

} // namespace ghostnote::app
