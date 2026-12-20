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
const QString kLowerPanelHeightKey = QStringLiteral("lowerPanelHeight");
const QString kLowerPanelFullWidth = QStringLiteral("lowerPanelFullWidth");
const QString kLowerLanes = QStringLiteral("lowerLanes");
const QString kLowerEffect = QStringLiteral("lowerEffect");
const QString kLowerRig = QStringLiteral("lowerRig");
const QString kInterfaceScale = QStringLiteral("interfaceScale");
const QString kZoomFit = QStringLiteral("zoomFit");
const QString kZoom = QStringLiteral("zoom");
const QString kAppearance = QStringLiteral("appearance");
const QString kLightTheme = QStringLiteral("lightTheme");
const QString kDarkTheme = QStringLiteral("darkTheme");
const QString kLightThemePage = QStringLiteral("lightThemePage");
const QString kDarkThemePage = QStringLiteral("darkThemePage");
// The dark page in dark themes, before the pages (ADR-0114, ADR-0289).
const QString kDarkPage = QStringLiteral("darkPage");
const QString kScoreStyle = QStringLiteral("scoreStyle");
const QString kStaffStroke = QStringLiteral("staffStroke");
const QString kContinuous = QStringLiteral("continuous");
const QString kLayoutMarks = QStringLiteral("layoutMarks");
const QString kDimInactiveVoices = QStringLiteral("dimInactiveVoices");
const QString kFillOnWriteAdvance = QStringLiteral("fillOnWriteAdvance");
const QString kShowVoiceGaps = QStringLiteral("showVoiceGaps");
const QString kExtendOnWriteAdvance = QStringLiteral("extendOnWriteAdvance");
const QString kTracksRowHeightKey = QStringLiteral("tracksRowHeight");
// The compact toggle replaced by continuous row resizing.
const QString kTracksCompact = QStringLiteral("tracksCompact");
const QString kSecondDigit = QStringLiteral("secondDigit");

// What the zoom may follow; anything else read back is the default.
bool knownFit(const QString& fit) {
    return fit.isEmpty() || fit == QStringLiteral("page") || fit == QStringLiteral("width");
}

// What the window's light or dark may be; anything else read back is the default.
bool knownAppearance(const QString& appearance) {
    return appearance == QStringLiteral("system") || appearance == QStringLiteral("light") ||
           appearance == QStringLiteral("dark");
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
    connect(this, &WindowState::engravingChanged, this, [this] {
        if (auto* live = ScoreStyleSettings::forWindow(window_)) {
            live->setStyle(engraving_);
        }
    });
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
        ScoreStyleSettings::forWindow(window_)->setStyle(engraving_);
        for (const auto signal : {&QWindow::xChanged, &QWindow::yChanged, &QWindow::widthChanged,
                                  &QWindow::heightChanged}) {
            connect(window_, signal, this, [this] { settle_.start(); });
        }
        connect(window_, &QWindow::visibilityChanged, this, &WindowState::follow);
        putBack();
    }
    emit appWindowChanged();
}

void WindowState::setZoomFit(const QString& fit) {
    if (fit != zoomFit_ && knownFit(fit)) {
        zoomFit_ = fit;
        emit stateChanged();
    }
}

template <typename T>
void WindowState::set(T& member, const T& value, void (WindowState::*changed)()) {
    if (value != member) {
        member = value;
        emit(this->*changed)();
    }
}

void WindowState::setInterfaceScale(int percent) {
    if (percent == 90 || percent == 100 || percent == 110 || percent == 120) {
        set(interfaceScale_, percent, &WindowState::interfaceScaleChanged);
    }
}

void WindowState::setLowerPanelHeight(int height) {
    set(lowerPanelHeight_, height, &WindowState::lowerPanelHeightChanged);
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

void WindowState::setContinuous(bool on) {
    set(continuous_, on, &WindowState::continuousChanged);
}
void WindowState::setLayoutMarks(bool on) {
    set(layoutMarks_, on, &WindowState::layoutMarksChanged);
}
void WindowState::setDimInactiveVoices(bool on) {
    set(dimInactiveVoices_, on, &WindowState::dimInactiveVoicesChanged);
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
void WindowState::setTracksRowHeight(int height) {
    set(tracksRowHeight_, std::clamp(height, kMinTracksRowHeight, kMaxTracksRowHeight),
        &WindowState::tracksRowHeightChanged);
}
void WindowState::setSecondDigit(int milliseconds) {
    set(secondDigit_, milliseconds, &WindowState::secondDigitChanged);
}

void WindowState::setAppearance(const QString& appearance) {
    if (appearance != appearance_ && knownAppearance(appearance)) {
        appearance_ = appearance;
        emit stateChanged();
    }
}

void WindowState::read() {
    const auto settings = settingsAt(settingsFile_);
    settings->beginGroup(kGroup);
    restored_ = !settings->childKeys().isEmpty();
    geometry_ = settings->value(kGeometry).toRect();
    maximized_ = settings->value(kMaximized, false).toBool();
    panels_ = settings->value(kPanels, panels_).toString();
    lowerPanelHeight_ = std::clamp(settings->value(kLowerPanelHeightKey, lowerPanelHeight_).toInt(),
                                   kLowestPanel, kHighestPanel);
    lowerPanelFullWidth_ = settings->value(kLowerPanelFullWidth, lowerPanelFullWidth_).toBool();
    lowerLanes_ = settings->value(kLowerLanes, lowerLanes_).toString();
    lowerEffect_ = settings->value(kLowerEffect, lowerEffect_).toString();
    lowerRig_ = settings->value(kLowerRig, lowerRig_).toString();
    const QString fit = settings->value(kZoomFit, zoomFit_).toString();
    zoomFit_ = knownFit(fit) ? fit : QStringLiteral("page");
    zoom_ = settings->value(kZoom, zoom_).toDouble();
    setInterfaceScale(settings->value(kInterfaceScale, 100).toInt());
    const QString appearance = settings->value(kAppearance, appearance_).toString();
    appearance_ = knownAppearance(appearance) ? appearance : QStringLiteral("system");
    lightTheme_ = settings->value(kLightTheme, lightTheme_).toString();
    darkTheme_ = settings->value(kDarkTheme, darkTheme_).toString();
    lightThemePage_ = settings->value(kLightThemePage, lightThemePage_).toString();
    darkThemePage_ =
        settings->contains(kDarkThemePage)
            ? settings->value(kDarkThemePage).toString()
            : (settings->value(kDarkPage, true).toBool() ? QString() : QStringLiteral("white"));
    setScoreStyle(settings->value(kScoreStyle, scoreStyle()).toString());
    setStaffStroke(settings->value(kStaffStroke, staffStroke()).toString());
    continuous_ = settings->value(kContinuous, continuous_).toBool();
    layoutMarks_ = settings->value(kLayoutMarks, layoutMarks_).toBool();
    dimInactiveVoices_ = settings->value(kDimInactiveVoices, dimInactiveVoices_).toBool();
    fillOnWriteAdvance_ = settings->value(kFillOnWriteAdvance, fillOnWriteAdvance_).toBool();
    showVoiceGaps_ = settings->value(kShowVoiceGaps, showVoiceGaps_).toBool();
    extendOnWriteAdvance_ = settings->value(kExtendOnWriteAdvance, extendOnWriteAdvance_).toBool();
    if (settings->contains(kTracksRowHeightKey)) {
        tracksRowHeight_ =
            std::clamp(settings->value(kTracksRowHeightKey, kTracksRowHeight).toInt(),
                       kMinTracksRowHeight, kMaxTracksRowHeight);
    } else if (settings->contains(kTracksCompact)) {
        tracksRowHeight_ = settings->value(kTracksCompact, true).toBool()
                               ? kTracksRowHeight
                               : kExpandedTracksRowHeight;
    } else {
        tracksRowHeight_ = kTracksRowHeight;
    }
    const int secondDigit = settings->value(kSecondDigit, secondDigit_).toInt();
    secondDigit_ =
        secondDigit == 0 || secondDigit == 700 || secondDigit == 1500 ? secondDigit : 700;
    emit geometryChanged();
    emit lowerPanelHeightChanged();
    emit continuousChanged();
    emit layoutMarksChanged();
    emit dimInactiveVoicesChanged();
    emit fillOnWriteAdvanceChanged();
    emit showVoiceGapsChanged();
    emit extendOnWriteAdvanceChanged();
    emit tracksRowHeightChanged();
    emit secondDigitChanged();
    emit stateChanged();
}

void WindowState::save() const {
    if (!remember_) {
        return;
    }
    const auto settings = settingsAt(settingsFile_);
    settings->beginGroup(kGroup);
    if (geometry_.isValid()) {
        settings->setValue(kGeometry, geometry_);
    } else {
        settings->remove(kGeometry);
    }
    settings->setValue(kMaximized, maximized_);
    settings->setValue(kPanels, panels_);
    settings->setValue(kLowerPanelHeightKey, lowerPanelHeight_);
    settings->setValue(kLowerPanelFullWidth, lowerPanelFullWidth_);
    settings->setValue(kLowerLanes, lowerLanes_);
    settings->setValue(kLowerEffect, lowerEffect_);
    settings->setValue(kLowerRig, lowerRig_);
    settings->setValue(kZoomFit, zoomFit_);
    settings->setValue(kZoom, zoom_);
    settings->setValue(kInterfaceScale, interfaceScale_);
    settings->setValue(kAppearance, appearance_);
    settings->setValue(kLightTheme, lightTheme_);
    settings->setValue(kDarkTheme, darkTheme_);
    settings->setValue(kLightThemePage, lightThemePage_);
    settings->setValue(kDarkThemePage, darkThemePage_);
    settings->remove(kDarkPage);
    settings->setValue(kScoreStyle, scoreStyle());
    settings->setValue(kStaffStroke, staffStroke());
    settings->setValue(kContinuous, continuous_);
    settings->setValue(kLayoutMarks, layoutMarks_);
    settings->setValue(kDimInactiveVoices, dimInactiveVoices_);
    settings->setValue(kFillOnWriteAdvance, fillOnWriteAdvance_);
    settings->setValue(kShowVoiceGaps, showVoiceGaps_);
    settings->setValue(kExtendOnWriteAdvance, extendOnWriteAdvance_);
    settings->setValue(kTracksRowHeightKey, tracksRowHeight_);
    settings->remove(kTracksCompact);
    settings->setValue(kSecondDigit, secondDigit_);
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
