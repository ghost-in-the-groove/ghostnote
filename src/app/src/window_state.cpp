// SPDX-License-Identifier: AGPL-3.0-or-later
#include "window_state.hpp"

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
const QString kEffects = QStringLiteral("effects");
const QString kSongPane = QStringLiteral("songPane");
const QString kLowerPanel = QStringLiteral("lowerPanel");
const QString kLowerPanelHeightKey = QStringLiteral("lowerPanelHeight");
const QString kLowerPanelFullWidth = QStringLiteral("lowerPanelFullWidth");
const QString kLowerLanes = QStringLiteral("lowerLanes");
const QString kLowerEffect = QStringLiteral("lowerEffect");
const QString kLowerTab = QStringLiteral("lowerTab");
const QString kZoomFit = QStringLiteral("zoomFit");
const QString kZoom = QStringLiteral("zoom");
const QString kAppearance = QStringLiteral("appearance");
const QString kLightTheme = QStringLiteral("lightTheme");
const QString kDarkTheme = QStringLiteral("darkTheme");
const QString kLightThemePage = QStringLiteral("lightThemePage");
const QString kDarkThemePage = QStringLiteral("darkThemePage");
// The dark page in dark themes, before the pages (ADR-0114, ADR-0289).
const QString kDarkPage = QStringLiteral("darkPage");
const QString kContinuous = QStringLiteral("continuous");
const QString kLayoutMarks = QStringLiteral("layoutMarks");
const QString kDimInactiveVoices = QStringLiteral("dimInactiveVoices");
const QString kSecondDigit = QStringLiteral("secondDigit");

// What the zoom may follow; anything else read back is the default.
bool knownFit(const QString& fit) {
    return fit.isEmpty() || fit == QStringLiteral("page") || fit == QStringLiteral("width");
}

bool knownLowerTab(const QString& tab) {
    return tab == QStringLiteral("piano-roll") || tab == QStringLiteral("tracks") ||
           tab == QStringLiteral("instrument") || tab == QStringLiteral("effects");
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

void WindowState::setSongPane(bool open) {
    set(songPane_, open, &WindowState::songPaneChanged);
}
void WindowState::setLowerPanel(bool open) {
    set(lowerPanel_, open, &WindowState::lowerPanelChanged);
}
void WindowState::setLowerPanelHeight(int height) {
    set(lowerPanelHeight_, height, &WindowState::lowerPanelHeightChanged);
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
void WindowState::setSecondDigit(int milliseconds) {
    set(secondDigit_, milliseconds, &WindowState::secondDigitChanged);
}

void WindowState::setLowerTab(const QString& tab) {
    if (knownLowerTab(tab)) {
        set(lowerTab_, tab, &WindowState::lowerTabChanged);
    }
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
    effects_ = settings->value(kEffects, effects_).toBool();
    // What a command-line option opened stays open.
    songPane_ = songPane_ || settings->value(kSongPane, false).toBool();
    lowerPanel_ = lowerPanel_ || settings->value(kLowerPanel, false).toBool();
    lowerPanelHeight_ = std::clamp(settings->value(kLowerPanelHeightKey, lowerPanelHeight_).toInt(),
                                   kLowestPanel, kHighestPanel);
    lowerPanelFullWidth_ = settings->value(kLowerPanelFullWidth, lowerPanelFullWidth_).toBool();
    lowerLanes_ = settings->value(kLowerLanes, lowerLanes_).toString();
    lowerEffect_ = settings->value(kLowerEffect, lowerEffect_).toString();
    const QString tab = settings->value(kLowerTab, lowerTab_).toString();
    lowerTab_ = knownLowerTab(tab) ? tab : QStringLiteral("piano-roll");
    const QString fit = settings->value(kZoomFit, zoomFit_).toString();
    zoomFit_ = knownFit(fit) ? fit : QStringLiteral("page");
    zoom_ = settings->value(kZoom, zoom_).toDouble();
    const QString appearance = settings->value(kAppearance, appearance_).toString();
    appearance_ = knownAppearance(appearance) ? appearance : QStringLiteral("system");
    lightTheme_ = settings->value(kLightTheme, lightTheme_).toString();
    darkTheme_ = settings->value(kDarkTheme, darkTheme_).toString();
    lightThemePage_ = settings->value(kLightThemePage, lightThemePage_).toString();
    darkThemePage_ =
        settings->contains(kDarkThemePage)
            ? settings->value(kDarkThemePage).toString()
            : (settings->value(kDarkPage, true).toBool() ? QString() : QStringLiteral("white"));
    continuous_ = settings->value(kContinuous, continuous_).toBool();
    layoutMarks_ = settings->value(kLayoutMarks, layoutMarks_).toBool();
    dimInactiveVoices_ = settings->value(kDimInactiveVoices, dimInactiveVoices_).toBool();
    const int secondDigit = settings->value(kSecondDigit, secondDigit_).toInt();
    secondDigit_ =
        secondDigit == 0 || secondDigit == 700 || secondDigit == 1500 ? secondDigit : 700;
    emit geometryChanged();
    emit songPaneChanged();
    emit lowerPanelChanged();
    emit lowerPanelHeightChanged();
    emit lowerTabChanged();
    emit continuousChanged();
    emit layoutMarksChanged();
    emit dimInactiveVoicesChanged();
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
    settings->setValue(kEffects, effects_);
    settings->setValue(kSongPane, songPane_);
    settings->setValue(kLowerPanel, lowerPanel_);
    settings->setValue(kLowerPanelHeightKey, lowerPanelHeight_);
    settings->setValue(kLowerPanelFullWidth, lowerPanelFullWidth_);
    settings->setValue(kLowerLanes, lowerLanes_);
    settings->setValue(kLowerEffect, lowerEffect_);
    settings->setValue(kLowerTab, lowerTab_);
    settings->setValue(kZoomFit, zoomFit_);
    settings->setValue(kZoom, zoom_);
    settings->setValue(kAppearance, appearance_);
    settings->setValue(kLightTheme, lightTheme_);
    settings->setValue(kDarkTheme, darkTheme_);
    settings->setValue(kLightThemePage, lightThemePage_);
    settings->setValue(kDarkThemePage, darkThemePage_);
    settings->remove(kDarkPage);
    settings->setValue(kContinuous, continuous_);
    settings->setValue(kLayoutMarks, layoutMarks_);
    settings->setValue(kDimInactiveVoices, dimInactiveVoices_);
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
