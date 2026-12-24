// SPDX-License-Identifier: AGPL-3.0-or-later
#include "startup.hpp"

#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/update/check.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "caret_editor.hpp"
#include "channel_mix.hpp"
#include "chat_controller.hpp"
#include "compressor_editor.hpp"
#include "delay_editor.hpp"
#include "dynamics_lane_item.hpp"
#include "effect_chain_editor.hpp"
#include "eq_editor.hpp"
#include "graphics_backend.hpp"
#include "key_map.hpp"
#include "keyboard_guide.hpp"
#include "limiter_editor.hpp"
#include "lower_panel.hpp"
#include "lyric_sheet_model.hpp"
#include "measuring.hpp"
#include "meter_hub.hpp"
#include "mix_lane_item.hpp"
#include "multiband_editor.hpp"
#include "notes_lane_item.hpp"
#include "panel_layout.hpp"
#include "qml_network.hpp"
#include "quit_as_crash.hpp"
#include "recent_scores.hpp"
#include "reverb_editor.hpp"
#include "rig_board_drag.hpp"
#include "rig_board_model.hpp"
#include "rig_browser.hpp"
#include "rig_cables_item.hpp"
#include "rig_costs.hpp"
#include "rig_editor.hpp"
#include "roll_guide_item.hpp"
#include "saturation_editor.hpp"
#include "saturation_split_editor.hpp"
#include "score_page.hpp"
#include "symbol_panel.hpp"
#include "themes.hpp"
#include "track_card.hpp"
#include "transient_editor.hpp"
#include "translations.hpp"
#include "tuner_controller.hpp"
#include "updates.hpp"
#include "utility_editor.hpp"
#include "window_state.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QGuiApplication>
#include <QHostAddress>
#include <QIcon>
#include <QImage>
#include <QJSValue>
#include <QKeyEvent>
#include <QList>
#include <QMetaType>
#include <QMouseEvent>
#include <QPointF>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQmlListReference>
#include <QQuickItem>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QSslSocket>
#include <QStringList>
#include <QStyleHints>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

// Types a key into a window as the system does, shortcuts included: what Qt's
// own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);

namespace ghostnote::app {

static_assert(StartupOptions::kAllTracks == ScoreDocument::kAllTracks);

namespace {

// The view the command line names, as the document knows it.
ScoreDocument::View documentView(notation::TrackView view) {
    switch (view) {
    case notation::TrackView::Standard:
        return ScoreDocument::View::Standard;
    case notation::TrackView::Tablature:
        return ScoreDocument::View::Tablature;
    case notation::TrackView::Both:
        break;
    }
    return ScoreDocument::View::Both;
}

// How long one step may take to be laid out and painted.
constexpr qint64 kStepTimeoutMilliseconds = 30000;
// How long a screenshot waits for animations once the window is ready.
constexpr qint64 kSettleMilliseconds = 900;
constexpr int kTickMilliseconds = 30;
// How long a step waits for what it expects to be drawn before the check draws a
// frame itself, and how often it does while the wait goes on.
constexpr qint64 kDrawAfterMilliseconds = 400;
constexpr qint64 kDrawEveryMilliseconds = 400;
// How often `--type-notes` types a note: a quick hand on the digits.
constexpr int kNotePaceMilliseconds = 200;
// The height of the lower panel the checks after its own are laid out for.
constexpr int kLowPanel = 300;
// The title of the song app.smoke_recovery_crash leaves a copy of.
constexpr char kCrashedTitle[] = "Left by a crash";

// The tips of the tiles lit among the items `item` shows, as the note effects
// palette lights what the caret has.
void litTips(const QQuickItem* item, QStringList& tips) {
    if (item == nullptr || !item->isVisible()) {
        return;
    }
    if (const QVariant tip = item->property("tip");
        tip.isValid() && item->property("active").toBool()) {
        tips.append(tip.toString());
    }
    for (const QQuickItem* child : item->childItems()) {
        litTips(child, tips);
    }
}

// A map a QML item holds in a `var` property, as the document gave it.
QVariantMap mapOf(const QVariant& value) {
    return value.metaType() == QMetaType::fromType<QJSValue>()
               ? value.value<QJSValue>().toVariant().toMap()
               : value.toMap();
}

// Pages brought up to date so far: painted, or kept because a relayout left
// them as they were.
int pagesUpdated() {
    return ScorePage::paintCount() + ScorePage::keptCount();
}

// Whether any band item is currently loaded in the view: when the viewport is
// scrolled past all bands on a short page, no ScorePage exists to repaint.
bool anyScorePage(const QQuickItem* item) {
    if (item == nullptr) {
        return false;
    }
    if (qobject_cast<const ScorePage*>(item) != nullptr) {
        return true;
    }
    for (const QQuickItem* child : item->childItems()) {
        if (anyScorePage(child)) {
            return true;
        }
    }
    return false;
}

// The highlight of the symbol under the pointer on page `index`, searching the
// items `item` shows: it lies over that page's paper, whose coordinates it
// shares. Null while the view has not made that page.
QQuickItem* symbolHighlight(QQuickItem* item, int index) {
    if (item == nullptr) {
        return nullptr;
    }
    if (item->objectName() == QLatin1StringView("symbolHighlight")) {
        // The page's delegate, some items above, says which page it is.
        for (const QQuickItem* above = item->parentItem(); above != nullptr;
             above = above->parentItem()) {
            if (const QVariant page = above->property("index"); page.isValid()) {
                return page.toInt() == index ? item : nullptr;
            }
        }
        return nullptr;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = symbolHighlight(child, index)) {
            return found;
        }
    }
    return nullptr;
}

// The items named `name` that `item` shows, itself included, searching what
// it draws as symbolHighlight() does: the pages' items are no QObject
// children of the window.
void shownItems(QQuickItem* item, QLatin1StringView name, QList<QQuickItem*>& found) {
    if (item == nullptr || !item->isVisible()) {
        return;
    }
    if (item->objectName() == name) {
        found.append(item);
    }
    for (QQuickItem* child : item->childItems()) {
        shownItems(child, name, found);
    }
}

// The first item named `name` under `item`, searching the items it shows: a
// Repeater's delegates are there, not among its QObject children.
QQuickItem* findItem(QQuickItem* item, const QString& name) {
    if (item == nullptr || item->objectName() == name) {
        return item;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = findItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

// What the full view of the open effect holds by `name`, or null while it is
// not over the window: a tile of the chain may hold one too (ADR-0484).
QQuickItem* findInSheet(QQuickItem* contents, const QString& name) {
    QQuickItem* view = findItem(contents, QStringLiteral("effectView"));
    return view != nullptr ? findItem(view, name) : nullptr;
}

// Opens the full view of the open effect; false without the Effects tab.
bool openSheet(QQuickItem* contents) {
    QQuickItem* console = findItem(contents, QStringLiteral("effectsConsole"));
    return console != nullptr && QMetaObject::invokeMethod(console, "openSheet");
}

// How many items named `name` are under `item`, searching the items it shows.
int countItems(const QQuickItem* item, const QString& name) {
    if (item == nullptr) {
        return 0;
    }
    int found = item->objectName() == name ? 1 : 0;
    for (const QQuickItem* child : item->childItems()) {
        found += countItems(child, name);
    }
    return found;
}

// Lays out `item` and all it shows now, as the next frame would: twice, as a
// layout sizes what it holds and that then lays out its own.
void polishShown(QQuickItem* item) {
    for (int pass = 0; pass < 2; ++pass) {
        const auto polish = [](const auto& self, QQuickItem* each) -> void {
            for (QQuickItem* child : each->childItems()) {
                self(self, child);
            }
            each->ensurePolished();
        };
        polish(polish, item);
    }
}

// The first item shown under `item` that reaches past the left or the right
// edge of `frame`, named by its object name, its words or its type; empty
// when none does.
QString leavingSides(const QQuickItem* item, const QQuickItem* frame) {
    for (const QQuickItem* child : item->childItems()) {
        if (!child->isVisible() || child->width() <= 0.0) {
            continue;
        }
        const QRectF rect =
            child->mapRectToItem(frame, QRectF(0.0, 0.0, child->width(), child->height()));
        if (rect.left() < -0.5 || rect.right() > frame->width() + 0.5) {
            const QString words = child->property("text").toString();
            const QString name = !child->objectName().isEmpty() ? child->objectName()
                                 : !words.isEmpty()
                                     ? words
                                     : QString::fromLatin1(child->metaObject()->className());
            return QStringLiteral("%1 (from %2 to %3)")
                .arg(name)
                .arg(rect.left())
                .arg(rect.right());
        }
        if (QString inner = leavingSides(child, frame); !inner.isEmpty()) {
            return inner;
        }
    }
    return {};
}

// Whether a popup shows in `window`, fading out included: it holds the
// window's keys while it does. Tool tips hold none.
bool popupShows(const QQuickWindow* window) {
    const auto objects = window->findChildren<QObject*>();
    return std::ranges::any_of(objects, [](const QObject* object) {
        return object->inherits("QQuickPopup") && !object->inherits("QQuickToolTip") &&
               object->property("visible").toBool();
    });
}

// The most controls the Tab key may stop at going round the window.
constexpr int kMostTabStops = 400;

// The parts of the main window, in the order a person reads them: a bar is
// read from the left, a panel from the top.
struct TabRegion {
    const char* name;
    bool bar;
};
constexpr std::array<TabRegion, 13> kTabRegions = {{
    {"commandBar", true},
    {"songString", true},
    {"toolRow", true},
    {"songTabs", true},
    {"leftPanelRail", false},
    {"effectsPanel", false},
    {"leftDockEdge", false},
    {"scoreView", false},
    {"songPane", false},
    {"tunerPane", false},
    {"chatPane", false},
    {"rightPanelRail", false},
    {"statusBar", true},
}};

// Which of the window's parts `item` lies in, or -1.
int tabRegion(const QQuickItem* item) {
    for (const QQuickItem* above = item; above != nullptr; above = above->parentItem()) {
        const QString name = above->objectName();
        for (std::size_t at = 0; at < kTabRegions.size(); ++at) {
            if (name == QLatin1StringView(kTabRegions[at].name)) {
                return static_cast<int>(at);
            }
        }
    }
    return -1;
}

// Where `item` lies in the window as laid out: the layouts above it that
// changed arrange it with the next frame, so they arrange it now, from the
// top down.
QRectF laidOut(QQuickItem* item) {
    QList<QQuickItem*> above;
    for (QQuickItem* at = item->parentItem(); at != nullptr; at = at->parentItem()) {
        if (at->inherits("QQuickLayout") || at->inherits("QQuickBasePositioner")) {
            above.prepend(at);
        }
    }
    for (QQuickItem* layout : above) {
        layout->ensurePolished();
    }
    return item->mapRectToScene(QRectF(0.0, 0.0, item->width(), item->height()));
}

// Whether a person reads `item` before `other`, in a bar or in a panel: it
// lies wholly to its left in a bar (and not on a row below it, as the command
// bar's two rows are read one after the other), wholly above it in a panel. Beside each
// other in a panel they may come either way: its rows grow with the font,
// which the smoke test's has taller than a person's.
bool readsBefore(QQuickItem* item, QQuickItem* other, bool bar) {
    const QRectF one = laidOut(item);
    const QRectF two = laidOut(other);
    constexpr double kSlack = 0.5;
    if (bar) {
        return one.right() <= two.left() + kSlack && one.top() < two.bottom() - kSlack;
    }
    return one.bottom() <= two.top() + kSlack;
}

} // namespace

void reportSmokeTest(bool ok, const QString& detail) {
    FILE* stream = ok ? stdout : stderr;
    std::fprintf(stream, "smoke-test: %s%s\n", ok ? "ok" : "FAILED",
                 detail.isEmpty() ? "" : qPrintable(QStringLiteral(" (%1)").arg(detail)));
    std::fflush(stream);
}

Startup::Startup(QQuickWindow* window, StartupOptions options, const bool& qmlWarnings,
                 const QmlNetworkAccessManagerFactory* networkFactory)
    : QObject(window), window_(window), options_(std::move(options)), qmlWarnings_(qmlWarnings),
      networkFactory_(networkFactory) {
    timer_.setInterval(kTickMilliseconds);
    connect(&timer_, &QTimer::timeout, this, &Startup::tick);
}

// A signal emitted on another thread by an object QML is connected to comes to
// the interface thread as an event posted to a bare QObject that QML makes
// for it (QQmlData::signalEmitted). QML marks the signals it is connected to
// in a mask of 64 bits, a signal's index modulo 64, so on the window a signal
// the render thread emits each frame passes for one bound in QML when it
// shares its bit with one: each frame then posts an event and wakes the
// interface thread (ADR-0265). Nothing in the app takes signals across
// threads into QML, so the smoke test counts none.
bool Startup::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MetaCall && watched != nullptr &&
        watched->metaObject() == &QObject::staticMetaObject && watched->parent() == nullptr) {
        ++threadHops_;
    }
    return QObject::eventFilter(watched, event);
}

// The signals the render thread emits on the window each frame (Qt Quick's
// threaded render loop), emitted here on a thread of their own and what that
// posted delivered: QML posts an event for each one it takes, bound in QML or
// sharing a bit of its mask with one that is. The smoke test renders on the
// interface thread, so this asks what its frames do not show. The names of
// those taken, or nothing.
QString Startup::renderSignalHops() {
    if (window_ == nullptr) {
        return {};
    }
    QStringList taken;
    const auto emitted = [this](void (QQuickWindow::*signal)()) {
        const int before = threadHops_;
        std::thread([window = window_.data(), signal] { (window->*signal)(); }).join();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        return threadHops_ > before;
    };
    const std::array<std::pair<void (QQuickWindow::*)(), const char*>, 9> frameSignals{{
        {&QQuickWindow::beforeSynchronizing, "beforeSynchronizing"},
        {&QQuickWindow::afterSynchronizing, "afterSynchronizing"},
        {&QQuickWindow::beforeRendering, "beforeRendering"},
        {&QQuickWindow::afterRendering, "afterRendering"},
        {&QQuickWindow::beforeRenderPassRecording, "beforeRenderPassRecording"},
        {&QQuickWindow::afterRenderPassRecording, "afterRenderPassRecording"},
        {&QQuickWindow::beforeFrameBegin, "beforeFrameBegin"},
        {&QQuickWindow::afterFrameEnd, "afterFrameEnd"},
        {&QQuickWindow::frameSwapped, "frameSwapped"},
    }};
    // A signal's index counts the signals before it, each class's coming
    // first among its methods.
    const QMetaObject* meta = window_->metaObject();
    std::vector<QByteArray> signalNames;
    for (int method = 0; method < meta->methodCount(); ++method) {
        if (meta->method(method).methodType() == QMetaMethod::Signal) {
            signalNames.push_back(meta->method(method).name());
        }
    }
    for (const auto& [signal, name] : frameSignals) {
        if (!emitted(signal)) {
            continue;
        }
        const auto at = std::ranges::find(signalNames, QByteArray(name));
        QStringList sharing;
        if (at != signalNames.end()) {
            const auto index = static_cast<std::size_t>(at - signalNames.begin());
            for (std::size_t other = index % 64; other < signalNames.size(); other += 64) {
                if (other != index) {
                    sharing.append(QString::fromLatin1(signalNames[other]));
                }
            }
        }
        taken.append(QStringLiteral("%1 (its bit shared with %2)")
                         .arg(QLatin1StringView(name), sharing.join(QStringLiteral(", "))));
    }
    return taken.join(QStringLiteral(", "));
}

void Startup::start() {
    if (options_.smokeTest) {
        QCoreApplication::instance()->installEventFilter(this);
        if (window_ != nullptr) {
            window_->requestActivate();
        }
    }
    if (window_ != nullptr) {
        const auto recordGraphicsApi = [this] {
            if (window_ == nullptr) {
                return;
            }
            if (const QSGRendererInterface* iface = window_->rendererInterface();
                iface != nullptr) {
                if (const auto api = iface->graphicsApi(); api != QSGRendererInterface::Unknown) {
                    graphicsApi_.store(api);
                }
            }
        };
        if (window_->isSceneGraphInitialized()) {
            recordGraphicsApi();
        }
        connect(window_, &QQuickWindow::sceneGraphInitialized, this, recordGraphicsApi,
                Qt::DirectConnection);
    }
    if (options_.lowerPanel) {
        setLowerPanel("open", true);
    }
    // Resized once it is on its screen: a size given as the window is created
    // is multiplied when it opens on a screen of another scale.
    if (options_.size && window_ != nullptr) {
        window_->resize(*options_.size);
    }
    songs_ = window_ != nullptr ? window_->findChild<DocumentSet*>() : nullptr;
    score_ = songs_ != nullptr ? songs_->current() : nullptr;
    if (songs_ != nullptr) {
        // A file that does not open closes its song again (ADR-0160).
        connect(songs_, &DocumentSet::failed, this, [this](const QString& message) {
            if (openFailure_.isEmpty()) {
                openFailure_ = message;
            }
        });
    }
    editor_ = window_ != nullptr ? window_->findChild<CaretEditor*>() : nullptr;
    if (score_ != nullptr) {
        connect(score_, &ScoreDocument::layoutChanged, this, [this] {
            laidOut_ = true;
            ++layouts_;
            layoutSteps_ += QStringLiteral(" %1").arg(stepsRun_);
        });
        connect(score_, &ScoreDocument::recoveryWritten, this, [this] { recoveryWritten_ = true; });
        connect(score_, &ScoreDocument::saveFinished, this,
                [this](const QUrl& /*file*/, bool saved) { saved_ = saved; });
    }
    if (options_.effects && window_ != nullptr) {
        effectsPanel_ = window_->findChild<QObject*>(QStringLiteral("effectsPanel"));
    }
    clock_.start();
    // The window opens the file itself; wait for its first layout and paint.
    waiting_ = !options_.file.isEmpty();
    paintsBefore_ = pagesUpdated();
    timer_.start();
}

void Startup::queueSteps() {
    using View = ScoreDocument::View;
    if (score_ == nullptr) {
        return;
    }
    if (options_.file.isEmpty()) {
        if (!options_.smokeTest) {
            return;
        }
        // Without a file the smoke test edits a new song, or makes the one
        // check of its own the command line named.
        switch (options_.smokeCheck) {
        case SmokeCheck::CrashAfterRecoveryCopy:
            queueCrashAfterRecoveryCopy();
            return;
        case SmokeCheck::Recover:
            queueRecover();
            return;
        case SmokeCheck::WindowState:
            queueWindowState();
            return;
        case SmokeCheck::HoldStill:
            queueHoldStill();
            return;
        case SmokeCheck::Follow:
            queueFollow();
            return;
        case SmokeCheck::Updates:
            queueUpdates();
            return;
        case SmokeCheck::NewSong:
            break;
        }
        queueMadeOnFirstUse();
        steps_.emplace_back([this] {
            score_->newSong(QStringLiteral("electric-guitar"));
            return true;
        });
        queueSave();
        queueAudioExport();
        queueTrackRow();
        queueLowerPanel();
        queueLowerPanelEdges();
        queuePanelPlaces();
        queueSymbols();
        queueLyricSheet();
        queueEffectsPalette();
        queueCommands();
        queueLayoutSettings();
        queueDialogMargins();
        queueLayoutMenu();
        queueLayoutIssues();
        queueChosenKeys();
        queueTabOrder();
        queueSymbolPanel();
        queuePlainText();
        return;
    }
    if (options_.smokeTest && options_.files.size() > 1) {
        queueSongs();
        return;
    }
    if (options_.smokeTest && options_.tuner) {
        queueTunerFollowsTrack();
        queueTunerFits();
        queueTunerWidens();
    }
    if (options_.smokeTest) {
        // The tool tips wear the theme: the shared tip is dressed (ToolTipStyle.qml).
        steps_.emplace_back([this] {
            const auto* style = window_->findChild<QQuickItem*>(QStringLiteral("toolTipStyle"));
            if (style == nullptr || !style->property("dressed").toBool()) {
                failure_ = QStringLiteral("the tool tips are not dressed in the theme");
            }
            return false;
        });
        // The song opened with its page across the view, at most at the
        // reading zoom (ADR-0133).
        steps_.emplace_back([this] {
            auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
            if (view == nullptr) {
                failure_ = QStringLiteral("no score view");
                return false;
            }
            if (view->property("settling").toBool()) {
                again_ = true;
                return false;
            }
            double across = 0.0;
            QMetaObject::invokeMethod(view, "widthZoom", Q_RETURN_ARG(double, across));
            const double expected = std::min(view->property("readingZoom").toDouble(), across);
            const double zoom = view->property("zoom").toDouble();
            if (expected <= 0.0 || std::abs(zoom - expected) > 1e-6) {
                failure_ = QStringLiteral("the song opened at %1 %, not %2 %")
                               .arg(zoom * 100.0)
                               .arg(expected * 100.0);
                return false;
            }
            // Zooming to fit left the view at the top of the first page, its
            // title whole (ADR-0173).
            const auto* pages = view->findChild<QQuickItem*>(QStringLiteral("pages"));
            const double top = pages != nullptr ? pages->property("originY").toDouble() -
                                                      pages->property("topMargin").toDouble()
                                                : 0.0;
            const double at = pages != nullptr ? pages->property("contentY").toDouble() : -1e9;
            if (std::abs(at - top) > 1.0) {
                failure_ =
                    QStringLiteral("the song opened scrolled %1 px from its top").arg(at - top);
            }
            return false;
        });
        // The file opened went to the top of the recent scores (kept only in
        // memory during a check), and the welcome pane's list shows it.
        steps_.emplace_back([this] {
            const auto* recent = window_->findChild<RecentScores*>();
            QStringList names;
            for (const QVariant& entry : recent != nullptr ? recent->scores() : QVariantList{}) {
                const QVariantMap map = entry.toMap();
                names.append(
                    QStringLiteral("%1 (%2)").arg(map.value(QStringLiteral("name")).toString(),
                                                  map.value(QStringLiteral("format")).toString()));
            }
            std::printf("recent: %s\n", qPrintable(names.join(QStringLiteral(", "))));
            // What opening the file changed or left out stays with it.
            std::printf("import: %lld warnings\n",
                        static_cast<long long>(score_->importWarnings().size()));
            return false;
        });
        for (const View view : std::array{View::Standard, View::Tablature, View::Both}) {
            steps_.emplace_back([this, view] {
                if (score_->view() == view || (view != View::Standard && !score_->hasTablature())) {
                    return false;
                }
                score_->setView(view);
                return true;
            });
        }
        steps_.emplace_back([this] {
            if (score_->trackNames().size() < 2) {
                return false;
            }
            score_->setTrack(ScoreDocument::kAllTracks);
            return true;
        });
        steps_.emplace_back([this] {
            if (score_->track() == 0) {
                return false;
            }
            score_->setTrack(0);
            return true;
        });
        queueMeasurePopup();
        queueTrackRow();
        if (window_->width() == 760) {
            steps_.emplace_back([this] {
                auto* more = window_->findChild<QQuickItem*>(QStringLiteral("practiceMore"));
                if (more == nullptr || !more->isVisible() ||
                    !QMetaObject::invokeMethod(more, "clicked")) {
                    failure_ = QStringLiteral("the narrow bar needs its practice menu");
                }
                return false;
            });
            steps_.emplace_back([this] {
                auto* menu = window_->findChild<QObject*>(QStringLiteral("practiceMenu"));
                if (menu == nullptr || !menu->property("visible").toBool()) {
                    failure_ = QStringLiteral("the practice menu did not open");
                    return false;
                }
                auto* contents = menu->property("contentItem").value<QQuickItem*>();
                for (const auto& name : {QStringLiteral("practiceMenuMetronome"),
                                         QStringLiteral("practiceMenuCountIn")}) {
                    auto* item = findItem(contents, name);
                    if (item == nullptr || !item->isEnabled() || !item->isVisible()) {
                        failure_ = QStringLiteral("practice menu missing %1").arg(name);
                    }
                }
                (void)QMetaObject::invokeMethod(menu, "close");
                return false;
            });
        }
        queueReadingOptions();
        queueSymbols();
        queueLyricSheet();
        queueEffectsPalette();
    }
    // Moving the transport shows the cursor; it needs no relayout. The device
    // stays closed while paused.
    const auto seekTo = [this](double seconds) {
        steps_.emplace_back([this, seconds] {
            auto* audio = window_ != nullptr ? window_->findChild<AudioController*>() : nullptr;
            if (audio != nullptr) {
                audio->seek(seconds);
            }
            return false;
        });
    };
    if (options_.smokeTest) {
        queueSymbolClick();
        queueNoteClick();
        seekTo(score_->duration() / 2.0);
        steps_.emplace_back([this] {
            clickCursor();
            return false;
        });
        queueParking();
        if (!options_.soundFont.isEmpty()) {
            queueSoundFont();
        }
        if (!options_.guitarSfz.isEmpty() || !options_.bassSfz.isEmpty()) {
            queueSfz();
        }
        queueCursorAfterEdit();
    }
    if (options_.track) {
        steps_.emplace_back([this, track = *options_.track] {
            const int before = score_->track();
            score_->setTrack(track);
            return score_->track() != before;
        });
    }
    if (options_.everyView) {
        // Notation, tablature and both on pages, then the continuous view of
        // both and the other two: a change at a time, each laid out.
        const auto show = [this](View view) {
            steps_.emplace_back([this, view] {
                if (score_->view() == view || (view != View::Standard && !score_->hasTablature())) {
                    return false;
                }
                score_->setView(view);
                return true;
            });
        };
        for (const View view : std::array{View::Standard, View::Tablature, View::Both}) {
            show(view);
        }
        steps_.emplace_back([this] {
            if (score_->continuous()) {
                return false;
            }
            score_->setContinuous(true);
            return true;
        });
        show(View::Standard);
        show(View::Tablature);
    }
    if (options_.view) {
        steps_.emplace_back([this, view = documentView(*options_.view)] {
            if (score_->view() == view) {
                return false;
            }
            score_->setView(view);
            return true;
        });
    }
    if (options_.continuous) {
        steps_.emplace_back([this] {
            if (score_->continuous()) {
                return false;
            }
            score_->setContinuous(true);
            return true;
        });
    }
    if (options_.seek) {
        seekTo(*options_.seek);
    }
}

// The layout settings dialog (ADR-0153) opens on the song's settings, and
// Letter paper chosen there lays the pages out on Letter, A4 again on undo.
// What the settings change in the layout is checked in
// tests/app/test_layout_settings.cpp (ADR-0181).
void Startup::queueLayoutSettings() {
    const auto check = scenario(QStringLiteral("layout settings"));
    // The page the score shows, in millimetres, is `width` by `height`.
    const auto onPaper = [this](double width, double height) {
        const QSizeF paper = score_->pageSize() * score_->staffSpace();
        return std::abs(paper.width() - width) < 1e-6 && std::abs(paper.height() - height) < 1e-6;
    };
    steps_.emplace_back([this, check, onPaper] {
        check(onPaper(210.0, 297.0), "a new song is not on A4");
        auto* dialog = made(QStringLiteral("layoutSettingsDialog"));
        check(dialog != nullptr, "there is none");
        if (dialog == nullptr) {
            return false;
        }
        QMetaObject::invokeMethod(dialog, "open");
        check(dialog->property("visible").toBool(), "it did not open");
        check(mapOf(dialog->property("draft")) == score_->layoutSettings(),
              "it does not show the song's settings");
        QMetaObject::invokeMethod(dialog, "choosePaper", Q_ARG(int, 3)); // Letter
        check(dialog->property("paper").toInt() == 3, "choosing Letter did not take");
        check(score_->song()->layoutSettings().paperWidth == 210.0, "the song changed before OK");
        QMetaObject::invokeMethod(dialog, "accept");
        return true;
    });
    steps_.emplace_back([this, check, onPaper] {
        const auto* dialog = window_->findChild<QObject*>(QStringLiteral("layoutSettingsDialog"));
        check(dialog != nullptr && !dialog->property("opened").toBool(), "OK did not close it");
        check(onPaper(215.9, 279.4), "the pages are not on Letter after OK");
        score_->undo();
        return true;
    });
    steps_.emplace_back([check, onPaper] {
        check(onPaper(210.0, 297.0), "undo did not bring A4 back");
        return false;
    });
}

// A dialog on AppDialog keeps its buttons clear of its bottom edge, as clear as
// its sides: the lowest button's bottom is at least 16 logical pixels from the
// dialog's edge (20 is drawn; the check leaves room for rounding).
void Startup::queueDialogMargins() {
    static constexpr std::array kDialogs{
        "unsavedDialog", "aboutDialog",          "layoutSettingsDialog", "keyboardGuide",
        "keysDialog",    "readingOptionsDialog", "pedalDialog",          "songTemplateDialog",
    };
    for (const char* name : kDialogs) {
        steps_.emplace_back([this, name] {
            if (auto* dialog = made(QString::fromLatin1(name))) {
                QMetaObject::invokeMethod(dialog, "open");
            }
            return true;
        });
        steps_.emplace_back([this, name] {
            auto* dialog = window_->findChild<QObject*>(QLatin1StringView(name));
            if (dialog == nullptr || !dialog->property("visible").toBool()) {
                if (failure_.isEmpty()) {
                    failure_ = QStringLiteral("dialog margins: %1 did not open")
                                   .arg(QLatin1StringView(name));
                }
                return false;
            }
            QVariant gap;
            QMetaObject::invokeMethod(dialog, "buttonsBottomGap", Q_RETURN_ARG(QVariant, gap));
            if (gap.toDouble() >= 0.0 && gap.toDouble() < 16.0 && failure_.isEmpty()) {
                failure_ = QStringLiteral("dialog margins: the buttons of %1 are %2 px from the "
                                          "bottom edge, under 16")
                               .arg(QLatin1StringView(name))
                               .arg(gap.toDouble());
            }
            QMetaObject::invokeMethod(dialog, "close");
            return true;
        });
    }
}

// Each command of the Layout menu (ADR-0152) from its item makes one edit at
// the caret, named as it should be; the clear dialog counts what it clears and
// clears it. What each edit does to the song is checked in
// tests/app/test_layout_adjustments.cpp (ADR-0181).
void Startup::queueLayoutMenu() {
    struct State {
        int gripMeasure = 0; ///< the measure whose grips are dragged
        LaneWork gripWork{}; ///< the layout lane before a grip's drag
    };
    const auto state = std::make_shared<State>();
    const auto check = scenario(QStringLiteral("layout menu"));
    steps_.emplace_back([this, state] {
        state->gripMeasure = score_->caretMeasure(); // where the grips are dragged later
        score_->typeDigit(5);
        return true;
    });
    // An item, the edit's name it makes and what the caret then reads.
    struct Command {
        const char* item;
        const char* edit;
        std::function<bool(const ScoreDocument&)> done;
    };
    const auto room = [](int quarters) {
        return [quarters](const ScoreDocument& score) {
            return score.caretRoom() == quarters;
        };
    };
    const auto spacing = [](int percent) {
        return [percent](const ScoreDocument& score) {
            return score.caretSpacing() == percent;
        };
    };
    const auto breaks = [](ScoreDocument::Break kind) {
        return [kind](const ScoreDocument& score) {
            return score.caretBreak() == static_cast<int>(kind);
        };
    };
    const auto locked = [](bool lock) {
        return [lock](const ScoreDocument& score) {
            const int found =
                score.layoutAdjustmentCount(false).value(QStringLiteral("breaks")).toInt();
            return lock ? found > 0 : found == 0;
        };
    };
    const std::vector<Command> commands{
        {"moreRoomItem", "Set room", room(1)},
        {"lessRoomItem", "Remove room", room(0)},
        {"lessRoomItem", "Set room", room(-1)},
        {"noRoomItem", "Remove room", room(0)},
        {"looserItem", "Change measure spacing", spacing(110)},
        {"tighterItem", "Change measure spacing", spacing(100)},
        {"tighterItem", "Change measure spacing", spacing(90)},
        {"spacedAsOthersItem", "Change measure spacing", spacing(100)},
        {"systemBreakItem", "Change breaks", breaks(ScoreDocument::Break::System)},
        {"pageBreakItem", "Change breaks", breaks(ScoreDocument::Break::Page)},
        {"keepItem", "Change breaks", breaks(ScoreDocument::Break::Keep)},
        {"autoBreakItem", "Change breaks", breaks(ScoreDocument::Break::Auto)},
        {"lockBreaksItem", "Lock system breaks", locked(true)},
        {"unlockBreaksItem", "Unlock system breaks", locked(false)},
        {"looserItem", "Change measure spacing", spacing(110)},
    };
    for (const Command& command : commands) {
        steps_.emplace_back([this, check, command] {
            // Breaks go before a measure after the first.
            if (QLatin1StringView(command.item) == QLatin1StringView("systemBreakItem")) {
                score_->caretToMeasure(1);
            }
            auto* item = window_->findChild<QObject*>(QLatin1StringView(command.item));
            check(item != nullptr, QStringLiteral("there is no %1").arg(command.item));
            if (item != nullptr) {
                QMetaObject::invokeMethod(item, "triggered");
            }
            return true;
        });
        steps_.emplace_back([this, check, command] {
            check(score_->undoName() == translateEditName(command.edit) && command.done(*score_),
                  QStringLiteral("%1 made \"%2\"").arg(command.item, score_->undoName()));
            return false;
        });
    }
    // The speed a step of 1 % up and down again from the Sound menu.
    steps_.emplace_back([this, check] {
        for (const auto& [name, speed] :
             {std::pair{"fasterItem", 101}, std::pair{"slowerItem", 100}}) {
            auto* item = window_->findChild<QObject*>(QLatin1StringView(name));
            check(item != nullptr, QStringLiteral("there is no %1").arg(QLatin1StringView(name)));
            if (item != nullptr) {
                QMetaObject::invokeMethod(item, "triggered");
            }
            check(score_->speed() == speed, QStringLiteral("%1 made the speed %2 %")
                                                .arg(QLatin1StringView(name))
                                                .arg(score_->speed()));
        }
        return false;
    });
    // The speed trainer on and off from the Sound menu (ADR-0195).
    steps_.emplace_back([this, check] {
        auto* audio = window_->findChild<AudioController*>();
        auto* item = window_->findChild<QObject*>(QStringLiteral("trainerItem"));
        check(audio != nullptr && item != nullptr, QStringLiteral("there is no trainerItem"));
        if (audio != nullptr && item != nullptr) {
            QMetaObject::invokeMethod(item, "triggered");
            check(audio->trainer(), QStringLiteral("trainerItem left the trainer off"));
            QMetaObject::invokeMethod(item, "triggered");
            check(!audio->trainer(), QStringLiteral("trainerItem left the trainer on"));
        }
        return false;
    });
    // The marks of the spacing left on measure 1: shown and hidden again,
    // neither laying out nor painting a page.
    steps_.emplace_back([this, check] {
        auto* item = window_->findChild<QObject*>(QStringLiteral("layoutMarksItem"));
        check(item != nullptr, QStringLiteral("there is no layoutMarksItem"));
        if (item == nullptr) {
            return false;
        }
        const auto asked = score_->layoutWork().asked;
        const int painted = pagesUpdated();
        QMetaObject::invokeMethod(item, "triggered");
        QList<QQuickItem*> marks;
        shownItems(window_->contentItem(), QLatin1StringView("layoutMark"), marks);
        check(marks.size() == 1 && item->property("chosen").toBool(),
              QStringLiteral("%1 layout marks shown, not 1").arg(marks.size()));
        QMetaObject::invokeMethod(item, "triggered");
        marks.clear();
        shownItems(window_->contentItem(), QLatin1StringView("layoutMark"), marks);
        check(marks.isEmpty(), QStringLiteral("the layout marks stay when hidden"));
        check(score_->layoutWork().asked == asked && pagesUpdated() == painted,
              QStringLiteral("showing the layout marks laid out or painted a page"));
        return false;
    });
    // The grips (A16), with the pointer: the caret's measure has one per
    // column and one at its barline; a drag of eight steps is one undo step
    // and lays out no more than it has steps; Escape leaves the song as it
    // was; a drag off a grip does not edit.
    const auto press = [this](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
        QMouseEvent event(type, at, at, window_->mapToGlobal(at),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(window_, &event);
    };
    // Drags the first grip `steps` quarter staff spaces right; Escape before
    // letting go when `escape`.
    const auto drag = [this, press, check](int steps, bool escape) {
        QList<QQuickItem*> grips;
        shownItems(window_->contentItem(), QLatin1StringView("layoutGrip"), grips);
        const auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        check(grips.size() >= 2 && view != nullptr,
              QStringLiteral("%1 grips on the caret's measure").arg(grips.size()));
        if (grips.size() < 2 || view == nullptr) {
            return;
        }
        const double quarter =
            0.25 * view->property("unit").toDouble() * view->property("shownZoom").toDouble();
        // The grip in the middle of the view, where the pointer reaches it.
        const auto centre = [](const QQuickItem* item) {
            return item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        };
        if (auto* pages = window_->findChild<QQuickItem*>(QStringLiteral("pages"))) {
            pages->setProperty("contentY", pages->property("contentY").toDouble() +
                                               centre(grips.front()).y() - centre(pages).y());
        }
        const QPointF from = centre(grips.front());
        press(QEvent::MouseButtonPress, from, Qt::LeftButton);
        for (int step = 1; step <= steps; ++step) {
            press(QEvent::MouseMove, from + QPointF(quarter * step, 0.0), Qt::LeftButton);
        }
        if (escape) {
            pressKey(Qt::Key_Escape);
        }
        press(QEvent::MouseButtonRelease, from + QPointF(quarter * steps, 0.0), Qt::NoButton);
    };
    steps_.emplace_back([this, state, check, drag] {
        auto* item = window_->findChild<QObject*>(QStringLiteral("layoutMarksItem"));
        if (item != nullptr) {
            QMetaObject::invokeMethod(item, "triggered"); // shown again
        }
        score_->caretToMeasure(state->gripMeasure);
        QList<QQuickItem*> grips;
        shownItems(window_->contentItem(), QLatin1StringView("layoutGrip"), grips);
        // The fret typed first and the barline.
        check(grips.size() == 2, QStringLiteral("%1 grips, not 2").arg(grips.size()));
        state->gripWork = score_->layoutWork();
        drag(8, false);
        return true;
    });
    steps_.emplace_back([this, state, check, drag] {
        const LaneWork work = score_->layoutWork();
        check(score_->undoName() == translateEditName(core::edit_names::kSetRoom) &&
                  score_->caretRoom() == 8 && !score_->previewing(),
              QStringLiteral("the drag made \"%1\", room %2")
                  .arg(score_->undoName())
                  .arg(score_->caretRoom()));
        check(work.asked - state->gripWork.asked == 9 && work.run - state->gripWork.run <= 8,
              QStringLiteral("a drag of eight steps asked %1 layouts and ran %2")
                  .arg(work.asked - state->gripWork.asked)
                  .arg(work.run - state->gripWork.run));
        gripSong_ = score_->song();
        drag(4, true);
        return true;
    });
    steps_.emplace_back([this, check, press] {
        check(score_->song() == gripSong_ &&
                  score_->undoName() == translateEditName(core::edit_names::kSetRoom) &&
                  !score_->previewing(),
              QStringLiteral("Escape left room %1").arg(score_->caretRoom()));
        // Off the grips the pointer drags the pages, never a grip.
        const auto* pages = window_->findChild<QQuickItem*>(QStringLiteral("pages"));
        if (pages != nullptr) {
            const double before = pages->property("contentY").toDouble();
            const QPointF at = pages->mapToScene(QPointF(pages->width() / 2, pages->height() / 2));
            press(QEvent::MouseButtonPress, at, Qt::LeftButton);
            for (int step = 1; step <= 6; ++step) {
                press(QEvent::MouseMove, at - QPointF(0.0, 20.0 * step), Qt::LeftButton);
            }
            press(QEvent::MouseButtonRelease, at - QPointF(0.0, 120.0), Qt::NoButton);
            check(pages->property("contentY").toDouble() != before,
                  QStringLiteral("a drag off the grips did not scroll"));
        }
        check(score_->song() == gripSong_ && !score_->previewing(),
              QStringLiteral("a drag off the grips edited the song"));
        score_->undo(); // the room
        auto* item = window_->findChild<QObject*>(QStringLiteral("layoutMarksItem"));
        if (item != nullptr) {
            QMetaObject::invokeMethod(item, "triggered"); // hidden again
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* item = window_->findChild<QObject*>(QStringLiteral("clearLayoutItem"));
        check(item != nullptr, QStringLiteral("no clear item"));
        if (item == nullptr) {
            return false;
        }
        // The menu item makes the dialog the first time (START-1).
        QMetaObject::invokeMethod(item, "triggered");
        auto* dialog = window_->findChild<QObject*>(QStringLiteral("clearLayoutDialog"));
        auto* text = window_->findChild<QObject*>(QStringLiteral("clearLayoutCount"));
        check(dialog != nullptr && text != nullptr, QStringLiteral("no clear dialog"));
        if (dialog == nullptr || text == nullptr) {
            return false;
        }
        check(dialog->property("visible").toBool(),
              QStringLiteral("the clear dialog did not open"));
        // The spacing left on one measure, said in the dialog's text, a number
        // whatever the language.
        const QString said = text->property("text").toString();
        check(score_->layoutAdjustmentCount(false).value(QStringLiteral("total")).toInt() == 1 &&
                  !dialog->property("selected").toBool() && said.contains(QLatin1Char('1')),
              QStringLiteral("the clear dialog does not count the spacing left: %1").arg(said));
        QMetaObject::invokeMethod(dialog, "accept");
        return true;
    });
    steps_.emplace_back([this, check] {
        check(score_->undoName() == translateEditName(core::edit_names::kClearLayoutAdjustments) &&
                  score_->layoutAdjustmentCount(false).value(QStringLiteral("total")).toInt() == 0,
              QStringLiteral("OK did not clear the layout adjustments"));
        return false;
    });
}

// The layout issues in the status bar (ADR-0150): a song with a measure wider
// than the page counts one there, its list names the measure, and choosing it
// puts the caret on it. Opens the song in place of the one edited.
// The keys of the window's commands (ADR-0202): a menu's command runs from
// its keys, from the keys given to it, and no longer from those taken from
// it, its menu item showing them. In the Keys dialog the keys pressed go to
// the command listening, a clash named before the key moves and the keys that
// type in the score refused. What the key map keeps, refuses and remembers is
// checked in tests/app/test_key_map.cpp.
void Startup::queueChosenKeys() {
    const auto check = scenario(QStringLiteral("keys"));
    const auto keyMap = [this] {
        QQmlEngine* engine = qmlEngine(window_);
        return engine != nullptr ? engine->singletonInstance<KeyMap*>(
                                       QStringLiteral("Ghostnote.App"), QStringLiteral("KeyMap"))
                                 : nullptr;
    };
    // The menu item that runs `command`.
    const auto itemOf = [this](const QString& command) -> QObject* {
        const QQmlListReference items(window_, "commandItems");
        for (qsizetype at = 0; at < items.count(); ++at) {
            if (items.at(at)->property("command").toString() == command) {
                return items.at(at);
            }
        }
        return nullptr;
    };
    const auto popupShows = [this] {
        return ghostnote::app::popupShows(window_);
    };
    const auto focusWaitStarted = std::make_shared<qint64>(-1);
    steps_.emplace_back([this, check, keyMap, itemOf, popupShows, focusWaitStarted] {
        if (popupShows()) {
            again_ = true;
            return false;
        }
        if (!ensureWindowFocus(*focusWaitStarted)) {
            return false;
        }
        KeyMap* keys = keyMap();
        const QQmlListReference items(window_, "commandItems");
        const auto* shortcuts = window_->findChild<QObject*>(QStringLiteral("commandKeys"));
        check(keys != nullptr && items.count() >= KeyMap::defaultCommands().size() &&
                  shortcuts != nullptr && shortcuts->property("count").toInt() == items.count(),
              QStringLiteral("%1 menu items name a command, with %2 shortcuts")
                  .arg(items.count())
                  .arg(shortcuts != nullptr ? shortcuts->property("count").toInt() : -1));
        QObject* songPane = itemOf(QStringLiteral("view.songAndTracks"));
        if (keys == nullptr || songPane == nullptr) {
            check(false, QStringLiteral("no key map or no Song and tracks item"));
            return false;
        }
        const auto shown = [this] {
            return window_->property("showSongPane").toBool();
        };
        const bool before = shown();
        pressKey(Qt::Key_I, Qt::ControlModifier);
        check(shown() != before, QStringLiteral("Ctrl+I did not show the song panel"));
        keys->addKey(QStringLiteral("view.songAndTracks"), QStringLiteral("F8"));
        keys->removeKey(QStringLiteral("view.songAndTracks"), QStringLiteral("Ctrl+I"));
        check(songPane->property("keys").toString() == keys->label(QStringLiteral("F8")),
              QStringLiteral("its menu item shows %1, not F8")
                  .arg(songPane->property("keys").toString()));
        pressKey(Qt::Key_I, Qt::ControlModifier);
        check(shown() != before, QStringLiteral("Ctrl+I still runs it once taken from it"));
        pressKey(Qt::Key_F8);
        check(shown() == before, QStringLiteral("F8 did not run it once given to it"));
        keys->restoreAll();
        check(songPane->property("keys").toString() == keys->label(QStringLiteral("Ctrl+I")),
              QStringLiteral("restoring the keys did not show Ctrl+I"));
        return false;
    });
    steps_.emplace_back([this, check, keyMap] {
        KeyMap* keys = keyMap();
        auto* dialog = made(QStringLiteral("keysDialog"));
        if (keys == nullptr || dialog == nullptr) {
            check(false, QStringLiteral("no Keys dialog"));
            return false;
        }
        QMetaObject::invokeMethod(dialog, "open");
        QMetaObject::invokeMethod(dialog, "catchKeys",
                                  Q_ARG(QString, QStringLiteral("edit.chord")));
        // Ctrl+M is the Measure command's: named, it stays there until given.
        pressKey(Qt::Key_M, Qt::ControlModifier);
        check(dialog->property("clash").toString() == QStringLiteral("edit.measure") &&
                  keys->owner(QStringLiteral("Ctrl+M")) == QStringLiteral("edit.measure"),
              QStringLiteral("Ctrl+M pressed for the chord symbol named %1")
                  .arg(dialog->property("clash").toString()));
        QMetaObject::invokeMethod(dialog, "give");
        check(keys->owner(QStringLiteral("Ctrl+M")) == QStringLiteral("edit.chord") &&
                  keys->keys(QStringLiteral("edit.measure")).isEmpty(),
              QStringLiteral("giving Ctrl+M left it with %1")
                  .arg(keys->owner(QStringLiteral("Ctrl+M"))));
        // A letter types in the score: refused, and Escape stops listening.
        QMetaObject::invokeMethod(dialog, "catchKeys", Q_ARG(QString, QStringLiteral("edit.text")));
        pressKey(Qt::Key_H, Qt::NoModifier, QStringLiteral("h"));
        check(!dialog->property("refusal").toString().isEmpty() &&
                  !keys->keys(QStringLiteral("edit.text")).contains(QStringLiteral("H")),
              QStringLiteral("H was not refused"));
        pressKey(Qt::Key_Escape);
        check(dialog->property("catching").toString().isEmpty() &&
                  dialog->property("visible").toBool(),
              QStringLiteral("Escape did not stop listening, or closed the dialog"));
        // F6, which nothing has, is given at once.
        QMetaObject::invokeMethod(dialog, "catchKeys", Q_ARG(QString, QStringLiteral("edit.text")));
        pressKey(Qt::Key_F6);
        check(keys->owner(QStringLiteral("F6")) == QStringLiteral("edit.text") &&
                  dialog->property("catching").toString().isEmpty(),
              QStringLiteral("F6 was not given to the text command"));
        QMetaObject::invokeMethod(dialog, "close");
        keys->restoreAll();
        return false;
    });
    steps_.emplace_back([this, check, popupShows] {
        if (popupShows()) {
            again_ = true;
            return false;
        }
        // F1 opens the keyboard guide (ADR-0205), made as it first opens:
        // every line of it, the note effects among them.
        pressKey(Qt::Key_F1);
        auto* guide = window_->findChild<QObject*>(QStringLiteral("keyboardGuide"));
        if (guide == nullptr) {
            check(false, QStringLiteral("F1 made no keyboard guide"));
            return false;
        }
        std::size_t lines = CaretEditor::kEffectCount;
        for (const GuideSection& section : keyboardGuide()) {
            lines += section.lines.size();
        }
        const int rows = guide->property("rows").value<QJSValue>().property("length").toInt();
        check(guide->property("visible").toBool() && std::cmp_equal(rows, lines),
              QStringLiteral("F1 showed a guide of %1 lines, not %2").arg(rows).arg(lines));
        // Its button shows the Keys dialog in its place.
        QMetaObject::invokeMethod(guide, "chooseKeys");
        auto* keysDialog = window_->findChild<QObject*>(QStringLiteral("keysDialog"));
        check(!guide->property("opened").toBool() && keysDialog != nullptr &&
                  keysDialog->property("visible").toBool(),
              QStringLiteral("Choose keys did not take the guide to the Keys dialog"));
        if (keysDialog != nullptr) {
            QMetaObject::invokeMethod(keysDialog, "close");
        }
        return false;
    });
}

// The Tab key goes round the controls the window shows, each once and in
// sight, in the order a person reads them (ADR-0235): the command bar, the song string, the
// tool row, the note effects, the score, the song panel and the status bar,
// then the score again. Shift+Tab goes round the other way. Where the system's
// Tab reaches only text (macOS, until its keyboard navigation is turned on),
// there is no round to go.
void Startup::queueTabOrder() {
    if (QGuiApplication::styleHints()->tabFocusBehavior() != Qt::TabFocusAllControls) {
        tabOrder_ = QStringLiteral("tab order: not checked, Tab reaches only text here");
        return;
    }
    const auto check = scenario(QStringLiteral("tab order"));
    // Both sides of the score shown when the window is roomy enough for both,
    // and no popup holding the keys.
    steps_.emplace_back([this] {
        if (popupShows(window_)) {
            again_ = true;
            return false;
        }
        const bool roomy = window_->property("roomy").toBool();
        window_->setProperty("showSongPane", roomy);
        if (auto* palette = window_->findChild<QObject*>(QStringLiteral("effectsPanel"))) {
            palette->setProperty("opened", true);
        }
        return false;
    });
    steps_.emplace_back([this, check] {
        auto* score = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        auto* palette = window_->findChild<QQuickItem*>(QStringLiteral("effectsPanel"));
        auto* songPane = window_->findChild<QQuickItem*>(QStringLiteral("songPane"));
        auto* dock = window_->findChild<QQuickItem*>(QStringLiteral("rightDock"));
        if (score == nullptr || palette == nullptr || songPane == nullptr || dock == nullptr) {
            check(false, QStringLiteral("no score, note effects or song panel"));
            return false;
        }
        // Once both (or the palette alone in a narrower window) have slid in.
        const bool roomy = window_->property("roomy").toBool();
        if (!palette->property("ready").toBool() ||
            palette->width() < palette->property("fullWidth").toDouble() ||
            (roomy && dock->width() < songPane->width())) {
            again_ = true;
            return false;
        }
        // On a busy machine they slide in with no frame drawn, which leaves what
        // moved or showed with them where it was.
        static_cast<void>(window_->grabWindow());
        score->forceActiveFocus(Qt::TabFocusReason);
        QQuickItem* start = tabStop(window_->activeFocusItem());
        if (start != score) {
            check(false, QStringLiteral("the score did not take the keyboard"));
            return false;
        }
        // Round the window one way, from the score back to it: what went
        // wrong, if anything.
        const auto round = [this, start](bool forward, QList<QQuickItem*>& stops) {
            const QString key = forward ? QStringLiteral("Tab") : QStringLiteral("Shift+Tab");
            for (int pressed = 0; pressed < kMostTabStops; ++pressed) {
                if (forward) {
                    pressKey(Qt::Key_Tab);
                } else {
                    pressKey(Qt::Key_Backtab, Qt::ShiftModifier);
                }
                QQuickItem* focused = window_->activeFocusItem();
                const QString from = describeControl(stops.isEmpty() ? start : stops.constLast());
                if (focused == nullptr) {
                    return QStringLiteral("%1 from %2 left the keyboard with nothing")
                        .arg(key, from);
                }
                QQuickItem* stop = tabStop(focused);
                if (stop == start) {
                    return QString();
                }
                if (inPopup(stop)) {
                    return QStringLiteral("%1 from %2 went into a popup").arg(key, from);
                }
                if (const QQuickItem* view = viewHiding(stop); view != nullptr) {
                    const QRectF box = stop->mapRectToItem(view, stop->boundingRect());
                    return QStringLiteral(
                               "%1 from %2 went out of sight, to %3 in %4, at %5,%6 %7x%8 of %9")
                        .arg(key, from, describeControl(stop), describeControl(view))
                        .arg(box.x())
                        .arg(box.y())
                        .arg(box.width())
                        .arg(box.height())
                        .arg(QStringLiteral("%1x%2").arg(view->width()).arg(view->height()));
                }
                stops.append(stop);
            }
            return QStringLiteral("%1 did not come back to the score in %2 stops")
                .arg(key)
                .arg(kMostTabStops);
        };
        QList<QQuickItem*> forward;
        QList<QQuickItem*> backward;
        QString problem = round(true, forward);
        if (problem.isEmpty()) {
            problem = round(false, backward);
        }
        if (!problem.isEmpty()) {
            check(false, problem);
            return false;
        }
        QList<QQuickItem*> stops{start};
        stops.append(forward);
        // Each control the window shows, once.
        QStringList missed;
        for (QQuickItem* control : tabStops(window_->contentItem())) {
            const auto times = stops.count(control);
            if (times != 1) {
                missed.append(
                    QStringLiteral("%1 %2 times").arg(describeControl(control)).arg(times));
            }
        }
        check(missed.isEmpty(),
              QStringLiteral("Tab reached %1").arg(missed.join(QStringLiteral(", "))));
        // Shift+Tab the same way back.
        const QList<QQuickItem*> back(forward.crbegin(), forward.crend());
        if (backward != back) {
            qsizetype at = 0;
            while (at < backward.size() && at < back.size() && backward[at] == back[at]) {
                ++at;
            }
            check(false, QStringLiteral("Shift+Tab went to %1, not %2")
                             .arg(at < backward.size() ? describeControl(backward[at])
                                                       : QStringLiteral("the score"),
                                  at < back.size() ? describeControl(back[at])
                                                   : QStringLiteral("the score")));
        }
        // From part to part down the window and once back up, and in each
        // as it is read.
        QStringList outOfOrder;
        QStringList upward;
        for (qsizetype at = 0; at < stops.size(); ++at) {
            QQuickItem* from = stops[at];
            QQuickItem* to = stops[(at + 1) % stops.size()];
            const int fromRegion = tabRegion(from);
            const int toRegion = tabRegion(to);
            if (fromRegion < 0) {
                outOfOrder.append(
                    QStringLiteral("%1 lies outside the regions").arg(describeControl(from)));
            } else if (toRegion < fromRegion) {
                upward.append(QStringLiteral("%1 goes back up to %2")
                                  .arg(describeControl(from), describeControl(to)));
            } else if (toRegion == fromRegion &&
                       readsBefore(to, from, kTabRegions[static_cast<std::size_t>(toRegion)].bar)) {
                outOfOrder.append(QStringLiteral("%1 goes back to %2")
                                      .arg(describeControl(from), describeControl(to)));
            }
        }
        // Once, from the status bar to the command bar.
        if (upward.size() > 1) {
            outOfOrder.append(upward);
        }
        check(outOfOrder.isEmpty(),
              QStringLiteral("Tab is out of order: %1").arg(outOfOrder.join(QStringLiteral("; "))));
        // How many in each part, for the log.
        std::array<int, kTabRegions.size()> counts{};
        for (const QQuickItem* stop : stops) {
            if (const int region = tabRegion(stop); region >= 0) {
                ++counts[static_cast<std::size_t>(region)];
            }
        }
        QStringList parts;
        for (std::size_t at = 0; at < kTabRegions.size(); ++at) {
            if (counts[at] > 0) {
                parts.append(QStringLiteral("%1 %2")
                                 .arg(QLatin1StringView(kTabRegions[at].name))
                                 .arg(counts[at]));
            }
        }
        tabOrder_ = QStringLiteral("tab order: %1 controls round the window (%2)")
                        .arg(stops.size())
                        .arg(parts.join(QStringLiteral(", ")));
        return false;
    });
    // The keyboard that nothing has goes to the score: a dialog that closes may
    // give it back to an item of a menu gone by then.
    steps_.emplace_back([this] {
        if (auto* score = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"))) {
            score->setFocus(false);
        }
        return false;
    });
    const auto lostAt = std::make_shared<qint64>(-1);
    steps_.emplace_back([this, check, lostAt] {
        const auto* score = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        const bool back = score != nullptr && score->hasActiveFocus();
        if (!back && !settle(*lostAt, 1000)) {
            return false;
        }
        check(back, QStringLiteral("the keyboard nothing had did not go to the score"));
        return false;
    });
}

// The symbols beside the score (ADR-0477): the three views, the forms of one,
// the key that looks for one and the edge that sizes them.
void Startup::queueSymbolPanel() {
    const auto check = scenario(QStringLiteral("symbols"));
    const auto item = [this](const char* name) {
        return findItem(window_->contentItem(), QLatin1StringView(name));
    };
    const auto click = [check, item](const char* name) {
        QQuickItem* button = item(name);
        check(button != nullptr, QStringLiteral("no %1").arg(QLatin1StringView(name)));
        if (button != nullptr) {
            QMetaObject::invokeMethod(button, "clicked");
        }
    };
    // The tracks in view share their edge (ADR-0492).
    steps_.emplace_back([this, check] {
        auto* layout = window_->findChild<PanelLayout*>();
        check(layout != nullptr, "no layout of the panels");
        if (layout != nullptr) {
            layout->show(QStringLiteral("sight"));
        }
        return false;
    });
    steps_.emplace_back([this, item] {
        // An edge that was closed slides open from no width at all.
        if (const auto* eye = item("sightEye"); eye == nullptr || !eye->isVisible()) {
            again_ = true;
            againWhy_ = QStringLiteral("the tracks in view have no eyes");
            return false;
        }
        controls_.walk(window_->contentItem());
        if (auto* layout = window_->findChild<PanelLayout*>()) {
            layout->show(QStringLiteral("note-effects"));
        }
        return false;
    });
    // A guitar: the song has other instruments by now, without bends.
    steps_.emplace_back([this] {
        score_->newSong(QStringLiteral("electric-guitar"));
        return true;
    });
    steps_.emplace_back([this, click, item] {
        // Its symbols are made between frames.
        if (const QQuickItem* panel = item("effectsPanel");
            panel != nullptr && !panel->property("ready").toBool()) {
            again_ = true;
            againWhy_ = QStringLiteral("the symbols are not made");
            return false;
        }
        click("view-cards");
        return false;
    });
    auto card = std::make_shared<double>(0.0);
    steps_.emplace_back([check, item, click, card] {
        const QQuickItem* tie = item("symbol-tie");
        check(tie != nullptr, "no card for a tie");
        *card = tie != nullptr ? tie->width() : 0.0;
        click("view-list");
        return false;
    });
    steps_.emplace_back([check, item, click, card] {
        const QQuickItem* tie = item("symbol-tie");
        check(tie != nullptr && tie->width() > 2.0 * *card, "the list shows cards");
        click("group-pitch"); // its cards are made once it comes near
        return false;
    });
    steps_.emplace_back([click] {
        click("forms-bend");
        return false;
    });
    steps_.emplace_back([check, item, click] {
        check(item("curveGraph") != nullptr, "the forms of a bend have no curve");
        click("view-all");
        return false;
    });
    steps_.emplace_back([check, item, click] {
        check(item("symbol-tie") == nullptr, "cards show beside every sign");
        click("view-cards");
        return false;
    });
    steps_.emplace_back([this, check] {
        QMetaObject::invokeMethod(window_, "findSymbol");
        return false;
    });
    steps_.emplace_back([this, check, item] {
        const QQuickItem* field = item("findSymbol");
        if (field == nullptr || !field->hasActiveFocus()) {
            again_ = true;
            againWhy_ = QStringLiteral("the key of the symbols does not reach their field");
            return false;
        }
        QQuickItem* edge = item("leftDockEdge");
        check(edge != nullptr, "no edge to size it by");
        if (edge != nullptr) {
            edge->forceActiveFocus(Qt::TabFocusReason);
            pressKey(Qt::Key_Home);
        }
        return false;
    });
    steps_.emplace_back([this, check, item] {
        const QQuickItem* panel = item("effectsPanel");
        // Once it has slid to its first stop: Home made it narrower.
        if (panel == nullptr || panel->property("strip").toBool()) {
            check(false, "Home closed it to its strip");
        } else if (panel->width() >= panel->property("fullWidth").toDouble()) {
            again_ = true;
            againWhy_ = QStringLiteral("Home does not narrow the symbols");
            return false;
        }
        pressKey(Qt::Key_Return);
        return false;
    });
    steps_.emplace_back([this, item] {
        // Return closes it to its strip.
        if (const QQuickItem* panel = item("effectsPanel");
            panel != nullptr && !panel->property("strip").toBool()) {
            again_ = true;
            againWhy_ = QStringLiteral("Enter does not close the symbols to their strip");
            return false;
        }
        if (auto* layout = window_->findChild<PanelLayout*>()) {
            layout->reset();
        }
        return false;
    });
}

void Startup::queueLayoutIssues() {
    const auto check = scenario(QStringLiteral("layout issues"));
    steps_.emplace_back([this, check] {
        check(window_->findChild<QQuickItem*>(QStringLiteral("layoutIssuesLabel")) == nullptr,
              "the status bar counts layout issues before there are any");
        // 128 sixteenths with accidentals in one measure of 32/4.
        core::Song song;
        song.appendMeasures(3);
        song.addTrack(core::Track("Part", core::Instrument{.name = "Part"},
                                  {core::Staff(core::Clef::Treble)}));
        song.measureHeader(1).timeSignature = core::TimeSignature(32, 4);
        std::vector<core::Beat>& beats = song.track(0).staff(0).measure(1).voices[0].beats;
        for (int b = 0; b < 128; ++b) {
            beats.push_back(core::Beat{
                .duration = core::Duration(core::NoteValue::Sixteenth),
                .notes = {core::Note{.pitch = core::Pitch::fromMidi(b % 2 == 0 ? 73 : 63)}}});
        }
        if (!scratch_) {
            scratch_.emplace();
        }
        const QString file = scratch_->filePath(QStringLiteral("too-wide.ghost"));
        io::saveNative(song, std::filesystem::path(file.toStdU16String()));
        score_->open(QUrl::fromLocalFile(file));
        return true;
    });
    steps_.emplace_back([this, check] {
        const QStringList issues = score_->layoutIssueList();
        QStringList found;
        for (const PageIssues& page : score_->pageIssues()) {
            for (const notation::LayoutIssue& issue : *page) {
                found.append(QStringLiteral("%1 in measure %2")
                                 .arg(QLatin1StringView(notation::issueKindName(issue.kind)))
                                 .arg(issue.measure + 1));
            }
        }
        std::printf("layout issues: %d (%s)\n", score_->layoutIssueCount(),
                    qPrintable(found.join(QStringLiteral(", "))));
        check(score_->layoutIssueCount() == static_cast<int>(issues.size()) &&
                  issues.contains(ScoreDocument::tr("Measure %1 is wider than the page").arg(2)),
              "the measure too wide is not among the issues");
        check(window_->findChild<QQuickItem*>(QStringLiteral("layoutIssuesLabel")) != nullptr,
              "the status bar does not count the layout issues");
        QMetaObject::invokeMethod(window_, "showLayoutIssues");
        auto* dialog = window_->findChild<QObject*>(QStringLiteral("layoutIssuesDialog"));
        check(dialog != nullptr && dialog->property("visible").toBool(),
              "the list of layout issues did not open");
        const auto at = static_cast<int>(
            issues.indexOf(ScoreDocument::tr("Measure %1 is wider than the page").arg(2)));
        QMetaObject::invokeMethod(window_, "showLayoutIssue", Q_ARG(int, std::max(at, 0)));
        check(score_->caretMeasure() == 1, "choosing the issue did not take the caret to it");
        return false;
    });
}

// A new song asked for in the window while a save is written (ADR-0107,
// ADR-0160) opens beside the song saved at once, which is not asked to be
// saved; the new song, unchanged, closes without asking and the saved one
// shows again. The steps after these edit a new song. That the save goes on
// and the song is saved is checked in tests/app/test_document_set.cpp, what a
// save writes and marks in tests/app/test_score_saving.cpp (ADR-0181).
void Startup::queueSave() {
    const auto check = scenario(QStringLiteral("save"));
    steps_.emplace_back([this] {
        score_->setSongTitle(QStringLiteral("Waiting"));
        return true;
    });
    steps_.emplace_back([this] {
        if (!scratch_) {
            scratch_.emplace();
        }
        saved_.reset();
        score_->save(QUrl::fromLocalFile(scratch_->filePath(QStringLiteral("waiting"))));
        QMetaObject::invokeMethod(window_, "newSong");
        window_->setProperty("showSongPane", false);
        return false;
    });
    steps_.emplace_back([this, check] {
        if (!saved_ || songs_->current()->busy()) {
            again_ = true;
            return false;
        }
        const auto* unsaved = window_->findChild<QObject*>(QStringLiteral("unsavedDialog"));
        check(unsaved == nullptr || !unsaved->property("visible").toBool(),
              "a song saved while a new one opened was asked to be saved");
        check(songs_->count() == 2 && songs_->current() != score_ &&
                  songs_->current()->song() != nullptr && !songs_->current()->modified(),
              "the new song asked for while saving did not open beside it");
        QMetaObject::invokeMethod(window_, "closeSong");
        return false;
    });
    steps_.emplace_back([this, check] {
        check(songs_->count() == 1 && songs_->current() == score_,
              "closing the new song did not show the song before it");
        score_->newSong(QStringLiteral("electric-guitar"));
        return true;
    });
}

// Exports the song as audio through the window's sound (ADR-0250): the status
// bar shows how far it got and a button that stops it, both walked as the
// export starts (ADR-0235). Stopped by that button, it leaves no file. The
// new song is a few measures, rendered before a click could stop it: it is
// made an hour long for the export, and put back after.
void Startup::queueAudioExport() {
    const auto check = scenario(QStringLiteral("audio export"));
    // The export in depth asks first (ADR-0252): each of its choices is
    // walked once it is open, the quality of a lossy format and the loudness
    // included; Cancel writes nothing.
    steps_.emplace_back([this, check] {
        auto* dialog = made(QStringLiteral("audioExportDialog"));
        check(dialog != nullptr, "there is no audio export dialog");
        if (dialog == nullptr) {
            return false;
        }
        QMetaObject::invokeMethod(dialog, "open");
        check(dialog->property("visible").toBool(), "the audio export dialog did not open");
        QMetaObject::invokeMethod(dialog, "set", Q_ARG(QString, QStringLiteral("format")),
                                  Q_ARG(QVariant, QStringLiteral("mp3")));
        QMetaObject::invokeMethod(dialog, "set", Q_ARG(QString, QStringLiteral("normalise")),
                                  Q_ARG(QVariant, QStringLiteral("loudness")));
        check(dialog->property("suffix").toString() == QStringLiteral("mp3"),
              "choosing MP3 in the audio export dialog did not take");
        return false;
    });
    steps_.emplace_back([this] {
        if (auto* dialog = window_->findChild<QObject*>(QStringLiteral("audioExportDialog"))) {
            QMetaObject::invokeMethod(dialog, "reject");
        }
        return false;
    });
    steps_.emplace_back([this, check] {
        const auto* dialog = window_->findChild<QObject*>(QStringLiteral("audioExportDialog"));
        check(dialog != nullptr && !dialog->property("opened").toBool(),
              "Cancel did not close the audio export dialog");
        check(!score_->audioExporting(), "Cancel in the audio export dialog exported");
        return false;
    });
    steps_.emplace_back([this, check] {
        if (!scratch_) {
            scratch_.emplace();
        }
        auto* audio = window_->findChild<AudioController*>();
        if (audio == nullptr) {
            failure_ = QStringLiteral("no audio controller");
            return false;
        }
        score_->setMeasureCount(2000);
        audio->exportAudio(QUrl::fromLocalFile(scratch_->filePath(QStringLiteral("song.wav"))));
        // The worker's answer comes from the event loop, after this step:
        // the status bar shows the export now.
        controls_.walk(window_->contentItem());
        auto* stop = window_->findChild<QQuickItem*>(QStringLiteral("stopAudioExportButton"));
        const auto* label = window_->findChild<QQuickItem*>(QStringLiteral("audioExportLabel"));
        check(score_->audioExporting() && stop != nullptr && stop->isVisible() &&
                  label != nullptr &&
                  label->property("text").toString().contains(QStringLiteral("song.wav")),
              "the status bar does not show the audio export");
        if (stop != nullptr) {
            QMetaObject::invokeMethod(stop, "clicked");
        }
        return true; // the hour
    });
    steps_.emplace_back([this, check] {
        if (score_->audioExporting()) {
            again_ = true;
            return false;
        }
        // The status bar's loader lets its row go later; hidden at once.
        const auto* stop = window_->findChild<QQuickItem*>(QStringLiteral("stopAudioExportButton"));
        check(stop == nullptr || !stop->isVisible(),
              "the status bar still shows an audio export once it stopped");
        check(QDir(scratch_->path())
                  .entryList({QStringLiteral("song.wav*")}, QDir::Files | QDir::Hidden)
                  .isEmpty(),
              "an audio export stopped from the status bar left a file");
        score_->undo(); // the hour
        return true;
    });
}

// Edits a new song and, once its recovery copy is written, quits at once as a
// crash would: the copy stays, with nobody holding its lock, for
// app.smoke_recovery to find (ADR-0106).
void Startup::queueCrashAfterRecoveryCopy() {
    steps_.emplace_back([this] {
        score_->newSong(QStringLiteral("electric-guitar"));
        return true;
    });
    steps_.emplace_back([this] {
        recoveryWritten_ = false;
        score_->setSongTitle(QString::fromLatin1(kCrashedTitle));
        score_->writeRecovery();
        return true;
    });
    steps_.emplace_back([this] {
        if (!recoveryWritten_) {
            again_ = true;
            return false;
        }
        reportSmokeTest(true, QStringLiteral("left a recovery copy"));
        std::fflush(stdout);
        std::fflush(stderr);
        quitAsCrash(EXIT_SUCCESS);
    });
}

// The copy app.smoke_recovery_crash left (ADR-0106): offered at start in the
// recovery dialog, which recovers it as the song it was. That the song has
// its unsaved changes and no file, and that the copy is offered no more, is
// checked in tests/app/test_document_set.cpp (ADR-0181). Prints
// "recovery: <title>".
void Startup::queueRecover() {
    const auto check = scenario(QStringLiteral("recovery"));
    steps_.emplace_back([this] {
        auto* dialog = window_->findChild<QObject*>(QStringLiteral("recoveryDialog"));
        const QVariantList left = score_->recoverable();
        if (dialog == nullptr || !dialog->property("visible").toBool() ||
            dialog->property("count").toInt() != 1 || left.size() != 1) {
            failure_ = QStringLiteral("the recovery copy left is not offered");
            return false;
        }
        std::printf("recovery: %s\n",
                    qPrintable(left.front().toMap().value(QStringLiteral("title")).toString()));
        recoveryWritten_ = false;
        QMetaObject::invokeMethod(dialog, "recover", Q_ARG(int, 0));
        return true;
    });
    steps_.emplace_back([this, check] {
        if (!recoveryWritten_) {
            again_ = true;
            return false;
        }
        check(score_->songTitle() == QString::fromLatin1(kCrashedTitle),
              "the song recovered is not the song left");
        return false;
    });
}

// The check for a newer Ghostnote (ADR-0192) against GitHub's answers saved in a
// folder: nothing released, main a change ahead of this build. A notice tells
// it once, its button opens the dialog with main's newest change, and a second
// check tells nothing new. A build that does not know its commit cannot
// compare itself with main, and says so instead.
void Startup::queueUpdates() {
    const auto updates = [this] {
        return window_->findChild<Updates*>();
    };
    const bool knowsCommit = !update::thisBuild().commit.empty();
    steps_.emplace_back([this, updates] {
        if (updates() == nullptr) {
            failure_ = QStringLiteral("the window has no update check");
            return false;
        }
        updates()->setApi(QUrl::fromLocalFile(options_.updatesFrom).toString());
        updates()->check();
        return false;
    });
    steps_.emplace_back([this, updates, knowsCommit] {
        if (updates()->status() == QLatin1StringView("checking")) {
            again_ = true;
            return false;
        }
        const QString expected =
            knowsCommit ? QStringLiteral("new-on-main") : QStringLiteral("unknown-build");
        std::printf("updates: %s, %d change(s)\n", qPrintable(updates()->status()),
                    updates()->changes());
        if (updates()->status() != expected) {
            failure_ = QStringLiteral("the update check found %1, not %2 %3")
                           .arg(updates()->status(), expected, updates()->error());
            return false;
        }
        auto* toast = window_->findChild<QObject*>(QStringLiteral("toast"));
        auto* button = window_->findChild<QObject*>(QStringLiteral("toastButton"));
        const bool told = toast != nullptr && toast->property("shown").toBool();
        if (told != knowsCommit || button == nullptr) {
            failure_ = QStringLiteral("the update notice is %1").arg(told ? "shown" : "not shown");
            return false;
        }
        if (told) {
            std::printf("notice: %s [%s]\n", qPrintable(toast->property("message").toString()),
                        qPrintable(button->property("text").toString()));
            QMetaObject::invokeMethod(button, "clicked");
        }
        return false;
    });
    if (!knowsCommit) {
        return;
    }
    steps_.emplace_back([this] {
        auto* dialog = window_->findChild<QObject*>(QStringLiteral("updatesDialog"));
        auto* text = window_->findChild<QObject*>(QStringLiteral("updatesText"));
        auto* summary = window_->findChild<QObject*>(QStringLiteral("updatesSummary"));
        if (dialog == nullptr || text == nullptr || summary == nullptr ||
            !dialog->property("visible").toBool()) {
            failure_ = QStringLiteral("the notice's button did not open the update dialog");
            return false;
        }
        std::printf("dialog: %s %s\n", qPrintable(text->property("text").toString()),
                    qPrintable(summary->property("text").toString()));
        if (!summary->property("text").toString().contains(
                QStringLiteral("Keep the caret where it was")) ||
            !summary->property("visible").toBool()) {
            failure_ = QStringLiteral("the update dialog does not show main's newest change");
            return false;
        }
        QMetaObject::invokeMethod(dialog, "close");
        return false;
    });
    // Asked again once the dialog is gone (news shown in an open dialog gets
    // no notice): the same news, told already.
    steps_.emplace_back([this, updates] {
        auto* dialog = window_->findChild<QObject*>(QStringLiteral("updatesDialog"));
        if (dialog->property("visible").toBool()) {
            again_ = true;
            return false;
        }
        updates()->check();
        return false;
    });
    steps_.emplace_back([this, updates] {
        if (updates()->status() == QLatin1StringView("checking")) {
            again_ = true;
            return false;
        }
        auto* toast = window_->findChild<QObject*>(QStringLiteral("toast"));
        if (toast == nullptr || toast->property("shown").toBool()) {
            failure_ = QStringLiteral("the same news was told twice");
        }
        return false;
    });
}

// Opens a song whose texts contain HTML/img markup pointing to a local TCP
// listener, opens the panels, popups and dialogs that show song, recovery and
// update texts, and verifies that every label renders them as plain text and
// zero network requests are made (SEC-1).
void Startup::queuePlainText() {
    struct ProbeState {
        QTcpServer server;
        int hits = 0;
        QString probe;
        std::optional<QTemporaryDir> updatesDir;
        bool opened = false;
        double chordHeight = 0.0;
        double chordViewHeight = 0.0;
    };
    const auto state = std::make_shared<ProbeState>();
    const auto check = scenario(QStringLiteral("plain-text"), Report::Now);

    // Step 1: start the local TCP probe, write a markup .ghost song and open it
    // alongside the current song so SongTabs also displays the title.
    steps_.emplace_back([this, state, check] {
        if (!state->server.listen(QHostAddress::LocalHost)) {
            check(false, QStringLiteral("could not start probe listener"));
            return false;
        }
        connect(&state->server, &QTcpServer::newConnection, this, [state] {
            ++state->hits;
            while (QTcpSocket* socket = state->server.nextPendingConnection()) {
                socket->disconnectFromHost();
                socket->deleteLater();
            }
        });
        state->probe = QStringLiteral("Probe <img src=\"http://127.0.0.1:%1/probe.png\">")
                           .arg(state->server.serverPort());
        const std::string probeUtf8 = state->probe.toStdString();

        if (!scratch_) {
            scratch_.emplace();
        }
        const auto* preset = core::findInstrumentPreset("electric-guitar");
        if (preset == nullptr || songs_ == nullptr) {
            check(false, QStringLiteral("missing preset or DocumentSet"));
            return false;
        }
        core::Song song;
        song.info().title = probeUtf8;
        song.info().artist = probeUtf8;
        song.addTrack(core::Track::fromPreset(*preset));
        song.addTrack(core::Track::fromPreset(*preset));
        song.appendMeasures(2);
        song.measureHeader(0).section = probeUtf8;
        song.track(0).setName(probeUtf8);
        song.track(1).setName(probeUtf8);
        core::Beat beat;
        beat.duration = core::Duration(core::NoteValue::Quarter);
        beat.chord = core::SharedOptional<core::ChordSymbol>(core::ChordSymbol{.name = probeUtf8});
        beat.text = core::SharedOptional<std::string>(probeUtf8);
        beat.lyrics = core::SharedOptional<std::vector<core::Syllable>>(
            std::vector<core::Syllable>{{.text = probeUtf8}});
        song.track(0).staff(0).measure(0).voices[0].beats.push_back(beat);
        song.setLoops({core::NamedLoop{.name = probeUtf8, .first = 0, .last = 0}});

        const QString filePath = scratch_->filePath(QStringLiteral("markup-probe.ghost"));
        io::saveNative(song, std::filesystem::path(filePath.toStdU16String()));
        songs_->open({QUrl::fromLocalFile(filePath)});
        state->opened = true;
        return false;
    });

    // Step 2: wait until the markup song finishes opening and laying out.
    steps_.emplace_back([this, state] {
        if (!state->opened || songs_ == nullptr || songs_->count() < 2) {
            again_ = true;
            return false;
        }
        const ScoreDocument* markup = songs_->at(1);
        if (markup == nullptr || markup->status() != ScoreDocument::Status::Ready ||
            markup->busy() || markup->pageCount() == 0) {
            again_ = true;
            return false;
        }
        return false;
    });

    // Step 3: open SongPane and LowerPanel first so scoreView updates its
    // shrunk geometry before popups position themselves inside it.
    steps_.emplace_back([this] {
        window_->setProperty("showSongPane", true);
        setLowerPanel("open", true);
        return true;
    });

    // Open the caret popups with markup payloads.
    steps_.emplace_back([this] {
        if (auto* view = window_->findChild<QObject*>(QStringLiteral("scoreView"))) {
            QMetaObject::invokeMethod(view, "openMixPopupAtCaret");
            QMetaObject::invokeMethod(view, "openChordPopupAtCaret");
        }
        return false;
    });

    // A row of chord suggestions can arrive after the card was positioned.
    // Start near the bottom, then make the suggestions wrap as they do on
    // opening. The card's background must remain in the score it belongs to.
    steps_.emplace_back([this, state] {
        auto* popup = window_->findChild<QObject*>(QStringLiteral("chordPopup"));
        const auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        if (popup == nullptr || view == nullptr) {
            failure_ = QStringLiteral("the chord popup did not open over the score");
            return false;
        }
        if (!popup->property("opened").toBool()) {
            again_ = true;
            return false;
        }
        state->chordHeight = popup->property("height").toDouble();
        state->chordViewHeight = view->height();
        popup->setProperty("y", state->chordViewHeight - state->chordHeight - 8.0);
        const QStringList chords{state->probe,
                                 QStringLiteral("Cmaj7/E"),
                                 QStringLiteral("G7/B"),
                                 QStringLiteral("Dm7/F"),
                                 QStringLiteral("Ebmaj7/G"),
                                 QStringLiteral("F#m7/A"),
                                 QStringLiteral("Abmaj7/C"),
                                 QStringLiteral("Bb7/D"),
                                 QStringLiteral("Amaj7/C#")};
        popup->setProperty("offered", chords);
        return true;
    });
    steps_.emplace_back([this, state] {
        const auto* popup = window_->findChild<QObject*>(QStringLiteral("chordPopup"));
        const auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        const auto* background =
            popup != nullptr ? popup->property("background").value<QQuickItem*>() : nullptr;
        if (view == nullptr || background == nullptr || !background->isVisible()) {
            failure_ = QStringLiteral("the chord popup has no visible background");
            return false;
        }
        if (popup->property("height").toDouble() < state->chordHeight + 9.0) {
            again_ = true;
            return false;
        }
        const QRectF drawn = background->mapRectToItem(view, background->boundingRect());
        if (std::abs(view->height() - state->chordViewHeight) > 0.5) {
            failure_ = QStringLiteral("the score changed height while the chord popup grew");
        } else if (drawn.top() < -0.5 || drawn.bottom() > view->height() + 0.5) {
            failure_ =
                QStringLiteral("the grown chord popup background spans %1 to %2 in a %3-high view")
                    .arg(drawn.top())
                    .arg(drawn.bottom())
                    .arg(view->height());
        }
        return false;
    });
    // Open RecoveryDialog, UpdatesDialog and the toast with markup payloads.
    steps_.emplace_back([this, state, check] {
        if (auto* recovery = made(QStringLiteral("recoveryDialog"))) {
            const QVariantMap copy{
                {QStringLiteral("title"), state->probe},
                {QStringLiteral("source"),
                 QUrl::fromLocalFile(QStringLiteral("/tmp/") + state->probe +
                                     QStringLiteral(".ghost"))},
                {QStringLiteral("written"), QDateTime::currentDateTime()},
                {QStringLiteral("file"), QStringLiteral("probe")},
            };
            QMetaObject::invokeMethod(recovery, "offer",
                                      Q_ARG(QVariant, QVariant(QVariantList{copy})));
        }
        if (auto* toast = window_->findChild<QObject*>(QStringLiteral("toast"))) {
            QMetaObject::invokeMethod(toast, "show", Q_ARG(QString, state->probe));
        }

        // Feed UpdatesDialog a fake GitHub commit summary containing markup.
        state->updatesDir.emplace();
        QDir dir(state->updatesDir->path());
        dir.mkpath(QStringLiteral("repos/ghost-in-the-groove/ghostnote"));
        QFile releasesFile(
            dir.filePath(QStringLiteral("repos/ghost-in-the-groove/ghostnote/releases")));
        if (releasesFile.open(QIODevice::WriteOnly)) {
            releasesFile.write("[]");
        }
        QFile commitsFile(
            dir.filePath(QStringLiteral("repos/ghost-in-the-groove/ghostnote/commits")));
        if (commitsFile.open(QIODevice::WriteOnly)) {
            const QByteArray payload =
                R"([{"sha":"2222222222222222222222222222222222222222","commit":{"message":")" +
                state->probe.toUtf8().replace("\\", "\\\\").replace("\"", "\\\"") +
                R"(","committer":{"date":"2099-01-01T00:00:00Z"}}}])";
            commitsFile.write(payload);
        }
        if (auto* updates = window_->findChild<Updates*>()) {
            updates->setBuild({.version = "0.2.0",
                               .commit = "1111111111111111111111111111111111111111",
                               .commitTime = 1795166130});
            updates->setApi(QUrl::fromLocalFile(state->updatesDir->path()).toString());
            updates->check();
            if (auto* dialog = made(QStringLiteral("updatesDialog"))) {
                QMetaObject::invokeMethod(dialog, "open");
            }
        } else {
            check(false, QStringLiteral("missing Updates object"));
        }
        return false;
    });

    // Step 4: let QML process images/layout for a few ticks without blocking,
    // then verify every visible QML text showing the markup uses PlainText
    // and that the probe server received zero connections.
    const auto settledAt = std::make_shared<qint64>(-1);
    steps_.emplace_back([this, settledAt] {
        if (auto* updates = window_->findChild<Updates*>()) {
            if (updates->status() == QLatin1StringView("checking")) {
                again_ = true;
                return false;
            }
        }
        (void)settle(*settledAt, 150);
        return false;
    });

    steps_.emplace_back([this, state, check] {
        int matchedLabels = 0;
        const auto visitText = [&](QQuickItem* root, const auto& fn) -> void {
            std::vector<QQuickItem*> stack{root};
            while (!stack.empty()) {
                QQuickItem* item = stack.back();
                stack.pop_back();
                if (item == nullptr) {
                    continue;
                }
                if (item->inherits("QQuickText")) {
                    fn(item);
                }
                for (QQuickItem* child : item->childItems()) {
                    stack.push_back(child);
                }
            }
        };
        visitText(window_->contentItem(), [&](const QQuickItem* object) {
            const QString text = object->property("text").toString();
            if (!text.contains(QStringLiteral("<img src="))) {
                return;
            }
            ++matchedLabels;
            const int format = object->property("textFormat").toInt();
            check(format == Qt::PlainText,
                  QStringLiteral("QQuickText (%1, \"%2\") has textFormat %3 instead of PlainText")
                      .arg(object->objectName(), text.left(40))
                      .arg(format));
        });
        check(matchedLabels > 0, QStringLiteral("no QML text displayed the markup probe"));
        check(state->hits == 0,
              QStringLiteral("probe server received %1 connection(s) from QML").arg(state->hits));

        // Open CommandPalette to verify highlighting still escapes and works with markup.
        if (auto* palette = window_->findChild<QObject*>(QStringLiteral("commandPalette"))) {
            QMetaObject::invokeMethod(palette, "show", Q_ARG(QString, QStringLiteral("Probe")));
            check(palette->property("rowCount").toInt() > 0,
                  QStringLiteral("CommandPalette found no matches for Probe"));
        }
        return false;
    });

    // Step 5: verify CommandPalette delegates rendered escaped StyledText and clean up.
    const auto waitStarted = std::make_shared<qint64>(-1);
    steps_.emplace_back([this, state, check, waitStarted] {
        if (auto* palette = window_->findChild<QObject*>(QStringLiteral("commandPalette"))) {
            const bool visible = palette->property("visible").toBool();
            bool sawEscapedMatch = false;
            if (auto* content = palette->property("contentItem").value<QQuickItem*>()) {
                polishShown(content);
                std::vector<QQuickItem*> stack{content};
                while (!stack.empty()) {
                    QQuickItem* item = stack.back();
                    stack.pop_back();
                    if (item == nullptr) {
                        continue;
                    }
                    if (item->inherits("QQuickText") &&
                        item->property("text").toString().contains(QStringLiteral("&lt;img"))) {
                        sawEscapedMatch = true;
                        check(item->property("textFormat").toInt() == 4,
                              QStringLiteral("CommandPalette match does not use StyledText"));
                    }
                    for (QQuickItem* child : item->childItems()) {
                        stack.push_back(child);
                    }
                }
            }
            if (!sawEscapedMatch && visible) {
                if (!settle(*waitStarted, 1500)) {
                    return false;
                }
            }
            if (!sawEscapedMatch) {
                check(false, QStringLiteral("CommandPalette did not show escaped match "
                                            "(visible=%1, opened=%2, leaving=%3, rowCount=%4)")
                                 .arg(visible)
                                 .arg(palette->property("opened").toBool())
                                 .arg(palette->property("leaving").toBool())
                                 .arg(palette->property("rowCount").toInt()));
            }
            QMetaObject::invokeMethod(palette, "close");
        }
        check(state->hits == 0,
              QStringLiteral("probe server received %1 connection(s) after CommandPalette")
                  .arg(state->hits));

        // Clean up opened dialogs/panels and close the temporary markup tab.
        for (const QString& name :
             {QStringLiteral("recoveryDialog"), QStringLiteral("updatesDialog"),
              QStringLiteral("mixPopup"), QStringLiteral("chordPopup")}) {
            if (auto* obj = window_->findChild<QObject*>(name)) {
                QMetaObject::invokeMethod(obj, "close");
            }
        }
        if (auto* toast = window_->findChild<QObject*>(QStringLiteral("toast"))) {
            toast->setProperty("shown", false);
        }
        setLowerPanel("open", false);
        window_->setProperty("showSongPane", false);
        if (songs_ != nullptr && songs_->count() > 1) {
            songs_->close(1);
        }
        state->server.close();
        return true;
    });
}

// Several songs open at once (ADR-0160), given as files on the command line:
// they load together, each in a tab; a measure copied in the first is pasted
// in the second, shown by "Next song"; the second, changed, closes after the
// unsaved changes are discarded, and the first shows again. Prints
// "songs: ..." at each stage.
void Startup::queueSongs() {
    const auto check = scenario(QStringLiteral("songs"));
    const auto shown = [this](const char* name) {
        const QQuickItem* item = findItem(window_->contentItem(), QString::fromLatin1(name));
        return item != nullptr ? item->property("document").value<QObject*>() : nullptr;
    };
    steps_.emplace_back([this, check] {
        // Every file was asked for at once: wait for the last to be laid out.
        bool ready = songs_ != nullptr && songs_->count() == options_.files.size();
        for (int i = 0; ready && i < songs_->count(); ++i) {
            const ScoreDocument* song = songs_->at(i);
            ready = song->status() == ScoreDocument::Status::Ready && !song->busy() &&
                    song->pageCount() > 0;
        }
        if (!ready) {
            again_ = true;
            return false;
        }
        const QQuickItem* tabs = findItem(window_->contentItem(), QStringLiteral("songTabs"));
        check(tabs != nullptr && tabs->isVisible(), "the tabs do not show with two songs open");
        check(songs_->current() == score_, "the first file named is not the one shown");
        std::printf("songs: %d open: %s | %s\n", songs_->count(),
                    qPrintable(songs_->at(0)->title()), qPrintable(songs_->at(1)->title()));
        // The caret's measure, the first, of the first song.
        score_->copy();
        QMetaObject::invokeMethod(window_, "nextSong");
        return false;
    });
    steps_.emplace_back([this, check, shown] {
        ScoreDocument* other = songs_->at(1);
        check(songs_->current() == other, "Next song did not show the second song");
        check(shown("scoreView") == other, "the score does not show the song shown");
        const auto* audio = window_->findChild<AudioController*>();
        check(audio != nullptr && audio->document() == other,
              "the transport does not play the song shown");
        check(other->canPaste(), "a measure copied in one song cannot be pasted in another");
        other->moveCaret(ScoreDocument::CaretMove::NextMeasure);
        other->paste(false);
        const core::Song& to = *other->song();
        const core::Song& from = *score_->song();
        check(to.track(0).staff(0).measure(1) == from.track(0).staff(0).measure(0) &&
                  other->modified(),
              "the measure pasted from the other song is not the one copied");
        std::printf("songs: pasted measure 1 of %s into measure 2 of %s\n",
                    qPrintable(score_->title()), qPrintable(other->title()));
        QMetaObject::invokeMethod(window_, "closeSong");
        return false;
    });
    steps_.emplace_back([this, check] {
        // Its unsaved changes are asked about first, and discarded here.
        auto* unsaved = window_->findChild<QObject*>(QStringLiteral("unsavedDialog"));
        check(unsaved != nullptr && unsaved->property("visible").toBool() && songs_->count() == 2,
              "closing a song with unsaved changes did not ask first");
        if (unsaved != nullptr) {
            QMetaObject::invokeMethod(unsaved, "discarded");
        }
        return false;
    });
    // The dialog closes first, and the song after it.
    steps_.emplace_back([this, check, waited = 0]() mutable {
        if (songs_->count() == 2 && ++waited < 100) {
            again_ = true;
            return false;
        }
        check(songs_->count() == 1 && songs_->current() == score_ && !songs_->unsaved(),
              "the song whose changes were discarded did not close");
        const QQuickItem* tabs = findItem(window_->contentItem(), QStringLiteral("songTabs"));
        check(tabs == nullptr || !tabs->isVisible(), "the tabs still show with one song open");
        std::printf("songs: closed the second, %d open\n", songs_->count());
        return false;
    });
    // Quitting with two songs to save asks about each in turn. The buttons are
    // the dialog's own: Qt closes it by itself after some of them.
    const auto answer = [this, check](const QString& button) {
        auto* unsaved = window_->findChild<QObject*>(QStringLiteral("unsavedDialog"));
        QQmlContext* context = unsaved != nullptr ? qmlContext(unsaved) : nullptr;
        check(context != nullptr, "there is no dialog asking to save");
        if (context != nullptr) {
            QQmlExpression pressed(
                context, unsaved,
                QStringLiteral("standardButton(Dialog.%1).clicked()").arg(button));
            pressed.evaluate();
            check(!pressed.hasError(),
                  "a button of the dialog asking to save could not be clicked");
        }
    };
    steps_.emplace_back([this] {
        songs_->newSong(QStringLiteral("electric-guitar"));
        return false;
    });
    steps_.emplace_back([this] {
        ScoreDocument* second = songs_->current();
        if (second->busy() || second->status() != ScoreDocument::Status::Ready) {
            again_ = true;
            return false;
        }
        second->setSongTitle(QStringLiteral("Second to save"));
        score_->setSongTitle(QStringLiteral("First to save"));
        window_->close();
        return false;
    });
    steps_.emplace_back([this, answer] {
        const auto* unsaved = window_->findChild<QObject*>(QStringLiteral("unsavedDialog"));
        if (unsaved == nullptr || !unsaved->property("opened").toBool()) {
            again_ = true;
            return false;
        }
        answer(QStringLiteral("Discard"));
        return false;
    });
    const auto askedAt = std::make_shared<qint64>(-1);
    steps_.emplace_back([this, check, answer, askedAt] {
        // Long enough for a dialog on its way out to have gone.
        if (!settle(*askedAt, 500)) {
            return false;
        }
        const auto* unsaved = window_->findChild<QObject*>(QStringLiteral("unsavedDialog"));
        const bool asked = unsaved != nullptr && unsaved->property("opened").toBool();
        // On a busy machine the other song and its question take longer to show.
        if (!asked && !settle(*askedAt, 5000)) {
            return false;
        }
        check(songs_->count() == 1 && songs_->current() == score_,
              "the first of two songs discarded did not close");
        check(asked, "discarding one of two songs did not ask about the other");
        answer(QStringLiteral("Cancel"));
        return false;
    });
    // The chat pane, opened and closed, leaves nothing that still reads it: a
    // warning would fail the check.
    steps_.emplace_back([this] {
        window_->findChild<PanelLayout*>()->show(QStringLiteral("chat"));
        return false;
    });
    steps_.emplace_back([this, check] {
        check(window_->findChild<QObject*>(QStringLiteral("chatPane")) != nullptr,
              "the chat pane did not open");
        window_->findChild<PanelLayout*>()->hide(QStringLiteral("chat"));
        return false;
    });
    steps_.emplace_back([this, check] {
        scratch_.emplace();
        const QString blocked = scratch_->filePath(QStringLiteral("blocked.ghost"));
        check(QDir().mkpath(blocked), "could not block the save destination");
        saved_.reset();
        score_->setSongTitle(QStringLiteral("Keep these edits"));
        score_->save(QUrl::fromLocalFile(blocked));
        QMetaObject::invokeMethod(window_, "closeSong");
        songs_->newSong(QStringLiteral("electric-guitar"));
        return false;
    });
    steps_.emplace_back([this, check] {
        if (!saved_ || songs_->current()->busy()) {
            again_ = true;
            return false;
        }
        check(!*saved_ && songs_->current() != score_, "the background save must fail");
        songs_->current()->setSongTitle(QStringLiteral("Other tab"));
        songs_->current()->save(
            QUrl::fromLocalFile(scratch_->filePath(QStringLiteral("other.ghost"))));
        return false;
    });
    steps_.emplace_back([this, check] {
        if (songs_->current()->saving()) {
            again_ = true;
            return false;
        }
        check(!songs_->current()->modified(), "the other tab did not save");
        if (songs_->count() != 2 || !score_ || songs_->indexOf(score_) != 0 ||
            !score_->modified() || score_->songTitle() != QStringLiteral("Keep these edits")) {
            failure_ =
                QStringLiteral("a successful save in another tab closed the tab whose save failed");
        }
        return false;
    });
}

// The window's state kept in `--window-state`'s file (ADR-0137). A run that
// finds nothing kept moves and resizes the window, closes the note effects
// palette, opens the song panel, zooms in by hand, lightens the page and
// shows the continuous view, then quits, which keeps them: "window state
// kept: ...". The next run finds the window as that one left it: "window
// state restored: ...".
void Startup::queueWindowState() {
    auto* state = window_->findChild<WindowState*>();
    auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    auto* palette = window_->findChild<QObject*>(QStringLiteral("effectsPanel"));
    if (state == nullptr || view == nullptr || palette == nullptr) {
        steps_.emplace_back([this] {
            failure_ = QStringLiteral("the window keeps no state");
            return false;
        });
        return;
    }
    QQmlEngine* engine = qmlEngine(window_);
    auto* themes = engine != nullptr
                       ? engine->singletonInstance<Themes*>(QStringLiteral("Ghostnote.App"),
                                                            QStringLiteral("Themes"))
                       : nullptr;
    const bool restored = state->restored();
    if (!restored) {
        steps_.emplace_back([this, view, palette, themes] {
            // A dark theme the system does not show: the window turns dark;
            // and a light page in the dark themes (ADR-0289).
            if (themes != nullptr) {
                themes->choose(QStringLiteral("high-contrast"));
                themes->setDarkThemePage(QStringLiteral("white"));
            }
            // Inside the offscreen platform's one screen, 800 by 600.
            window_->setGeometry(QRect(20, 40, 760, 480));
            palette->setProperty("opened", false);
            window_->setProperty("showSongPane", true);
            setLowerPanel("open", true);
            setLowerPanel("height", 260);
            if (auto* lanes = window_->findChild<LowerLanes*>(QStringLiteral("laneSet"))) {
                lanes->show(QStringLiteral("pan"), true);
            }
            score_->setContinuous(true);
            QMetaObject::invokeMethod(view, "zoomIn");
            return false;
        });
        // The place and size are kept once they have settled.
        steps_.emplace_back([this, state] {
            if (state->geometry() != window_->geometry()) {
                again_ = true;
            }
            return false;
        });
    }
    if (restored) {
        // A zoom chosen by hand is put back at once, not zoomed into as it was
        // when chosen: each frame of that would paint the pages again. (A fit
        // follows the view's width as it settles.)
        steps_.emplace_back([this, view] {
            const double shown = view->property("shownZoom").toDouble();
            const double zoom = view->property("zoom").toDouble();
            if (view->property("fit").toString().isEmpty() && std::abs(shown - zoom) > 1e-9) {
                failure_ = QStringLiteral("the zoom put back shows at %1 %, zooming to %2 %")
                               .arg(shown * 100.0)
                               .arg(zoom * 100.0);
            }
            return false;
        });
    }
    steps_.emplace_back([this, view, palette, themes, restored] {
        const QRect place = window_->geometry();
        const bool byHand = view->property("fit").toString().isEmpty();
        const auto* lanes = window_->findChild<LowerLanes*>(QStringLiteral("laneSet"));
        std::printf("window state %s: %dx%d at %d,%d, effects %s, song panel %s, zoom %s %% %s, "
                    "%s theme %s, %s page, %s view, lower panel %s at %d, lanes %s\n",
                    restored ? "restored" : "kept", place.width(), place.height(), place.x(),
                    place.y(), palette->property("opened").toBool() ? "open" : "closed",
                    window_->property("showSongPane").toBool() ? "open" : "closed",
                    qPrintable(QString::number(view->property("zoom").toDouble() * 100.0, 'f', 0)),
                    byHand ? "by hand" : qPrintable(view->property("fit").toString()),
                    themes != nullptr ? qPrintable(themes->appearance()) : "no",
                    themes != nullptr ? qPrintable(themes->current()) : "",
                    themes != nullptr ? qPrintable(themes->currentPage()) : "no",
                    score_->continuous() ? "continuous" : "page",
                    lowerPanel("open").toBool() ? "open" : "closed", lowerPanel("height").toInt(),
                    lanes != nullptr ? qPrintable(lanes->shownLanes().join(QLatin1Char(' ')))
                                     : "none");
        return false;
    });
}

// The measure popup open at the caret (`--measure`, ADR-0033) shows the
// caret's measure as the song changes under it: a measure inserted after the
// caret takes the popup with it, its measure repeat comes and goes, and the
// signatures, signs, repeats, section and tempo set on it show in the popup
// until they are undone. The edits themselves are the document's, checked in
// tests/app/test_score_editing.cpp (ADR-0181).
void Startup::queueMeasurePopup() {
    struct State {
        bool measuring = false; ///< whether the measure popup steps run
    };
    const auto state = std::make_shared<State>();
    const auto check = scenario(QStringLiteral("measure popup"));
    const auto popup = [this]() -> const QObject* {
        const auto* found = window_->findChild<QObject*>(QStringLiteral("measurePopup"));
        return found != nullptr && found->property("opened").toBool() ? found : nullptr;
    };
    // Whether the popup shows what the document says of the caret's measure.
    const auto showsCaret = [this](const QObject* open) {
        return open != nullptr && mapOf(open->property("marks")) == score_->caretNavigation() &&
               mapOf(open->property("repeats")) == score_->caretRepeats() &&
               mapOf(open->property("tempo")) == score_->caretTempo();
    };
    steps_.emplace_back([this, state, popup] {
        state->measuring = popup() != nullptr;
        if (!state->measuring) {
            return false;
        }
        score_->insertMeasure(true);
        editor_->setMeasureRepeat(1);
        return true;
    });
    steps_.emplace_back([this, state, popup, showsCaret, check] {
        if (!state->measuring) {
            return false;
        }
        check(popup() != nullptr && score_->caretMeasure() == 1 && editor_->caretRepeat() == 1,
              "it did not stay open on the measure inserted after the caret");
        editor_->setMeasureRepeat(0);
        const int measure = score_->caretMeasure();
        score_->setTimeSignatureFrom(measure, 3, 4);
        score_->setKeySignatureFrom(measure, 2, false);
        score_->setNavigation(measure, {{QStringLiteral("segno"), true}});
        score_->setRepeats(measure, {{QStringLiteral("start"), true},
                                     {QStringLiteral("times"), 3},
                                     {QStringLiteral("doubleBar"), true}});
        score_->setSection(measure, QStringLiteral("Chorus"));
        score_->setTempoFrom(measure, 90);
        score_->setTempoGradual(measure, true);
        score_->setTripletFeelFrom(measure, 1);
        check(showsCaret(popup()), "it does not show the measure's edits");
        return true;
    });
    steps_.emplace_back([this, state, popup, showsCaret, check] {
        if (!state->measuring) {
            return false;
        }
        const QObject* open = popup();
        check(showsCaret(open) &&
                  mapOf(open->property("marks")).value(QStringLiteral("segno")).toBool() &&
                  mapOf(open->property("repeats")).value(QStringLiteral("times")).toInt() == 3 &&
                  mapOf(open->property("tempo")).value(QStringLiteral("bpm")).toInt() == 90,
              "it does not show the segno, the repeat and the tempo set on its measure");
        for (int i = 0; i < 16 && score_->modified() && score_->canUndo(); ++i) {
            score_->undo();
        }
        return true;
    });
    steps_.emplace_back([this, state, popup, showsCaret, check] {
        if (!state->measuring) {
            return false;
        }
        check(!score_->modified() && showsCaret(popup()),
              "it does not show the caret's measure once the edits are undone");
        return false;
    });
}

// Text tablature opened (ADR-0256): the reading options dialog opens, and a
// beat of four columns chosen there reads the text again, undone for the
// steps after. What the options do to the song, and their undo step, are
// checked in
// tests/app/test_document_set.cpp and tests/io/test_text_tab.cpp (ADR-0181).
void Startup::queueReadingOptions() {
    const auto check = scenario(QStringLiteral("reading options"), Report::Now);
    const auto columns = [this] {
        return score_->readingOptions().value(QStringLiteral("beatColumns")).toInt();
    };
    steps_.emplace_back([this, check] {
        if (!score_->readable()) {
            return false;
        }
        auto* dialog = made(QStringLiteral("readingOptionsDialog"));
        check(dialog != nullptr, "there is no dialog");
        if (dialog == nullptr) {
            return false;
        }
        QMetaObject::invokeMethod(dialog, "open");
        check(dialog->property("visible").toBool(), "it did not open");
        QMetaObject::invokeMethod(dialog, "chooseBeatColumns", Q_ARG(int, 4));
        return true;
    });
    steps_.emplace_back([this, check, columns] {
        if (!score_->readable()) {
            return false;
        }
        if (score_->busy() || !score_->canUndo()) {
            again_ = true;
            return false;
        }
        check(columns() == 4, "the beat chosen did not take");
        score_->undo(); // the steps after read the song as it opened
        return true;
    });
    steps_.emplace_back([this] {
        if (!score_->readable()) {
            return false;
        }
        auto* dialog = window_->findChild<QObject*>(QStringLiteral("readingOptionsDialog"));
        if (dialog != nullptr) {
            QMetaObject::invokeMethod(dialog, "close");
        }
        return false;
    });
}

// The Track tab shows a track's tuning (ADR-0046) as it changes: a capo a fret
// higher shows in its fields, and goes on undo. The tunings themselves are the
// document's, checked in tests/app/test_score_editing.cpp (ADR-0181).
void Startup::queueTuningFields() {
    struct State {
        std::optional<int> capoBefore; ///< the capo the tuning fields showed first
    };
    const auto state = std::make_shared<State>();
    const auto check = scenario(QStringLiteral("tuning fields"));
    const auto fields = [this]() -> const QQuickItem* {
        QList<QQuickItem*> found;
        shownItems(window_->contentItem(), QLatin1StringView("tuningFields"), found);
        return found.isEmpty() ? nullptr : found.front();
    };
    const auto capo = [fields] {
        const QQuickItem* shown = fields();
        return shown != nullptr ? shown->property("capo").toInt() : -1;
    };
    steps_.emplace_back([this, state, fields, capo] {
        const QQuickItem* shown = fields();
        state->capoBefore.reset();
        if (shown == nullptr) {
            return false;
        }
        state->capoBefore = capo();
        const int track = shown->property("track").toInt();
        const QVariantMap tuning = score_->trackTuning(track);
        score_->setTrackTuning(track, tuning.value(QStringLiteral("notes")).toString(),
                               tuning.value(QStringLiteral("capo")).toInt() + 1, true);
        return true;
    });
    steps_.emplace_back([this, state, capo, check] {
        if (!state->capoBefore) {
            return false;
        }
        check(capo() == *state->capoBefore + 1, "they do not show the capo a fret higher");
        score_->undo();
        return true;
    });
    steps_.emplace_back([this, state, capo, check] {
        if (!state->capoBefore) {
            return false;
        }
        check(capo() == *state->capoBefore && !score_->modified(),
              "they do not show the capo back where it was");
        return false;
    });
}

// What the welcome pane does not show is made the first time it is needed,
// then kept (START-1, ADR-0247): none of it is there before the first song.
void Startup::queueMadeOnFirstUse() {
    steps_.emplace_back([this] {
        static constexpr std::array kMadeOnFirstUse{
            "songPane",           "pedalDialog",
            "recoveryDialog",     "layoutSettingsDialog",
            "keysDialog",         "keyboardGuide",
            "preferencesDialog",  "updatesDialog",
            "measurePopup",       "chordPopup",
            "textPopup",          "gripCard",
            "mixPopup",           "lyricSheet",
            "detailsDialog",      "measureIssuesDialog",
            "saveLoopDialog",     "layoutIssuesDialog",
            "unsavedDialog",      "aboutDialog",
            "clearLayoutDialog",  "readingOptionsDialog",
            "audioExportDialog",  "lowerPanel",
            "songTemplateDialog",
        };
        for (const char* name : kMadeOnFirstUse) {
            if (window_->findChild<QObject*>(QLatin1StringView(name)) != nullptr &&
                editProblem_.isEmpty()) {
                editProblem_ = QStringLiteral("the welcome pane made %1, which it does not show")
                                   .arg(QLatin1StringView(name));
            }
        }
        return false;
    });
}

// The lower panel's heights and widths (ADR-0488): its button folds it to its
// tabs and back to the height it had, a command gives it all the height and
// takes it back, and the width choice switches between score width (default)
// and full window width. A tab moved to another window is handled cleanly.
void Startup::queueLowerPanelEdges() {
    const auto check = scenario(QStringLiteral("lower panel edges"), Report::Now);
    const auto panel = [this] {
        return window_->findChild<QQuickItem*>(QStringLiteral("lowerPanel"));
    };
    const auto click = [this](const char* name) {
        if (auto* item = findItem(window_->contentItem(), QLatin1StringView(name))) {
            QMetaObject::invokeMethod(item, "clicked");
            return true;
        }
        return false;
    };
    auto openHeight = std::make_shared<double>(0.0);
    steps_.emplace_back([this, check] {
        const auto* state = window_->findChild<QObject*>(QStringLiteral("lowerPanelState"));
        check(state != nullptr && !state->property("open").toBool(), "it was open before");
        check(state != nullptr && !state->property("fullWidth").toBool(),
              "clean profile did not default to score width");
        const auto* scoreWidthItem =
            window_->findChild<QObject*>(QStringLiteral("lowerPanelScoreWidthMenuItem"));
        const auto* fullWidthItem =
            window_->findChild<QObject*>(QStringLiteral("lowerPanelFullWidthMenuItem"));
        check(scoreWidthItem != nullptr && scoreWidthItem->property("chosen").toBool(),
              "Score width is not explicitly selected on a clean profile");
        check(fullWidthItem != nullptr && !fullWidthItem->property("chosen").toBool(),
              "Full window width is selected on a clean profile");
        setLowerPanel("open", true);
        return true;
    });
    steps_.emplace_back([this, check, panel, openHeight, click] {
        auto* shown = panel();
        if (shown == nullptr || !shown->isVisible() || shown->height() <= 0.0) {
            again_ = true;
            return false;
        }
        // Score width leaves the side panels beside it.
        check(shown->width() < window_->contentItem()->width() - 1.0,
              "default score width spanned the whole window");
        *openHeight = shown->height();
        check(click("lowerFold"), "the panel has no button that folds it");
        return true;
    });
    steps_.emplace_back([this, check, panel, click] {
        const auto* shown = panel();
        const auto* tab = findItem(window_->contentItem(), QStringLiteral("lowerTabTracks"));
        if (shown == nullptr || tab == nullptr || shown->height() > tab->height() + 8.0) {
            again_ = true;
            return false;
        }
        check(tab->isVisible(), "folded, the panel does not show its tabs");
        // A click on another tab unfolds it there.
        check(click("lowerTabTracks"), "the panel has no Tracks tab");
        return true;
    });
    steps_.emplace_back([this, check, panel, openHeight] {
        const auto* shown = panel();
        if (shown == nullptr || std::abs(shown->height() - *openHeight) > 1.0) {
            again_ = true;
            return false;
        }
        const auto* state = window_->findChild<QObject*>(QStringLiteral("lowerPanelState"));
        check(state != nullptr && state->property("tab").toString() == QStringLiteral("tracks"),
              "a folded panel did not open on the tab clicked");
        QMetaObject::invokeMethod(
            window_->findChild<QObject*>(QStringLiteral("lowerPanelFullHeightMenuItem")),
            "triggered");
        return true;
    });
    steps_.emplace_back([this, check, panel, openHeight] {
        const auto* shown = panel();
        const auto* line = findItem(window_->contentItem(), QStringLiteral("scoreLine"));
        const auto* palette = window_->findChild<QQuickItem*>(QStringLiteral("effectsPanel"));
        // It takes the score's place, as high as the panel beside it.
        if (shown == nullptr || line == nullptr || palette == nullptr || !line->isVisible() ||
            std::abs(shown->mapToScene(QPointF()).y() - palette->mapToScene(QPointF()).y()) > 1.0) {
            againWhy_ = QStringLiteral("the panel at full height, with the score in a line");
            again_ = true;
            return false;
        }
        check(*openHeight < shown->height(), "the full height is not above the one it had");
        QMetaObject::invokeMethod(
            window_->findChild<QObject*>(QStringLiteral("lowerPanelFullHeightMenuItem")),
            "triggered");
        return true;
    });
    steps_.emplace_back([this, panel, openHeight] {
        const auto* shown = panel();
        if (shown == nullptr || std::abs(shown->height() - *openHeight) > 1.0) {
            again_ = true;
            return false;
        }
        setLowerPanel("height", 260);
        setLowerPanel("open", false);
        return true;
    });
    steps_.emplace_back([this] {
        setLowerPanel("open", true);
        return true;
    });
    steps_.emplace_back([this, check, panel] {
        auto* shown = panel();
        const auto* state = window_->findChild<QObject*>(QStringLiteral("lowerPanelState"));
        check(state != nullptr && state->property("tab").toString() == QStringLiteral("tracks"),
              "reopened, it did not keep its tab");
        if (shown == nullptr || std::abs(shown->height() - 260.0) > 1.0) {
            again_ = true;
            return false;
        }
        QMetaObject::invokeMethod(
            window_->findChild<QObject*>(QStringLiteral("lowerPanelFullWidthMenuItem")),
            "triggered");
        return true;
    });
    steps_.emplace_back([this, check, panel] {
        auto* shown = panel();
        auto* content = window_->contentItem();
        auto* dock = window_->findChild<QQuickItem*>(QStringLiteral("rightDock"));
        auto* palette = window_->findChild<QQuickItem*>(QStringLiteral("effectsPanel"));
        if (shown == nullptr || dock == nullptr || palette == nullptr) {
            check(false, "the panel, the dock or the palette is missing");
            return false;
        }
        if (std::abs(shown->width() - content->width()) > 1.0) {
            again_ = true;
            return false;
        }
        const double top = shown->mapToItem(content, QPointF(0, 0)).y();
        check(dock->mapToItem(content, QPointF(0, dock->height())).y() <= top + 1.0,
              "the right dock reaches under the full width panel");
        check(palette->mapToItem(content, QPointF(0, palette->height())).y() <= top + 1.0,
              "the palette reaches under the full width panel");
        const auto* state = window_->findChild<QObject*>(QStringLiteral("lowerPanelState"));
        check(state != nullptr && state->property("fullWidth").toBool(),
              "the choice is not kept in the window's state");
        auto* scoreWidthItem =
            window_->findChild<QObject*>(QStringLiteral("lowerPanelScoreWidthMenuItem"));
        auto* fullWidthItem =
            window_->findChild<QObject*>(QStringLiteral("lowerPanelFullWidthMenuItem"));
        check(fullWidthItem != nullptr && fullWidthItem->property("chosen").toBool(),
              "Full window width menu item not chosen");
        check(scoreWidthItem != nullptr && !scoreWidthItem->property("chosen").toBool(),
              "Score width menu item still chosen");
        if (scoreWidthItem != nullptr) {
            QMetaObject::invokeMethod(scoreWidthItem, "triggered");
        }
        return true;
    });
    steps_.emplace_back([this, check, panel] {
        auto* shown = panel();
        if (shown == nullptr || shown->width() >= window_->contentItem()->width() - 1.0) {
            again_ = true;
            return false;
        }
        // Detach the active tab ("tracks") to another window: bottom closes and falls back cleanly.
        auto* layout = window_->findChild<PanelLayout*>();
        check(layout != nullptr, "missing panel layout");
        if (layout != nullptr) {
            layout->detach(QStringLiteral("tracks"));
            check(!layout->bottom()->open(), "detaching tracks left bottom open");
            check(layout->bottom()->chosen() == QStringLiteral("piano-roll"),
                  "detaching tracks did not select remaining docked tab");
            layout->detach(QStringLiteral("piano-roll"));
            layout->detach(QStringLiteral("instrument"));
            layout->detach(QStringLiteral("rig"));
            layout->detach(QStringLiteral("effects"));
            check(!layout->bottom()->open(), "the edge shows with every tab in another window");
            layout->reset();
        }
        setLowerPanel("open", false);
        setLowerPanel("tab", QStringLiteral("piano-roll"));
        // Lower than it opens at first: the popups checked later grow over the score.
        setLowerPanel("height", kLowPanel);
        return true;
    });
    steps_.emplace_back([this] {
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            auto* quick = qobject_cast<QQuickWindow*>(top);
            if (quick != nullptr && quick->isVisible() &&
                !quick->property("panel").toString().isEmpty()) {
                again_ = true;
                return false;
            }
        }
        return false;
    });
}

// Panels that move (ADR-0421): the piano roll docked at the right shows there
// in a lower panel of its own; a rail answers where a dragged button would
// go; a rail button's menu opens; the song panel taken into a window of its own
// shows there, and its window closed sends it back to its edge, hidden; the
// piano roll in a window shows there; and every panel put back leaves no
// window. The layout is then as it was.
void Startup::queuePanelPlaces() {
    const auto check = scenario(QStringLiteral("panel places"), Report::Now);
    const auto panels = [this]() -> PanelLayout* {
        return window_ != nullptr ? window_->findChild<PanelLayout*>() : nullptr;
    };
    // The window of its own that shows `panel`, while it shows.
    const auto windowOf = [](const char* panel) -> QQuickWindow* {
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            auto* quick = qobject_cast<QQuickWindow*>(top);
            if (quick != nullptr && quick->isVisible() &&
                quick->property("panel").toString() == QLatin1StringView(panel)) {
                return quick;
            }
        }
        return nullptr;
    };
    auto before = std::make_shared<QString>();
    steps_.emplace_back([check, panels, before] {
        PanelLayout* layout = panels();
        check(layout != nullptr, "the window has no panel layout");
        if (layout == nullptr) {
            return false;
        }
        *before = layout->state();
        layout->moveTo(QStringLiteral("piano-roll"), QStringLiteral("right"));
        layout->show(QStringLiteral("piano-roll"));
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* dock = window_->findChild<QQuickItem*>(QStringLiteral("rightDock"));
        auto* panel = window_->findChild<QQuickItem*>(QStringLiteral("lowerPanelElsewhere"));
        if (dock == nullptr || panel == nullptr || !panel->isVisible() || dock->width() < 439.0) {
            againWhy_ = QStringLiteral("the piano roll at the right");
            again_ = true;
            return false;
        }
        check(panel->property("activeTab").toString() == QStringLiteral("piano-roll"),
              "the right dock does not show the piano roll");
        check(!panel->property("atBottom").toBool(),
              "the piano roll at the right acts as at the bottom");
        // A button dropped on the left rail docks at the left; on the score,
        // nowhere.
        auto* rail = window_->findChild<QQuickItem*>(QStringLiteral("leftPanelRail"));
        auto* score = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        check(rail != nullptr && score != nullptr, "no left rail or no score");
        if (rail != nullptr && score != nullptr) {
            QVariant onRail;
            QVariant onScore;
            QMetaObject::invokeMethod(
                rail, "dropAt", Q_RETURN_ARG(QVariant, onRail),
                Q_ARG(QString, QStringLiteral("tuner")),
                Q_ARG(QPointF, rail->mapToScene(QPointF(rail->width() / 2, rail->height() / 3))));
            QMetaObject::invokeMethod(
                rail, "dropAt", Q_RETURN_ARG(QVariant, onScore),
                Q_ARG(QString, QStringLiteral("tuner")),
                Q_ARG(QPointF,
                      score->mapToScene(QPointF(score->width() / 2, score->height() / 2))));
            check(onRail.toMap().value(QStringLiteral("place")).toString() ==
                      QStringLiteral("left"),
                  "a button dropped on the left rail does not go to the left");
            check(onScore.isNull() || !onScore.toMap().contains(QStringLiteral("place")),
                  "a button dropped on the score goes to a rail");
        }
        // A rail button's menu.
        auto* button = findItem(window_->contentItem(), QStringLiteral("tunerRailButton"));
        check(button != nullptr, "the tuner has no rail button");
        if (button != nullptr) {
            QMetaObject::invokeMethod(window_, "openPanelMenu",
                                      Q_ARG(QString, QStringLiteral("tuner")),
                                      Q_ARG(QQuickItem*, button), Q_ARG(QString, QString()));
        }
        return true;
    });
    steps_.emplace_back([this, check, panels] {
        auto* menu = window_->findChild<QObject*>(QStringLiteral("panelMenu"));
        check(menu != nullptr && menu->property("visible").toBool(),
              "the rail button's menu did not open");
        // Open once its fade in has run.
        if (menu != nullptr && !menu->property("opened").toBool()) {
            againWhy_ = QStringLiteral("the rail button's menu");
            again_ = true;
            return false;
        }
        if (menu != nullptr) {
            QMetaObject::invokeMethod(menu, "close");
        }
        // The song panel, not the tuner: shown, the tuner would open the
        // input, which this run does not need.
        panels()->detach(QStringLiteral("song"));
        return true;
    });
    steps_.emplace_back([this, check, windowOf] {
        QQuickWindow* own = windowOf("song");
        auto* song = window_->findChild<QQuickItem*>(QStringLiteral("songPane"));
        if (own == nullptr || song == nullptr || song->window() != own || !song->isVisible()) {
            againWhy_ = QStringLiteral("the song panel's window (%1, %2, %3)")
                            .arg(own != nullptr)
                            .arg(song != nullptr && song->window() == own)
                            .arg(song != nullptr && song->isVisible());
            again_ = true;
            return false;
        }
        check(own->transientParent() == window_,
              "the song panel's window does not belong to the main one");
        own->close();
        return true;
    });
    steps_.emplace_back([this, check, panels, windowOf] {
        auto* song = window_->findChild<QQuickItem*>(QStringLiteral("songPane"));
        if (windowOf("song") != nullptr || song == nullptr || song->window() != window_) {
            againWhy_ = QStringLiteral("the song panel back in the main window");
            again_ = true;
            return false;
        }
        const PanelEntry* entry = panels()->song();
        check(!entry->detached() && !entry->open(),
              "its window closed, the song panel is not back hidden");
        check(entry->place() == QStringLiteral("right"), "the song panel went back elsewhere");
        panels()->detach(QStringLiteral("piano-roll"));
        return true;
    });
    steps_.emplace_back([this, check, windowOf] {
        QQuickWindow* own = windowOf("piano-roll");
        auto* lower = own != nullptr
                          ? findItem(own->contentItem(), QStringLiteral("lowerPanelElsewhere"))
                          : nullptr;
        if (lower == nullptr || !lower->isVisible() || lower->height() <= 0.0) {
            againWhy_ = QStringLiteral("the piano roll's window (%1, %2, %3)")
                            .arg(own != nullptr)
                            .arg(lower != nullptr && lower->isVisible())
                            .arg(lower != nullptr ? lower->height() : -1.0);
            again_ = true;
            return false;
        }
        check(lower->property("activeTab").toString() == QStringLiteral("piano-roll"),
              "the piano roll's window does not show it");
        check(!lower->property("docked").toBool(), "the piano roll in a window offers a window");
        return false;
    });
    steps_.emplace_back([panels] {
        panels()->reset();
        return true;
    });
    steps_.emplace_back([this, check, panels, windowOf, before] {
        if (windowOf("piano-roll") != nullptr) {
            againWhy_ = QStringLiteral("the piano roll's window closing");
            again_ = true;
            return false;
        }
        PanelLayout* layout = panels();
        check(layout->pianoRoll()->place() == QStringLiteral("bottom"),
              "put back, the piano roll is not at the bottom");
        check(layout->detachedPanels().isEmpty(), "put back, a panel is still in a window");
        layout->setState(*before);
        return true;
    });
}

// The lower panel (ADR-0265): opened as View > Piano roll opens it, it takes
// its room from the score, marks the measures in its grid and paints its
// ruler, zooms and scrolls on its own and shows, resizes and hides a lane. In a
// short window it gives way to the score, still open, and comes back as the
// window grows. Its Effects tab shows the caret's track's chain, an effect
// added there as a card that its undo takes away (ADR-0413). Closed, it gives
// the score its room back.
void Startup::queueLowerPanel() {
    const auto check = scenario(QStringLiteral("lower panel"), Report::Now);
    struct Before {
        double scoreHeight = 0.0;
        double contentHeight = 0.0;
        int rulerPaints = 0;
        int mixPaints = 0;
        int notesPaints = 0;
        int dynamicsPaints = 0;
        int windowHeight = 0;
        int minimumHeight = 0;
        qint64 wheelAt = -1;    // when the wheel turned a control of a card
        QString lastStep;       // what undo named before that
        int extraEffects = 0;   // effects added to make the chain too long
        bool fullWidth = false; // of the panel, before the effects' steps
    };
    auto before = std::make_shared<Before>();
    const auto scoreView = [this] {
        return window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    };
    steps_.emplace_back([this, before, scoreView] {
        if (auto* view = scoreView()) {
            before->scoreHeight = view->height();
        }
        before->rulerPaints = RollGuideView::paints();
        before->mixPaints = MixLaneView::paints();
        before->notesPaints = NotesLaneView::paints();
        before->dynamicsPaints = DynamicsLaneView::paints();
        before->windowHeight = window_->height();
        before->contentHeight = window_->contentItem() != nullptr
                                    ? window_->contentItem()->height()
                                    : static_cast<double>(window_->height());
        before->minimumHeight = window_->minimumHeight();
        setLowerPanel("open", true);
        return true;
    });
    steps_.emplace_back([this, check, before, scoreView] {
        auto* panel = window_->findChild<QQuickItem*>(QStringLiteral("lowerPanel"));
        auto* view = scoreView();
        check(panel != nullptr && panel->isVisible() && panel->height() > 0, "it did not open");
        if (panel == nullptr || view == nullptr) {
            return false;
        }
        check(view->height() <= before->scoreHeight - panel->height() + 1.0,
              "the score kept the room it takes");
        auto* grid = window_->findChild<QQuickItem*>(QStringLiteral("lowerGrid"));
        check(grid != nullptr && grid->property("lineCount").toInt() > 0,
              "its grid marks no measure");
        auto* axis = panel->findChild<TimeAxis*>(QStringLiteral("lowerAxis"));
        check(axis != nullptr && axis->duration() > 0.0, "its time axis has no song");
        if (axis != nullptr) {
            const double pixels = axis->pixelsPerSecond();
            axis->zoomIn();
            check(axis->pixelsPerSecond() > pixels, "Zoom in did not zoom in");
            axis->showWholeSong();
            check(axis->start() == 0.0, "the whole song does not show from its start");
        }
        auto* lanes = window_->findChild<LowerLanes*>(QStringLiteral("laneSet"));
        check(lanes != nullptr, "it has no lanes");
        if (lanes != nullptr) {
            lanes->show(QStringLiteral("volume"), true);
            lanes->resize(QStringLiteral("volume"), 100);
            lanes->show(QStringLiteral("recording"), true);
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* panel = window_->findChild<QQuickItem*>(QStringLiteral("lowerPanel"));
        auto* audio = window_->findChild<AudioController*>();
        auto* options = findItem(panel, QStringLiteral("recordingOptionsButton"));
        auto* controller =
            panel == nullptr ? nullptr : panel->property("recordingController").value<QObject*>();
        const auto* transportController =
            audio == nullptr ? nullptr : audio->property("recordingController").value<QObject*>();
        check(controller != nullptr && controller == transportController,
              "the recording lane and transport do not share the controller");
        check(options != nullptr, "the recording options are missing");
        if (options != nullptr) {
            (void)QMetaObject::invokeMethod(options, "clicked");
        }
        return false;
    });
    steps_.emplace_back([this, check] {
        auto* panel = window_->findChild<QQuickItem*>(QStringLiteral("lowerPanel"));
        auto* popup = panel == nullptr
                          ? nullptr
                          : panel->findChild<QObject*>(QStringLiteral("recordingPopover"));
        check(popup != nullptr, "the recording options did not open");
        if (popup != nullptr) {
            if (!popup->property("opened").toBool()) {
                againWhy_ = QStringLiteral("the recording options' popup is not open");
                again_ = true;
                return false;
            }
            auto* contents = popup->property("contentItem").value<QQuickItem*>();
            auto* attach = findItem(contents, QStringLiteral("recordingAttachButton"));
            check(attach != nullptr && attach->isEnabled(),
                  "the recording attach button is disabled");
            (void)QMetaObject::invokeMethod(popup, "close");
        }
        if (auto* lanes = window_->findChild<LowerLanes*>(QStringLiteral("laneSet"))) {
            lanes->show(QStringLiteral("recording"), false);
        }
        return false;
    });
    steps_.emplace_back([this, check, before] {
        // The ruler and mix lane (QQuickPaintedItem) paint on the next frame,
        // which on real GPU backends (Direct3D 11, Metal, OpenGL) may land after
        // the ScoreDocument layout wait returns.
        if (RollGuideView::paints() <= before->rulerPaints ||
            MixLaneView::paints() <= before->mixPaints ||
            NotesLaneView::paints() <= before->notesPaints ||
            DynamicsLaneView::paints() <= before->dynamicsPaints) {
            againWhy_ = QStringLiteral("painted since the panel opened: ruler %1, mix lane %2, "
                                       "notes lane %3, dynamics lane %4")
                            .arg(RollGuideView::paints() - before->rulerPaints)
                            .arg(MixLaneView::paints() - before->mixPaints)
                            .arg(NotesLaneView::paints() - before->notesPaints)
                            .arg(DynamicsLaneView::paints() - before->dynamicsPaints);
            again_ = true;
            return false;
        }
        auto* notesLane = findItem(window_->contentItem(), QStringLiteral("notesLane"));
        check(notesLane != nullptr && notesLane->isVisible() &&
                  NotesLaneView::paints() > before->notesPaints,
              "its notes lane was not painted");
        auto* dynamicsLane = findItem(window_->contentItem(), QStringLiteral("dynamicsLane"));
        check(dynamicsLane != nullptr && dynamicsLane->isVisible() &&
                  DynamicsLaneView::paints() > before->dynamicsPaints,
              "its dynamics lane was not painted");
        auto* pitchHeader = findItem(window_->contentItem(), QStringLiteral("pitchHeader"));
        check(pitchHeader != nullptr && pitchHeader->isVisible() && PitchHeaderView::paints() > 0,
              "its pitch header was not painted");
        auto* lane = findItem(window_->contentItem(), QStringLiteral("lane_volume"));
        // As tall as asked for, or folded where the notes need the room.
        if ((lane == nullptr || !lane->isVisible() || lane->height() < 10.0) &&
            failure_.isEmpty()) {
            failure_ = QStringLiteral("lower panel: the volume lane shows %1, %2 pixels tall")
                           .arg(lane == nullptr     ? QStringLiteral("nowhere")
                                : lane->isVisible() ? QStringLiteral("shown")
                                                    : QStringLiteral("hidden"))
                           .arg(lane == nullptr ? 0.0 : lane->height());
        }
        auto* mixLane = findItem(window_->contentItem(), QStringLiteral("mixLane_volume"));
        check(mixLane != nullptr && mixLane->isVisible() &&
                  MixLaneView::paints() > before->mixPaints,
              "its volume lane was not painted");
        bool hasLaneVolumeCommand = false;
        const QQmlListReference items(window_, "commandItems");
        for (qsizetype at = 0; at < items.count(); ++at) {
            if (items.at(at)->property("command").toString() ==
                QStringLiteral("panel.laneVolume")) {
                hasLaneVolumeCommand = true;
                break;
            }
        }
        check(hasLaneVolumeCommand, "its panel.laneVolume command is missing");
        check(RollGuideView::paints() > before->rulerPaints, "its ruler was not painted");
        if (auto* lanes = window_->findChild<LowerLanes*>(QStringLiteral("laneSet"))) {
            lanes->show(QStringLiteral("volume"), false);
        }
        // Main.qml sets minimumHeight: 480; real windowing platforms enforce it,
        // so relax it briefly to verify the short-window rule.
        window_->setMinimumHeight(360);
        window_->setHeight(360);
        return true;
    });
    steps_.emplace_back([this, check, before] {
        if (window_->contentItem() == nullptr || window_->contentItem()->height() > 360.5) {
            again_ = true;
            return false;
        }
        check(lowerPanel("open").toBool() && !lowerPanel("shown").toBool(),
              "it does not give way to the score in a short window");
        window_->setMinimumHeight(before->minimumHeight);
        window_->setHeight(before->windowHeight);
        return true;
    });
    steps_.emplace_back([this, check, before] {
        if (window_->contentItem() == nullptr ||
            window_->contentItem()->height() < before->contentHeight - 0.5 ||
            !lowerPanel("shown").toBool()) {
            again_ = true;
            return false;
        }
        check(lowerPanel("shown").toBool(), "it did not come back as the window grew");
        setLowerPanel("tab", QStringLiteral("tracks"));
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* pane = findItem(window_->contentItem(), QStringLiteral("tracksPane"));
        auto* volume = findItem(window_->contentItem(), QStringLiteral("trackVolume"));
        auto* pan = findItem(window_->contentItem(), QStringLiteral("trackPan"));
        check(pane && volume && pan, "missing track mixer");
        auto* mixer = window_->findChild<QObject*>(QStringLiteral("mixerDialog"));
        check(mixer != nullptr, "missing mixer settings");
        if (mixer) {
            QMetaObject::invokeMethod(mixer, "open");
            auto* meter = findItem(volume, QStringLiteral("trackMeterFaderPeak"));
            auto* master =
                findItem(findItem(window_->contentItem(), QStringLiteral("tracksMaster")),
                         QStringLiteral("trackMeterFaderPeak"));
            for (int d = 0; d < 3; ++d) {
                for (int m = 0; m < 2; ++m) {
                    for (bool stereo : {false, true}) {
                        QMetaObject::invokeMethod(mixer, "selectStyles", Q_ARG(int, d),
                                                  Q_ARG(int, m), Q_ARG(bool, stereo));
                        check(pan && meter && master && pan->property("design").toInt() == d &&
                                  meter->property("dots").toBool() == (m == 1) &&
                                  meter->property("stereo").toBool() == stereo &&
                                  master->property("stereo").toBool() &&
                                  !master->property("dots").toBool(),
                              "mixer appearance did not keep channels and design independent");
                    }
                }
            }
            QMetaObject::invokeMethod(mixer, "resetStyles");
            QMetaObject::invokeMethod(mixer, "close");
        }
        return true;
    });
    steps_.emplace_back([this] {
        if (auto* mixer = window_->findChild<QObject*>(QStringLiteral("mixerDialog"));
            mixer != nullptr && mixer->property("visible").toBool()) {
            again_ = true;
            return false;
        }
        return false;
    });
    steps_.emplace_back([this, check] {
        auto* pane = findItem(window_->contentItem(), QStringLiteral("tracksPane"));
        auto* volume = findItem(window_->contentItem(), QStringLiteral("trackVolume"));
        auto* pan = findItem(window_->contentItem(), QStringLiteral("trackPan"));
        if (pane && pane->property("timeline").toBool()) {
            auto* overview = findItem(pane, QStringLiteral("tracksOverview"));
            check(overview && overview->width() > 0, "missing track timeline");
            if (volume) {
                auto* splitter = findItem(pane, QStringLiteral("trackSplitter"));
                check(splitter != nullptr, "missing track splitter");
                if (splitter != nullptr) {
                    for (int key : {Qt::Key_Home, Qt::Key_End}) {
                        QKeyEvent resize(QEvent::KeyPress, key, Qt::NoModifier);
                        QCoreApplication::sendEvent(splitter, &resize);
                        const auto* limit = key == Qt::Key_Home ? "minimum" : "maximum";
                        check(pane->property("side").toInt() == pane->property(limit).toInt() &&
                                  volume->isVisible() && pan &&
                                  (pan->isVisible() || key == Qt::Key_Home),
                              "resizing lost track controls or missed a width limit");
                    }
                    const int width = pane->property("side").toInt();
                    QMetaObject::invokeMethod(pane, "resizeSide", Q_ARG(double, 0.0));
                    check(!volume->isVisible() && pane->property("side").toInt() < width,
                          "track controls did not fold");
                    QMetaObject::invokeMethod(pane, "resizeSide",
                                              Q_ARG(double, static_cast<double>(width)));
                    check(volume->isVisible() && pane->property("side").toInt() == width,
                          "track controls did not unfold");
                }
            }
        }
        if (volume != nullptr) {
            volume->forceActiveFocus(Qt::TabFocusReason);
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QCoreApplication::sendEvent(volume, &enter);
        }
        return true;
    });
    steps_.emplace_back([this, check, before] {
        auto* field = findItem(window_->contentItem(), QStringLiteral("trackVolumePercent"));
        check(field != nullptr && field->isVisible(), "the track volume field did not open");
        if (field && score_->song() && score_->song()->trackCount() > 0) {
            const double initial = score_->song()->track(0).mix().volume;
            field->setProperty("text", QStringLiteral("37"));
            QMetaObject::invokeMethod(field, "accepted");
            const double changed = score_->song()->track(0).mix().volume;
            check(changed == 0.37, "typed track volume did not reach the mix");
            if (changed != initial) {
                score_->undo();
                check(score_->song()->track(0).mix().volume == initial,
                      "typed track volume did not undo");
            }
        }
        // Two independent side racks, with the score following an explicit track selection.
        score_->addTrack(QStringLiteral("electric-guitar"));
        // Across the window, so that the console and its inspector fit in the
        // smallest one: a screen of 1024 x 768 gives no larger.
        before->fullWidth = lowerPanel("fullWidth").toBool();
        setLowerPanel("fullWidth", true);
        setLowerPanel("tab", QStringLiteral("effects"));
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* console = findItem(window_->contentItem(), QStringLiteral("effectsConsole"));
        if (!console || !findItem(console, QStringLiteral("consoleChannel1"))) {
            again_ = true;
            return false;
        }
        // Below its lowest height with effects beside a channel there are none.
        if (!console->property("sidesVisible").toBool()) {
            againWhy_ = QStringLiteral("a console %1 x %2 in a panel of %3 has no room for a "
                                       "channel's effects beside it")
                            .arg(console->width())
                            .arg(console->height())
                            .arg(lowerPanel("height").toInt());
            again_ = true;
            return false;
        }
        const auto key = [this, check, console](Qt::Key code) {
            console->forceActiveFocus();
            check(console->hasActiveFocus(), "the console did not take the keyboard");
            QKeyEvent event(QEvent::KeyPress, code, Qt::NoModifier);
            QCoreApplication::sendEvent(window_, &event);
        };
        const auto open = [console](int n) {
            auto* strip = findItem(console, QStringLiteral("consoleChannel%1").arg(n));
            return strip && strip->property("sideOpen").toBool();
        };
        const auto choose = [console](int n) {
            auto* button = findItem(console, QStringLiteral("consoleSelect%1").arg(n));
            return button && QMetaObject::invokeMethod(button, "click");
        };
        const auto measure = score_->caretMeasure();
        check(!open(0) && !open(1) && !console->property("inspecting").toBool(),
              "the console did not start folded");
        check(choose(0) && score_->caretTrack() == 0, "the first channel did not show its part");
        key(Qt::Key_R);
        check(open(0) && !open(1), "R did not open only the first channel");
        if (auto* pan = findItem(console, QStringLiteral("consolePan0"))) {
            const double initial = score_->song()->track(0).mix().pan;
            pan->forceActiveFocus();
            QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QCoreApplication::sendEvent(window_, &right);
            QKeyEvent release(QEvent::KeyRelease, Qt::Key_Right, Qt::NoModifier);
            QCoreApplication::sendEvent(window_, &release);
            const double changed = score_->song()->track(0).mix().pan;
            check(changed > initial && score_->caretTrack() == 0,
                  "an arrow in the pan field did not adjust only the pan");
            if (changed != initial) {
                score_->undo();
                check(score_->song()->track(0).mix().pan == initial, "pan did not undo");
            }
        }
        check(choose(1) && score_->caretTrack() == 1 && score_->caretMeasure() == measure,
              "changing channel did not keep the measure in the new part");
        key(Qt::Key_R);
        check(open(0) && open(1), "opening the second rack closed the first");
        key(Qt::Key_R);
        check(open(0) && !open(1), "R folded an unrelated channel");
        key(Qt::Key_Left);
        check(score_->caretTrack() == 0, "Left did not select the previous part");
        key(Qt::Key_Escape);
        check(!open(0), "Escape left the selected rack open");
        score_->undo(); // the extra track
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* console = findItem(window_->contentItem(), QStringLiteral("effectsConsole"));
        auto* channel = findItem(window_->contentItem(), QStringLiteral("consoleChannel0"));
        if (!console || !channel) {
            again_ = true;
            return false;
        }
        check(channel->isVisible(), "the mixer did not show its first track");
        auto* send = findItem(channel, QStringLiteral("consoleSend0_reverb"));
        check(send && send->property("tint") == channel->property("hue"),
              "the folded channel did not show its own send colour");
        if (send) {
            const double initial = score_->song()->track(0).sends().reverb;
            send->forceActiveFocus();
            const auto key = initial < 0.5 ? Qt::Key_Right : Qt::Key_Left;
            QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
            QCoreApplication::sendEvent(window_, &press);
            QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
            QCoreApplication::sendEvent(window_, &release);
            const double changed = score_->song()->track(0).sends().reverb;
            check(changed != initial, "an arrow did not adjust the send");
            if (changed != initial) {
                score_->undo();
                check(score_->song()->track(0).sends().reverb == initial, "send did not undo");
            }
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(chain != nullptr && chain->ready() && chain->count() == 0,
              "its Effects tab has no chain, or not an empty one");
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("compressor")), "its Effects tab added no effect");
            auto* side = findItem(console, QStringLiteral("consoleDrawer0"));
            if (side) {
                QMetaObject::invokeMethod(side, "click");
                auto* controls = findItem(console, QStringLiteral("consoleSideControls0"));
                check(controls && controls->isVisible() && controls->height() > 0,
                      "the side rack did not show compressor parameters");
                auto* threshold = findItem(console, QStringLiteral("consoleParameter0_0"));
                check(threshold && threshold->property("tint") == channel->property("hue"),
                      "the threshold's knob is missing or has the wrong channel colour");
                if (threshold && chain->count() == 1) {
                    const auto value = [this] {
                        return score_->song()->track(0).effects().front().values.front();
                    };
                    const double initial = value();
                    if (auto* knob = findItem(threshold, QStringLiteral("effectKnob"))) {
                        knob->forceActiveFocus();
                    }
                    QKeyEvent press(QEvent::KeyPress, Qt::Key_End, Qt::NoModifier);
                    QCoreApplication::sendEvent(window_, &press);
                    QKeyEvent release(QEvent::KeyRelease, Qt::Key_End, Qt::NoModifier);
                    QCoreApplication::sendEvent(window_, &release);
                    check(value() != initial, "the side rack did not edit the effect");
                    if (value() != initial) {
                        score_->undo();
                        check(value() == initial, "side rack edit did not undo");
                    }
                }
                QMetaObject::invokeMethod(side, "click");
            }
            check(side && findItem(console, QStringLiteral("consolePan0")),
                  "the console has no rack switch or pan field");
        }
        check(findItem(console, QStringLiteral("consoleVolume0")) != nullptr,
              "the console is missing its track fader");
        // The height at which the inspector has room.
        setLowerPanel("height", WindowState::kLowerPanelHeight);
        return false;
    });
    steps_.emplace_back([this, check] {
        auto* console = findItem(window_->contentItem(), QStringLiteral("effectsConsole"));
        auto* inspector = findItem(findItem(window_->contentItem(), QStringLiteral("effectsTools")),
                                   QStringLiteral("consoleInspectorToggle"));
        // Its button comes with the width, its room with the height
        // (kInspectorHeight in console_layout.cpp).
        if (console == nullptr || inspector == nullptr || !inspector->isVisible() ||
            console->height() < 226) {
            again_ = true;
            return false;
        }
        QMetaObject::invokeMethod(inspector, "click");
        const auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        const auto* close = findItem(console, QStringLiteral("closeConsoleInspector"));
        check(close != nullptr && close->isVisible() && chain != nullptr && chain->open() == 0,
              "the inspector did not open the selected compressor");
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* console = findItem(window_->contentItem(), QStringLiteral("effectsConsole"));
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        if (console == nullptr) {
            return true;
        }
        if (auto* close = findItem(console, QStringLiteral("closeConsoleInspector"))) {
            QMetaObject::invokeMethod(close, "click");
        }
        check(!console->property("inspecting").toBool(), "the inspector did not fold away");
        console->setProperty("automating", true);
        check(findItem(console, QStringLiteral("consoleAutomationLane")) != nullptr,
              "the channel has no automation lane");
        console->setProperty("automating", false);
        if (chain) {
            chain->setOpenId(0);
        }
        // The racks can enlarge a compact dock. Restore a low one for the
        // chain and the later drag checks, whose geometry depends on it.
        setLowerPanel("height", kLowPanel);
        console->setProperty("mode", 1);
        return true;
    });
    steps_.emplace_back([this, check, before] {
        auto* strip = findItem(window_->contentItem(), QStringLiteral("effectCards"));
        auto* card = findItem(window_->contentItem(), QStringLiteral("effectCard"));
        if (strip == nullptr || card == nullptr) {
            again_ = true;
            return false;
        }
        check(strip->isVisible() && card->isVisible() &&
                  card->property("kind").toString() == QStringLiteral("compressor"),
              "its Effects tab shows no card for the effect added");
        check(findItem(window_->contentItem(), QStringLiteral("effectAdd")) != nullptr,
              "its Effects tab has no card to add an effect");
        check(card->property("chosen").toBool() &&
                  findItem(card, QStringLiteral("effectBar0")) != nullptr,
              "its effect is not the one chosen, or has no control in sight");
        // Its controls that do not fit are a click away.
        const auto* rest = findItem(card, QStringLiteral("effectOpen"));
        check(rest != nullptr && rest->isVisible(),
              "its effect's card has no door to its full view");
        // The compressor's gain reduction on its card and the mixer's levels
        // beside the chain: asked of the window's hub while they show, read
        // only while the song plays (ADR-0413).
        const auto* reduction = findItem(window_->contentItem(), QStringLiteral("effectReduction"));
        if (reduction == nullptr) {
            again_ = true;
            return false;
        }
        // An icon button makes its tooltip when the pointer first rests on it,
        // not before (IconButton).
        if (auto* power =
                findItem(window_->contentItem(), QStringLiteral("lowerPanelMenuButton"))) {
            const auto move = [this](QPointF at) {
                QMouseEvent event(QEvent::MouseMove, at, at, window_->mapToGlobal(at), Qt::NoButton,
                                  Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(window_, &event);
            };
            check(power->property("tipper").value<QObject*>() == nullptr,
                  "an icon button made its tooltip before the pointer came to it");
            move(power->mapToScene(QPointF(power->width() / 2, power->height() / 2)));
            check(power->property("hovered").toBool() &&
                      power->property("tipper").value<QObject*>() != nullptr,
                  "an icon button made no tooltip for the pointer resting on it");
            move(QPointF(1, 1));
        }
        const auto* meterHub =
            window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        check(reduction->isVisible(), "its Effects tab shows no gain reduction on its compressor");
        // The mixer beside the chain shows every channel's level.
        check(meterHub != nullptr && meterHub->transport() != nullptr && meterHub->asked() >= 2 &&
                  meterHub->askers(ghostnote::audio::MeterPoint::ofTrack(0)) >= 1 &&
                  !meterHub->running() && meterHub->meters() == 0,
              "its meters did not ask for their points, or read while the song is paused");
        // Its first control: turned from the keyboard it is one "Change
        // effect", and undone.
        auto* bar = findItem(card, QStringLiteral("effectBar0"));
        if (bar == nullptr) {
            return true;
        }
        const QString lastTurn = score_->undoName();
        bar->forceActiveFocus(Qt::TabFocusReason);
        for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent left(type, Qt::Key_Left, Qt::NoModifier);
            QCoreApplication::sendEvent(bar, &left);
        }
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastTurn,
              "a control of its card turned changes nothing");
        score_->undo();
        check(score_->undoName() == lastTurn, "a control turned was not one undo step");
        // The wheel over it turns it too: it takes the wheel before the
        // strip, which would scroll instead.
        const QPointF at = bar->mapToScene(QPointF(bar->width() / 4, bar->height() / 2));
        QWheelEvent wheel(at, window_->mapToGlobal(at), QPoint(), QPoint(0, -120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window_, &wheel);
        before->wheelAt = clock_.elapsed();
        before->lastStep = lastTurn;
        return true;
    });
    // The wheel's turn is kept after its pause: one "Change effect". Then a
    // chain too long for the strip, which the wheel over a gap between its
    // cards scrolls.
    steps_.emplace_back([this, check, before] {
        if (before->wheelAt >= 0) {
            const bool kept = score_->undoName() == ScoreDocument::tr("Change effect") &&
                              score_->undoName() != before->lastStep;
            if (!kept && clock_.elapsed() - before->wheelAt < 2000) {
                again_ = true;
                return false;
            }
            check(kept, "a control the wheel turned was not kept after its pause");
            if (kept) {
                score_->undo();
            }
            before->wheelAt = -1;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        const auto* cards = findItem(window_->contentItem(), QStringLiteral("effectCards"));
        if (chain == nullptr || cards == nullptr) {
            check(false, "its Effects tab lost its strip");
            return true;
        }
        while (!chain->full() && chain->add(QStringLiteral("compressor"))) {
            ++before->extraEffects;
        }
        chain->setCurrent(0);
        chain->setOpenId(chain->currentId());
        return true;
    });
    steps_.emplace_back([this, check, before] {
        auto* cards = findItem(window_->contentItem(), QStringLiteral("effectCards"));
        auto* card = findItem(window_->contentItem(), QStringLiteral("effectCard"));
        if (cards == nullptr || card == nullptr ||
            cards->property("contentWidth").toDouble() <= cards->width()) {
            again_ = true;
            return false;
        }
        cards->setProperty("contentX", 0.0);
        const QPointF at = card->mapToScene(QPointF(card->width() / 2, 14.0));
        QWheelEvent wheel(at, window_->mapToGlobal(at), QPoint(), QPoint(0, -120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window_, &wheel);
        check(cards->property("contentX").toDouble() > 0.5,
              "the wheel over a card of a long chain, off its controls, did not scroll it");
        cards->setProperty("contentX", 0.0);
        for (; before->extraEffects > 0; --before->extraEffects) {
            score_->undo();
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(chain != nullptr && chain->count() == 1,
              "the effects added for a long chain were not undone");
        // Its full view opened, as its card does (ADR-0484).
        check(openSheet(window_->contentItem()), "its effect opened no full view");
        return true;
    });
    // In a window 800 px wide the Effects tab's own tools stay clear of the
    // window's own buttons in the tool row; the window goes back to its size.
    auto narrow = std::make_shared<QSize>();
    steps_.emplace_back([this, narrow] {
        *narrow = window_->size();
        setLowerPanel("fullWidth", false); // beside the other panels
        window_->resize(800, window_->height());
        return false;
    });
    steps_.emplace_back([this, check, narrow] {
        // The new size comes as an event.
        if (qRound(window_->contentItem()->width()) != 800) {
            again_ = true;
            return false;
        }
        auto* row = findItem(window_->contentItem(), QStringLiteral("lowerHead"));
        if (row != nullptr) {
            polishShown(row->parentItem() != nullptr ? row->parentItem() : row);
        }
        const auto* tools = findItem(window_->contentItem(), QStringLiteral("lowerTools"));
        const auto* own = findItem(window_->contentItem(), QStringLiteral("lowerPanelButtons"));
        if (row != nullptr && tools != nullptr && own != nullptr && own->isVisible()) {
            const QRectF drawn =
                tools->mapRectToItem(row, QRectF(0, 0, tools->width(), tools->height()));
            check(row->contains(drawn.topLeft()) && row->contains(drawn.bottomRight()) &&
                      !drawn.intersects(
                          own->mapRectToItem(row, QRectF(0, 0, own->width(), own->height()))),
                  "in a window 800 px wide the tab's own tools reach the window's buttons");
            const auto* chains = findItem(window_->contentItem(), QStringLiteral("lowerTrack"));
            check(chains == nullptr || !chains->isVisible() ||
                      chains->mapToScene(QPointF(chains->width(), 0)).x() <=
                          tools->mapToScene(QPointF(0, 0)).x(),
                  "in a window 800 px wide the channel's name reaches the tab's own tools");
        } else {
            check(false, "its Effects tab has no tools or no window buttons");
        }
        setLowerPanel("fullWidth", true);
        window_->resize(*narrow);
        return false;
    });
    steps_.emplace_back([this, check] {
        auto* view = findItem(window_->contentItem(), QStringLiteral("effectView"));
        auto* knob = view != nullptr ? findItem(view, QStringLiteral("effectKnob")) : nullptr;
        if (view == nullptr || knob == nullptr || !knob->isVisible()) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(findItem(window_->contentItem(), QStringLiteral("effectViewHeader")) != nullptr,
              "its full view has no header");
        // Its macros are the view's first section; pointing at one lights
        // what it moves (ADR-0417).
        check(findItem(window_->contentItem(), QStringLiteral("effectViewMacros")) != nullptr &&
                  findItem(window_->contentItem(), QStringLiteral("effectMacro")) != nullptr,
              "its full view shows no macros");
        if (chain != nullptr) {
            chain->lightMacro(chain->openId(), 0);
            check(!chain->lit().isEmpty(), "a macro pointed at lit nothing in its full view");
            chain->lightMacro(chain->openId(), -1);
            check(chain->lit().isEmpty(), "a macro left did not put its lights out");
        }
        // A knob turned to its end from the keyboard: one "Change effect".
        const QString lastStep = score_->undoName();
        knob->forceActiveFocus(Qt::TabFocusReason);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_End, Qt::NoModifier);
        QCoreApplication::sendEvent(knob, &press);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "a knob of its full view turned changes nothing");
        check(chain != nullptr && !chain->openAtDefaults(),
              "a knob of its full view turned left its effect at its defaults");
        score_->undo();
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the effect added was not undone, or its view stayed open");
        // An equaliser's own view next (ADR-0424).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("eq")), "its Effects tab added no equaliser");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* display = findInSheet(window_->contentItem(), QStringLiteral("eqDisplay"));
        auto* eq = window_->findChild<ghostnote::app::EqEditor*>(QStringLiteral("eqEditor"));
        if (display == nullptr || eq == nullptr || !display->isVisible() ||
            display->width() <= 0.0 || display->height() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(eq->active() && eq->count() == 0, "the equaliser's view shows no equaliser");
        // Its spectra before and after it ask while they show.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            const auto inside = ghostnote::app::meterPointOf(
                QStringLiteral("track:%1:before:%2").arg(chain->track()).arg(chain->openId()));
            check(inside && hub->spectrumAskers(*inside) >= 1,
                  "the equaliser's view asks for no spectrum before it");
        }
        // A band added by a press on its curve: one "Add band", a node.
        const int band = eq->press(0.5, 0.3);
        eq->release(band);
        check(band >= 0 && score_->undoName() == ScoreDocument::tr("Add band"),
              "a press on the equaliser's curve added no band");
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* node = findInSheet(window_->contentItem(), QStringLiteral("eqNode"));
        if (node == nullptr) {
            again_ = true;
            return false;
        }
        // Its node reached by Tab, and taken out with Delete.
        check(node->activeFocusOnTab(), "an equaliser's node is not reached by Tab");
        node->forceActiveFocus(Qt::TabFocusReason);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
        QCoreApplication::sendEvent(node, &press);
        check(score_->undoName() == ScoreDocument::tr("Remove band"),
              "Delete on an equaliser's node did not take its band out");
        const auto* curve = findInSheet(window_->contentItem(), QStringLiteral("eqPlot"));
        check(curve != nullptr && curve->hasFocus(),
              "the keyboard did not stay on the equaliser's curve with its band gone");
        score_->undo();
        score_->undo();
        score_->undo();
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the equaliser added was not undone, or its view stayed open");
        // A compressor's own view next (ADR-0442).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("compressor")), "its Effects tab added no compressor");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* transfer = findInSheet(window_->contentItem(), QStringLiteral("compressorTransfer"));
        auto* handle = findInSheet(window_->contentItem(), QStringLiteral("compressorThreshold"));
        auto* comp = window_->findChild<ghostnote::app::CompressorEditor*>(
            QStringLiteral("compressorEditor"));
        if (transfer == nullptr || handle == nullptr || comp == nullptr || !transfer->isVisible() ||
            transfer->width() <= 0.0 || transfer->height() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(comp->active(), "the compressor's view shows no compressor");
        // Its levels before and after it ask while it shows.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            for (const char* side : {"before", "after"}) {
                const auto inside = ghostnote::app::meterPointOf(QStringLiteral("track:%1:%2:%3")
                                                                     .arg(chain->track())
                                                                     .arg(QString::fromLatin1(side))
                                                                     .arg(chain->openId()));
                check(inside && hub->askers(*inside) >= 1,
                      "the compressor's view asks for no level inside its chain");
            }
        }
        // Its threshold handle reached by Tab; dragged, one "Change effect".
        check(handle->activeFocusOnTab(), "a compressor's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        comp->grab(ghostnote::app::CompressorEditor::Threshold);
        comp->move(ghostnote::app::CompressorEditor::Threshold, 0.5, 0.5);
        comp->release(ghostnote::app::CompressorEditor::Threshold);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the compressor's threshold dragged changed nothing");
        score_->undo();
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the compressor added was not undone, or its view stayed open");
        // A saturation's own view next (ADR-0444).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("saturation")), "its Effects tab added no saturation");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* transfer = findInSheet(window_->contentItem(), QStringLiteral("saturationTransfer"));
        auto* handle = findInSheet(window_->contentItem(), QStringLiteral("saturationDrive"));
        auto* harmonics =
            findInSheet(window_->contentItem(), QStringLiteral("saturationHarmonics"));
        auto* sat = window_->findChild<ghostnote::app::SaturationEditor*>(
            QStringLiteral("saturationEditor"));
        if (transfer == nullptr || handle == nullptr || harmonics == nullptr || sat == nullptr ||
            !transfer->isVisible() || transfer->width() <= 0.0 || transfer->height() <= 0.0 ||
            harmonics->width() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(sat->active(), "the saturation's view shows no saturation");
        // Its level before it asks while it shows.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            const auto inside = ghostnote::app::meterPointOf(
                QStringLiteral("track:%1:before:%2").arg(chain->track()).arg(chain->openId()));
            check(inside && hub->askers(*inside) >= 1,
                  "the saturation's view asks for no level inside its chain");
        }
        // Its drive handle reached by Tab; dragged, one "Change effect", and
        // Escape gives it back.
        check(handle->activeFocusOnTab(), "a saturation's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        sat->grab();
        sat->move(-0.2);
        sat->cancel();
        check(score_->undoName() == lastStep, "a saturation's drive given up changed the song");
        sat->grab();
        sat->move(-0.2);
        sat->release();
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the saturation's drive dragged changed nothing");
        score_->undo();
        // Its sound split in three next: the splits on the spectrum (ADR-0465).
        if (chain != nullptr) {
            chain->setValue(0, QStringLiteral("bands"), 2.0);
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* plot = findInSheet(window_->contentItem(), QStringLiteral("saturationSplitsDisplay"));
        auto* low = findInSheet(window_->contentItem(), QStringLiteral("saturationLowSplit"));
        auto* high = findInSheet(window_->contentItem(), QStringLiteral("saturationHighSplit"));
        auto* splits = window_->findChild<ghostnote::app::SaturationSplitEditor*>(
            QStringLiteral("saturationSplitEditor"));
        if (plot == nullptr || low == nullptr || high == nullptr || splits == nullptr ||
            !plot->isVisible() || plot->width() <= 0.0 || plot->height() <= 0.0 ||
            !low->isVisible() || !high->isVisible()) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(splits->active() && splits->bands() == 3,
              "the saturation's view shows no split sound");
        // The sound before and after it ask for their spectrum while it shows.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            for (const char* side : {"before", "after"}) {
                const auto inside = ghostnote::app::meterPointOf(QStringLiteral("track:%1:%2:%3")
                                                                     .arg(chain->track())
                                                                     .arg(QString::fromLatin1(side))
                                                                     .arg(chain->openId()));
                check(inside && hub->askers(*inside) >= 1,
                      "the saturation's splits ask for no spectrum inside its chain");
            }
        }
        check(low->activeFocusOnTab() && high->activeFocusOnTab(),
              "a saturation's split is not reached by Tab");
        const QString lastStep = score_->undoName();
        using Split = ghostnote::app::SaturationSplitEditor;
        splits->grab(Split::LowSplit);
        splits->move(Split::LowSplit, 0.3, 0.0);
        splits->cancel(Split::LowSplit);
        check(score_->undoName() == lastStep, "a saturation's split given up changed the song");
        const double highWas = splits->highSplit();
        splits->grab(Split::HighSplit);
        splits->move(Split::HighSplit, 0.8, 0.0);
        splits->release(Split::HighSplit);
        check(splits->highSplit() != highWas && splits->held() == -1,
              "the saturation's split dragged changed nothing");
        score_->undo();
        check(splits->typeValue(Split::LowSplit, QStringLiteral("250")) &&
                  splits->lowSplit() > 249.0 && splits->lowSplit() < 251.0,
              "a saturation's split typed changed nothing");
        score_->undo();
        score_->undo(); // the bands
        score_->undo(); // the saturation added
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the saturation added was not undone, or its view stayed open");
        // A reverb's own view next (ADR-0446).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("reverb")), "its Effects tab added no reverb");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* decay = findInSheet(window_->contentItem(), QStringLiteral("reverbDecay"));
        auto* tail = findInSheet(window_->contentItem(), QStringLiteral("reverbTail"));
        auto* handle = findInSheet(window_->contentItem(), QStringLiteral("reverbHandle0"));
        auto* rev =
            window_->findChild<ghostnote::app::ReverbEditor*>(QStringLiteral("reverbEditor"));
        if (decay == nullptr || tail == nullptr || handle == nullptr || rev == nullptr ||
            !decay->isVisible() || decay->width() <= 0.0 || decay->height() <= 0.0 ||
            tail->width() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(rev->active(), "the reverb's view shows no reverb");
        check(countItems(decay, QStringLiteral("reverbHandle0")) == 1 &&
                  findItem(decay, QStringLiteral("reverbHandle4")) != nullptr,
              "the reverb's view has not its five handles");
        // A reverb's view asks the meters for nothing: it has no live level.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        check(hub == nullptr || !hub->running(), "the reverb's view reads the meters");
        // Its handles reached by Tab; the decay dragged, one "Change effect",
        // and Escape gives it back.
        check(handle->activeFocusOnTab(), "a reverb's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        rev->grab(ghostnote::app::ReverbEditor::Decay);
        rev->move(-0.2);
        rev->cancel();
        check(score_->undoName() == lastStep, "a reverb's decay given up changed the song");
        rev->grab(ghostnote::app::ReverbEditor::Decay);
        rev->move(-0.2);
        rev->release();
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the reverb's decay dragged changed nothing");
        score_->undo();
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the reverb added was not undone, or its view stayed open");
        // A delay's own view next (ADR-0446).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("delay")), "its Effects tab added no delay");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* repeats = findInSheet(window_->contentItem(), QStringLiteral("delayRepeats"));
        auto* handle = findInSheet(window_->contentItem(), QStringLiteral("delayHandle0"));
        auto* second = findInSheet(window_->contentItem(), QStringLiteral("delayHandle1"));
        auto* del = window_->findChild<ghostnote::app::DelayEditor*>(QStringLiteral("delayEditor"));
        if (repeats == nullptr || handle == nullptr || second == nullptr || del == nullptr ||
            !repeats->isVisible() || repeats->width() <= 0.0 || repeats->height() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(del->active() && del->repeatCount() > 0, "the delay's view shows no repeats");
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        check(hub == nullptr || !hub->running(), "the delay's view reads the meters");
        // Its handles reached by Tab; the time dragged, one "Change effect",
        // and Escape gives it back; the feedback likewise.
        check(handle->activeFocusOnTab() && second->activeFocusOnTab(),
              "a delay's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        del->grab(ghostnote::app::DelayEditor::Time);
        del->move(0.1);
        del->cancel();
        check(score_->undoName() == lastStep, "a delay's time given up changed the song");
        del->grab(ghostnote::app::DelayEditor::Time);
        del->move(0.1);
        del->release();
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the delay's time dragged changed nothing");
        score_->undo();
        del->grab(ghostnote::app::DelayEditor::Feedback);
        del->move(0.1);
        del->release();
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the delay's feedback dragged changed nothing");
        score_->undo();
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the delay added was not undone, or its view stayed open");
        // A limiter's own view next (ADR-0449).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("limiter")), "its Effects tab added no limiter");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* history = findInSheet(window_->contentItem(), QStringLiteral("limiterHistory"));
        auto* handle = findInSheet(window_->contentItem(), QStringLiteral("limiterCeiling"));
        auto* readouts = findInSheet(window_->contentItem(), QStringLiteral("limiterReadouts"));
        auto* lim =
            window_->findChild<ghostnote::app::LimiterEditor*>(QStringLiteral("limiterEditor"));
        if (history == nullptr || handle == nullptr || readouts == nullptr || lim == nullptr ||
            !history->isVisible() || history->width() <= 0.0 || history->height() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(lim->active(), "the limiter's view shows no limiter");
        // Its levels before and after it ask while it shows.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            for (const char* side : {"before", "after"}) {
                const auto inside = ghostnote::app::meterPointOf(QStringLiteral("track:%1:%2:%3")
                                                                     .arg(chain->track())
                                                                     .arg(QString::fromLatin1(side))
                                                                     .arg(chain->openId()));
                check(inside && hub->askers(*inside) >= 1,
                      "the limiter's view asks for no level inside its chain");
            }
        }
        // Its ceiling handle reached by Tab; Escape gives a drag back; let go,
        // one "Change effect".
        check(handle->activeFocusOnTab(), "a limiter's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        lim->grab(ghostnote::app::LimiterEditor::Ceiling);
        lim->move(ghostnote::app::LimiterEditor::Ceiling, 0.0, 0.6);
        lim->cancel(ghostnote::app::LimiterEditor::Ceiling);
        check(score_->undoName() == lastStep, "a limiter's ceiling given up changed the song");
        lim->grab(ghostnote::app::LimiterEditor::Ceiling);
        lim->move(ghostnote::app::LimiterEditor::Ceiling, 0.0, 0.6);
        lim->release(ghostnote::app::LimiterEditor::Ceiling);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the limiter's ceiling dragged changed nothing");
        score_->undo();
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the limiter added was not undone, or its view stayed open");
        // A transient shaper's own view next (ADR-0449).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("transient-shaper")),
                  "its Effects tab added no transient shaper");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* history = findInSheet(window_->contentItem(), QStringLiteral("transientHistory"));
        auto* response = findInSheet(window_->contentItem(), QStringLiteral("transientResponse"));
        auto* attack = findInSheet(window_->contentItem(), QStringLiteral("transientAttack"));
        auto* sustain = findInSheet(window_->contentItem(), QStringLiteral("transientSustain"));
        auto* shaper =
            window_->findChild<ghostnote::app::TransientEditor*>(QStringLiteral("transientEditor"));
        if (history == nullptr || response == nullptr || attack == nullptr || sustain == nullptr ||
            shaper == nullptr || !response->isVisible() || response->width() <= 0.0 ||
            response->height() <= 0.0 || history->width() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(shaper->active(), "the transient shaper's view shows no shaper");
        // The point before it asks while it shows (for the followers).
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            const auto inside = ghostnote::app::meterPointOf(
                QStringLiteral("track:%1:before:%2").arg(chain->track()).arg(chain->openId()));
            check(inside && hub->askers(*inside) >= 1,
                  "the transient shaper's view asks for no level inside its chain");
        }
        check(attack->activeFocusOnTab() && sustain->activeFocusOnTab(),
              "a transient shaper's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        shaper->grab(ghostnote::app::TransientEditor::Attack);
        shaper->move(ghostnote::app::TransientEditor::Attack, 0.0, 0.2);
        shaper->cancel(ghostnote::app::TransientEditor::Attack);
        check(score_->undoName() == lastStep,
              "a transient shaper's attack given up changed the song");
        shaper->grab(ghostnote::app::TransientEditor::Attack);
        shaper->move(ghostnote::app::TransientEditor::Attack, 0.0, 0.2);
        shaper->release(ghostnote::app::TransientEditor::Attack);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the transient shaper's attack dragged changed nothing");
        score_->undo();
        shaper->grab(ghostnote::app::TransientEditor::Sustain);
        shaper->move(ghostnote::app::TransientEditor::Sustain, 0.0, 0.8);
        shaper->release(ghostnote::app::TransientEditor::Sustain);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the transient shaper's sustain dragged changed nothing");
        score_->undo();
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the transient shaper added was not undone, or its view stayed open");
        // A utility's own view next (ADR-0449).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("utility")), "its Effects tab added no utility");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* image = findInSheet(window_->contentItem(), QStringLiteral("utilityImage"));
        auto* width = findInSheet(window_->contentItem(), QStringLiteral("utilityWidth"));
        auto* lows = findInSheet(window_->contentItem(), QStringLiteral("utilityLowsHandle"));
        auto* util =
            window_->findChild<ghostnote::app::UtilityEditor*>(QStringLiteral("utilityEditor"));
        if (image == nullptr || width == nullptr || lows == nullptr || util == nullptr ||
            !image->isVisible() || image->width() <= 0.0 || image->height() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(util->active(), "the utility's view shows no utility");
        // Its sound before and after it asks while it shows.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            for (const char* side : {"before", "after"}) {
                const auto inside = ghostnote::app::meterPointOf(QStringLiteral("track:%1:%2:%3")
                                                                     .arg(chain->track())
                                                                     .arg(QString::fromLatin1(side))
                                                                     .arg(chain->openId()));
                check(inside && hub->askers(*inside) >= 1,
                      "the utility's view asks for no level inside its chain");
            }
        }
        check(width->activeFocusOnTab() && lows->activeFocusOnTab(),
              "a utility's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        util->grab(ghostnote::app::UtilityEditor::Width);
        util->move(ghostnote::app::UtilityEditor::Width, 0.9, 0.0);
        util->cancel(ghostnote::app::UtilityEditor::Width);
        check(score_->undoName() == lastStep, "a utility's width given up changed the song");
        util->grab(ghostnote::app::UtilityEditor::Width);
        util->move(ghostnote::app::UtilityEditor::Width, 0.9, 0.0);
        util->release(ghostnote::app::UtilityEditor::Width);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the utility's width dragged changed nothing");
        score_->undo();
        util->grab(ghostnote::app::UtilityEditor::Lows);
        util->move(ghostnote::app::UtilityEditor::Lows, 0.5, 0.0);
        util->release(ghostnote::app::UtilityEditor::Lows);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the utility's lows dragged changed nothing");
        score_->undo();
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the utility added was not undone, or its view stayed open");
        // A multiband's own view next (ADR-0450).
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("multiband")), "its Effects tab added no multiband");
            chain->setOpenId(chain->currentId());
            check(openSheet(window_->contentItem()), "its effect opened no full view");
        }
        return true;
    });
    steps_.emplace_back([this, check, before] {
        auto* display = findInSheet(window_->contentItem(), QStringLiteral("multibandDisplay"));
        auto* low = findInSheet(window_->contentItem(), QStringLiteral("multibandLowCrossover"));
        auto* high = findInSheet(window_->contentItem(), QStringLiteral("multibandHighCrossover"));
        auto* gain = findInSheet(window_->contentItem(), QStringLiteral("multibandGain"));
        auto* knob = findInSheet(window_->contentItem(), QStringLiteral("multibandKnob"));
        auto* band =
            window_->findChild<ghostnote::app::MultibandEditor*>(QStringLiteral("multibandEditor"));
        if (display == nullptr || low == nullptr || high == nullptr || gain == nullptr ||
            knob == nullptr || band == nullptr || !display->isVisible() ||
            display->width() <= 0.0 || display->height() <= 0.0) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        check(band->active() && band->bands() == 3, "the multiband's view shows no multiband");
        // Its sound before and after it, and its reduction, ask while it shows.
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (chain != nullptr && hub != nullptr) {
            for (const char* side : {"before", "after"}) {
                const auto inside = ghostnote::app::meterPointOf(QStringLiteral("track:%1:%2:%3")
                                                                     .arg(chain->track())
                                                                     .arg(QString::fromLatin1(side))
                                                                     .arg(chain->openId()));
                check(inside && hub->askers(*inside) >= 1,
                      "the multiband's view asks for no spectrum inside its chain");
            }
            check(hub->askers(ghostnote::audio::MeterPoint::ofTrack(
                      static_cast<std::size_t>(chain->track()))) >= 1,
                  "the multiband's view asks for no gain reduction");
        }
        check(low->activeFocusOnTab() && high->activeFocusOnTab() && gain->activeFocusOnTab(),
              "a multiband's handle is not reached by Tab");
        const QString lastStep = score_->undoName();
        using Band = ghostnote::app::MultibandEditor;
        band->grab(Band::LowCrossover);
        band->move(Band::LowCrossover, 0.3, 0.0);
        band->cancel(Band::LowCrossover);
        check(score_->undoName() == lastStep, "a multiband's crossover given up changed the song");
        band->grab(Band::LowCrossover);
        band->move(Band::LowCrossover, 0.3, 0.0);
        band->release(Band::LowCrossover);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the multiband's crossover dragged changed nothing");
        score_->undo();
        band->grab(Band::MidGain);
        band->move(Band::MidGain, 0.0, 0.3);
        band->release(Band::MidGain);
        check(score_->undoName() == ScoreDocument::tr("Change effect") &&
                  score_->undoName() != lastStep,
              "the multiband's gain dragged changed nothing");
        score_->undo();
        // A band picked shows its own knobs.
        band->setSelected(2);
        check(band->selected() == 2, "a multiband's band was not picked");
        score_->undo();
        check(chain != nullptr && chain->count() == 0 && chain->open() == -1,
              "the multiband added was not undone, or its view stayed open");
        setLowerPanel("fullWidth", before->fullWidth);
        setLowerPanel("tab", QStringLiteral("piano-roll"));
        setLowerPanel("open", false);
        // The track's card in the song panel (ADR-0413, PR 11) next: an
        // equaliser, a compressor and a send give it its three doors.
        if (chain != nullptr) {
            check(chain->add(QStringLiteral("eq")) && chain->add(QStringLiteral("compressor")),
                  "its Effects tab added no equaliser and compressor for the card");
        }
        window_->findChild<PanelLayout*>()->show(QStringLiteral("track"));
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* curve = findItem(window_->contentItem(), QStringLiteral("trackCardCurve"));
        auto* reduction = findItem(window_->contentItem(), QStringLiteral("trackCardReduction"));
        auto* reader =
            window_->findChild<ghostnote::app::TrackCard*>(QStringLiteral("trackCardReader"));
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (curve == nullptr || reduction == nullptr || reader == nullptr || chain == nullptr ||
            hub == nullptr || !curve->isVisible() || !reduction->isVisible()) {
            again_ = true;
            return false;
        }
        check(curve->activeFocusOnTab() && reduction->activeFocusOnTab(),
              "a door of the track's card is not reached by Tab");
        const auto point = ghostnote::app::meterPointOf(reader->reductionPoint());
        check(point && hub->askers(*point) >= 1, "the track's card asks for no gain reduction");
        // No send yet: its doors are not there; one given, they are.
        check(findItem(window_->contentItem(), QStringLiteral("trackCardReverbSend")) == nullptr ||
                  !findItem(window_->contentItem(), QStringLiteral("trackCardReverbSend"))
                       ->isVisible(),
              "the track's card shows a send the track has none of");
        ghostnote::app::ChannelMix send;
        send.setDocument(score_);
        send.setChannel(reader->track());
        send.commit(QStringLiteral("reverb"), 0.4);
        // Each door opens its effect in the Effects tab.
        const int equaliser = reader->equaliserId();
        const int dynamics = reader->dynamicsId();
        QMetaObject::invokeMethod(curve, "click");
        check(chain->openId() == equaliser && equaliser != 0,
              "the card's curve opened no equaliser");
        QMetaObject::invokeMethod(reduction, "click");
        check(chain->openId() == dynamics && dynamics != 0,
              "the card's meter opened no dynamics effect");
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* sendDoor = findItem(window_->contentItem(), QStringLiteral("trackCardReverbSend"));
        if (sendDoor == nullptr || !sendDoor->isVisible()) {
            again_ = true;
            return false;
        }
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        QMetaObject::invokeMethod(sendDoor, "click");
        check(chain != nullptr && chain->chain() == QStringLiteral("reverb") && chain->open() < 0,
              "the card's send opened no reverb chain");
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* fader = findItem(window_->contentItem(), QStringLiteral("consoleInput0"));
        if (fader == nullptr || !fader->isVisible()) {
            again_ = true;
            return false;
        }
        check(fader->activeFocusOnTab(), "the send's fader is not reached by Tab");
        // The fader sets the send: one step, and the card follows.
        QMetaObject::invokeMethod(fader, "kept", Q_ARG(double, 0.7));
        check(score_->undoName() == ScoreDocument::tr("Change sends") &&
                  std::abs(score_->song()->track(0).sends().reverb - 0.7) < 1e-9,
              "the send's fader changed no send");
        // Everything given back: the send, the compressor and the equaliser.
        auto* chain = window_->findChild<EffectChainEditor*>(QStringLiteral("effectChain"));
        if (chain != nullptr) {
            chain->setChain(QStringLiteral("track"));
        }
        for (int step = 0; step < 4; ++step) {
            score_->undo();
        }
        check(chain != nullptr && chain->count() == 0,
              "the effects added for the card were not undone");
        window_->findChild<PanelLayout*>()->hide(QStringLiteral("track"));
        setLowerPanel("tab", QStringLiteral("piano-roll"));
        setLowerPanel("open", false);
        return true;
    });
    // The Rig tab (ADR-0441): a track with no rig says what to do, a built-in
    // rig shows as cards, a block opens to its view, and undo takes it back.
    steps_.emplace_back([this, check] {
        setLowerPanel("open", true);
        setLowerPanel("tab", QStringLiteral("rig"));
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* empty = findItem(window_->contentItem(), QStringLiteral("rigEmpty"));
        if (rig == nullptr || empty == nullptr || !empty->isVisible()) {
            again_ = true;
            return false;
        }
        check(rig->ready() && !rig->hasRig(), "its Rig tab has a rig on a track with none");
        check(rig->loadBuiltin(QStringLiteral("crunch")) && rig->hasRig(),
              "its Rig tab chose no built-in rig");
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* strip = findItem(window_->contentItem(), QStringLiteral("rigCards"));
        auto* card = findItem(window_->contentItem(), QStringLiteral("rigQuickFace"));
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        if (strip == nullptr || card == nullptr || rig == nullptr || !card->isVisible()) {
            again_ = true;
            return false;
        }
        check(strip->isVisible() && rig->count() > 0, "its Rig tab shows no card for the rig");
        check(findItem(window_->contentItem(), QStringLiteral("rigAdd")) != nullptr,
              "its Rig tab has no card to add a block");
        check(findItem(window_->contentItem(), QStringLiteral("rigEffectsDoor")) != nullptr,
              "its Rig tab has no door to the effects");
        // The status bar reports the song as a whole.
        check(rig->costs() != nullptr && rig->costs()->wanted(),
              "its Rig tab does not ask for the rig's costs while it is shown");
        const auto* load = findItem(window_->contentItem(), QStringLiteral("rigLoadNote"));
        check(load != nullptr && load->isVisible() && !load->property("text").toString().isEmpty(),
              "its status bar says nothing of the song's rig");
        rig->setCurrent(0);
        rig->setOpenId(rig->currentId());
        auto* button = findItem(window_->contentItem(), QStringLiteral("rigMacrosButton"));
        check(button != nullptr && button->isVisible() &&
                  QMetaObject::invokeMethod(button, "clicked"),
              "its rig cannot open the input and macros");
        return true;
    });
    // Its macros and snapshots (ADR-0441, section 5): the macros as knobs, the
    // trim a knob, the row of snapshots; one picked is heard in place of the
    // song's and says so, and "Back" gives it up.
    steps_.emplace_back([this, check] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* row = findItem(window_->contentItem(), QStringLiteral("rigSnapshots"));
        auto* macro = findItem(window_->contentItem(), QStringLiteral("rigMacro"));
        auto* trim = findItem(window_->contentItem(), QStringLiteral("rigTrim"));
        auto* store = findItem(window_->contentItem(), QStringLiteral("snapshotStore"));
        if (rig == nullptr || row == nullptr || macro == nullptr || trim == nullptr ||
            store == nullptr || !row->isVisible() || !macro->isVisible() || !trim->isVisible()) {
            again_ = true;
            return false;
        }
        check(rig->macros().size() == 4 && rig->snapshots().size() == 2,
              "its Rig tab does not hold the rig's macros and snapshots");
        check(macro->activeFocusOnTab() && trim->activeFocusOnTab() && store->isEnabled(),
              "its macros, trim or store button cannot be reached");
        pressKey(Qt::Key_Escape);
        rig->pickSnapshot(1);
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* notice = findItem(window_->contentItem(), QStringLiteral("snapshotNotice"));
        if (rig == nullptr || notice == nullptr || !notice->isVisible()) {
            again_ = true;
            return false;
        }
        check(rig->snapshot() == 1 && !rig->heardInstead().isEmpty(),
              "a snapshot picked says nothing of being heard instead");
        check(findItem(window_->contentItem(), QStringLiteral("snapshotUse")) != nullptr &&
                  findItem(window_->contentItem(), QStringLiteral("snapshotBack")) != nullptr,
              "a snapshot picked has no doors out");
        rig->back();
        check(!notice->isVisible() && rig->snapshot() == -1, "Back did not give the snapshot up");
        return true;
    });
    // Its browser of rigs (ADR-0441, section 4): it opens over the strip with the
    // search field in focus, lists the six of Ghostnote's first, moving hears
    // nothing it cannot give back, and Escape closes it.
    steps_.emplace_back([this, check] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        if (rig == nullptr) {
            again_ = true;
            return false;
        }
        if (!rig->browsing()) {
            rig->browse();
            again_ = true;
            return false;
        }
        auto* browser = findItem(window_->contentItem(), QStringLiteral("rigBrowser"));
        auto* search = findItem(window_->contentItem(), QStringLiteral("rigSearch"));
        auto* list = findItem(window_->contentItem(), QStringLiteral("rigList"));
        auto* session =
            window_->findChild<ghostnote::app::RigBrowser*>(QStringLiteral("rigBrowserSession"));
        if (browser == nullptr || search == nullptr || list == nullptr || session == nullptr ||
            !browser->isVisible()) {
            again_ = true;
            return false;
        }
        check(search->hasActiveFocus(),
              "the browser of rigs does not open with the search field in focus");
        check(session->list()->total() >= 6 && session->list()->count() >= 6,
              "the browser of rigs lists fewer than the six of Ghostnote's");
        check(list->activeFocusOnTab(), "the browser's list cannot be reached by Tab");
        // The title elides before it runs under the doors beside it, in any
        // language and at any width.
        auto* title = findItem(window_->contentItem(), QStringLiteral("rigBrowserTitle"));
        auto* doors = findItem(window_->contentItem(), QStringLiteral("rigBrowserDoors"));
        check(title != nullptr && doors != nullptr, "the browser's title or its doors are missing");
        if (title != nullptr && doors != nullptr) {
            const qreal titleEnd = title->mapToItem(browser, QPointF(title->width(), 0)).x();
            const qreal doorsStart = doors->mapToItem(browser, QPointF(0, 0)).x();
            check(titleEnd <= doorsStart + 0.5, "the browser's title overlaps its doors");
        }
        session->step(1);
        check(session->current() == 0, "Down did not move to the first rig of the browser");
        session->cancel();
        check(!rig->browsing(), "Escape did not close the browser of rigs");
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* browser = findItem(window_->contentItem(), QStringLiteral("rigBrowser"));
        if (browser != nullptr) {
            again_ = true;
            return false;
        }
        check(findItem(window_->contentItem(), QStringLiteral("rigStrip")) != nullptr,
              "closing the browser of rigs lost the strip");
        return true;
    });
    // Its board (ADR-0441, section 6): "Edit rig" shows the rig's cards and its
    // cables in the strip's place, the keyboard on one stop of Tab; the card the
    // keyboard is on is the editor's current block; the strip comes back.
    steps_.emplace_back([this] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        if (rig == nullptr) {
            again_ = true;
            return false;
        }
        if (!rig->board()) {
            rig->setBoard(true);
            again_ = true;
            return false;
        }
        return findItem(window_->contentItem(), QStringLiteral("rigBoard")) != nullptr;
    });
    steps_.emplace_back([this, check] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* board = findItem(window_->contentItem(), QStringLiteral("rigBoard"));
        auto* cables = findItem(window_->contentItem(), QStringLiteral("rigCables"));
        auto* model =
            window_->findChild<ghostnote::app::RigBoardModel*>(QStringLiteral("rigBoardModel"));
        if (rig == nullptr || board == nullptr || cables == nullptr || model == nullptr ||
            !board->isVisible()) {
            again_ = true;
            return false;
        }
        check(findItem(window_->contentItem(), QStringLiteral("rigStrip")) == nullptr,
              "its board shows beside the strip, not in its place");
        check(model->blocks() == rig->count() && model->rowCount() == rig->count() + 2,
              "its board does not hold a card for each block and the rig's two ends");
        check(board->activeFocusOnTab() && cables->width() > 0.0,
              "its board cannot be reached by Tab or has no cables");
        check(findItem(window_->contentItem(), QStringLiteral("rigBoardButton")) != nullptr &&
                  findItem(window_->contentItem(), QStringLiteral("rigMacrosButton")) != nullptr,
              "its board lost the door back or the macros");
        check(model->cursor() == rig->current() + 1 && model->cursorOnBlock(),
              "the board's cursor is not on the block chosen");
        check(model->step(1) && rig->current() == 1, "Right did not follow the cable");
        return true;
    });
    // Its pointer (ADR-0441, section 6), with synthetic events: a card dragged to
    // a free cell is one undo step and keeps the cell; Escape before letting go
    // leaves the rig as it was; the bar of blocks is under the board; a block
    // dragged from it into a cable is one step more.
    const auto dragOnBoard = [this](bool escape, bool fromBar) {
        auto* board = findItem(window_->contentItem(), QStringLiteral("rigBoardSurface"));
        auto* model =
            window_->findChild<ghostnote::app::RigBoardModel*>(QStringLiteral("rigBoardModel"));
        if (board == nullptr || model == nullptr) {
            return false;
        }
        const auto sendMouse = [this](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
            QMouseEvent event(type, at, at, window_->mapToGlobal(at),
                              type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons,
                              Qt::NoModifier);
            QCoreApplication::sendEvent(window_, &event);
        };
        QPointF from;
        QPointF to;
        if (fromBar) {
            auto* chip = findItem(window_->contentItem(), QStringLiteral("blockChip"));
            if (chip == nullptr) {
                return false;
            }
            from = chip->mapToScene(QPointF(chip->width() / 2, chip->height() / 2));
            // Over the cable that leaves the card the cursor is on.
            to = board->mapToScene(model->cursorRect().center() +
                                   QPointF(model->columnPitch() / 2, 0.0));
        } else {
            if (!model->select(2)) {
                return false;
            }
            const QRectF card = model->cursorRect();
            from = board->mapToScene(card.center());
            to = from + QPointF(0.0, 3.0 * model->rowPitch());
        }
        sendMouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
        for (int step = 1; step <= 10; ++step) {
            sendMouse(QEvent::MouseMove, from + (to - from) * (step / 10.0), Qt::LeftButton);
        }
        if (escape) {
            pressKey(Qt::Key_Escape);
        }
        sendMouse(QEvent::MouseButtonRelease, to, Qt::NoButton);
        return true;
    };
    steps_.emplace_back([this, check, dragOnBoard] {
        auto* bar = findItem(window_->contentItem(), QStringLiteral("blockBar"));
        if (bar != nullptr && !bar->isVisible()) {
            auto* add = findItem(window_->contentItem(), QStringLiteral("rigBoardAdd"));
            check(add != nullptr && QMetaObject::invokeMethod(add, "clicked"),
                  "its board cannot open the blocks");
            again_ = true;
            return false;
        }
        auto* chip = findItem(window_->contentItem(), QStringLiteral("blockChip"));
        if (bar == nullptr || chip == nullptr || !bar->isVisible() || !chip->isVisible()) {
            again_ = true;
            return false;
        }
        const auto* rig =
            window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        gripSong_ = score_->song();
        check(rig != nullptr && rig->boardRig() != nullptr, "the board shows no rig");
        check(dragOnBoard(true, false), "the board's card could not be taken");
        return true;
    });
    steps_.emplace_back([this, check, dragOnBoard] {
        check(score_->song() == gripSong_, "Escape in a card's drag left the rig changed");
        auto* drag =
            window_->findChild<ghostnote::app::RigBoardDrag*>(QStringLiteral("rigBoardDrag"));
        check(drag != nullptr && !drag->active(), "Escape left the drag going");
        check(dragOnBoard(false, false), "the board's card could not be taken again");
        return true;
    });
    steps_.emplace_back([this, check, dragOnBoard] {
        check(score_->song() != gripSong_ &&
                  score_->undoName() == translateEditName(core::edit_names::kPlaceBlock),
              "a card dragged to a free cell did not make one \"Place block\" step");
        const auto* rig =
            window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        const core::Rig* shown = rig != nullptr ? rig->boardRig() : nullptr;
        check(shown != nullptr && shown->blocks.size() > 1 && shown->blocks[1].at.has_value(),
              "the card dragged did not keep its cell");
        score_->undo();
        check(score_->song()->track(0).rigs() == gripSong_->track(0).rigs(),
              "one undo did not give the card's drag back");
        check(dragOnBoard(false, true), "the bar's block could not be taken");
        return true;
    });
    steps_.emplace_back([this, check] {
        check(score_->undoName() == translateEditName(core::edit_names::kAddBlock),
              "a block dragged from the bar did not make one \"Add block\" step");
        score_->undo();
        check(score_->song()->track(0).rigs() == gripSong_->track(0).rigs(),
              "one undo did not give the bar's block back");
        // A drag that starts on the bare ground moves the view, never the rig:
        // no gesture of the board begins and the song is as it was.
        auto* surface = findItem(window_->contentItem(), QStringLiteral("rigBoardSurface"));
        auto* drag =
            window_->findChild<ghostnote::app::RigBoardDrag*>(QStringLiteral("rigBoardDrag"));
        auto* scroller = findItem(window_->contentItem(), QStringLiteral("rigBoardScroller"));
        if (surface != nullptr && drag != nullptr && scroller != nullptr) {
            const QPointF ground =
                surface->mapToScene(QPointF(surface->width() - 3.0, surface->height() - 3.0));
            const auto sendMouse = [this](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
                QMouseEvent event(type, at, at, window_->mapToGlobal(at),
                                  type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                                  buttons, Qt::NoModifier);
                QCoreApplication::sendEvent(window_, &event);
            };
            sendMouse(QEvent::MouseButtonPress, ground, Qt::LeftButton);
            for (int step = 1; step <= 6; ++step) {
                sendMouse(QEvent::MouseMove, ground - QPointF(8.0 * step, 8.0 * step),
                          Qt::LeftButton);
                check(!drag->active(), "a drag on the bare ground of the board began a gesture");
            }
            sendMouse(QEvent::MouseButtonRelease, ground - QPointF(48.0, 48.0), Qt::NoButton);
            check(score_->song()->track(0).rigs() == gripSong_->track(0).rigs(),
                  "a drag on the bare ground of the board changed the rig");
        } else {
            check(false, "the board's surface, scroller or drag is missing");
        }
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        rig->setBoard(false);
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* strip = findItem(window_->contentItem(), QStringLiteral("rigStrip"));
        if (strip == nullptr || !strip->isVisible()) {
            again_ = true;
            return false;
        }
        check(findItem(window_->contentItem(), QStringLiteral("rigBoard")) == nullptr,
              "the strip came back with the board still made");
        return true;
    });
    // What the board costs (roadmap, Milestone 9): while it is open it asks the
    // meters for nothing and writes no cable again until the rig changes; once
    // the tab is closed nothing of it is made, so playback, which the board
    // never reads, runs past no item, model, drag or cable of it. The figures
    // are printed for docs/performance.md.
    struct BoardFigures {
        int asked = 0;
        int items = 0;
        int writes = 0;
        qint64 since = 0;
        qint64 began = -1;
    };
    const auto figures = std::make_shared<BoardFigures>();
    steps_.emplace_back([this, figures] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (rig == nullptr || hub == nullptr) {
            again_ = true;
            return false;
        }
        figures->asked = hub->asked();
        rig->setBoard(true);
        return true;
    });
    steps_.emplace_back([this, figures] {
        auto* loader = findItem(window_->contentItem(), QStringLiteral("rigBoardLoader"));
        auto* board = findItem(window_->contentItem(), QStringLiteral("rigBoard"));
        auto* cables = findItem(window_->contentItem(), QStringLiteral("rigCables"));
        if (loader == nullptr || board == nullptr || cables == nullptr || !board->isVisible()) {
            again_ = true;
            return false;
        }
        const auto count = [](auto&& self, const QQuickItem* item) -> int {
            int found = 1;
            for (const QQuickItem* child : item->childItems()) {
                found += self(self, child);
            }
            return found;
        };
        // The count starts once the cables have held still for 200 ms (a slow
        // runner may still be laying the board out); after 5 s it starts anyway,
        // so a board that never settles still fails the check below.
        const qint64 now = clock_.elapsed();
        const int writes = cables->property("vertexWrites").toInt();
        if (figures->began < 0) {
            figures->began = now;
            figures->writes = writes;
            figures->since = now;
        } else if (writes != figures->writes) {
            figures->writes = writes;
            figures->since = now;
        }
        if (now - figures->since < 200 && now - figures->began < 5000) {
            again_ = true;
            return false;
        }
        figures->items = count(count, loader);
        figures->since = now;
        return true;
    });
    steps_.emplace_back([this, check, figures] {
        if (clock_.elapsed() - figures->since < 500) {
            again_ = true;
            return false;
        }
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        auto* cables = findItem(window_->contentItem(), QStringLiteral("rigCables"));
        if (rig == nullptr || hub == nullptr || cables == nullptr) {
            again_ = true;
            return false;
        }
        const int rewritten = cables->property("vertexWrites").toInt() - figures->writes;
        check(rewritten == 0, "an open board that nothing changed wrote its cables again");
        check(hub->asked() <= figures->asked, "the board asked the meters for a point");
        std::printf("rig board open: %d items, %d cable writes in 500 ms, %d meter points asked "
                    "(the strip: %d)\n",
                    figures->items, rewritten, hub->asked(), figures->asked);
        rig->setBoard(false);
        setLowerPanel("tab", QStringLiteral("piano-roll"));
        setLowerPanel("open", false);
        return true;
    });
    steps_.emplace_back([this, check, figures] {
        auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        if (hub == nullptr ||
            findItem(window_->contentItem(), QStringLiteral("rigPane")) != nullptr) {
            again_ = true;
            return false;
        }
        const auto models = window_->findChildren<ghostnote::app::RigBoardModel*>().size();
        const auto drags = window_->findChildren<ghostnote::app::RigBoardDrag*>().size();
        const auto cables = window_->findChildren<ghostnote::app::RigCablesItem*>().size();
        check(models == 0 && drags == 0 && cables == 0 &&
                  findItem(window_->contentItem(), QStringLiteral("rigBoard")) == nullptr,
              "something of the board is made while the Rig tab is closed");
        check(hub->asked() <= figures->asked, "a rig point is asked for while the tab is closed");
        std::printf("rig board closed: 0 items, %lld models, %lld drags, %lld cable items, "
                    "%d meter points asked\n",
                    static_cast<long long>(models), static_cast<long long>(drags),
                    static_cast<long long>(cables), hub->asked());
        setLowerPanel("open", true);
        setLowerPanel("tab", QStringLiteral("rig"));
        return true;
    });
    // Its files (ADR-0441, section 7): a cabinet's view says what its response
    // is, with its curve, and offers a second; a capture block with no file
    // offers to choose one; neither reads anything once closed.
    steps_.emplace_back([this, check] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        if (rig == nullptr) {
            again_ = true;
            return false;
        }
        for (int row = 0; row < rig->count(); ++row) {
            if (rig->data(rig->index(row), ghostnote::app::RigEditor::KindRole).toString() ==
                QStringLiteral("cabinet")) {
                rig->setCurrent(row);
                rig->setOpenId(rig->currentId());
                auto* more = findItem(window_->contentItem(), QStringLiteral("rigAllParameters"));
                check(more != nullptr && more->isVisible() &&
                          QMetaObject::invokeMethod(more, "clicked"),
                      "the cabinet has no door to its full view");
                return true;
            }
        }
        check(false, "the built-in rig has no cabinet to show the files of");
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* view = findItem(window_->contentItem(), QStringLiteral("cabinetView"));
        auto* curve = findItem(window_->contentItem(), QStringLiteral("fileCardCurve"));
        if (rig == nullptr || view == nullptr || !view->isVisible() || curve == nullptr ||
            !curve->isVisible()) {
            again_ = true;
            return false;
        }
        const ghostnote::app::RigFiles* files = rig->files();
        check(files->active() && files->kind() == QStringLiteral("cabinet") &&
                  files->files().size() == 1,
              "a cabinet's view does not hold its response");
        check(findItem(window_->contentItem(), QStringLiteral("fileCardTitle")) != nullptr &&
                  findItem(window_->contentItem(), QStringLiteral("cabinetChoose")) != nullptr,
              "a cabinet's view does not name its response or offer a second");
        auto* licence = findItem(window_->contentItem(), QStringLiteral("fileCard_licence"));
        check(licence != nullptr && licence->activeFocusOnTab(),
              "a response's licence cannot be reached by Tab");
        // A capture block added, with no file yet: its view offers to choose one.
        const int blocksBefore = rig->count();
        check(rig->add(QStringLiteral("capture"),
                       static_cast<int>(ghostnote::app::StripSection::Amp)) &&
                  rig->count() == blocksBefore + 1,
              "a capture block could not be added");
        for (int row = 0; row < rig->count(); ++row) {
            if (rig->data(rig->index(row), ghostnote::app::RigEditor::KindRole).toString() ==
                QStringLiteral("capture")) {
                rig->setCurrent(row);
                rig->setOpenId(rig->currentId());
            }
        }
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        auto* view = findItem(window_->contentItem(), QStringLiteral("captureView"));
        auto* choose = findItem(window_->contentItem(), QStringLiteral("captureChoose"));
        if (rig == nullptr || view == nullptr || !view->isVisible() || choose == nullptr ||
            !choose->isVisible()) {
            again_ = true;
            return false;
        }
        check(rig->files()->kind() == QStringLiteral("capture") && rig->files()->files().isEmpty(),
              "a capture block with no file shows one");
        check(choose->activeFocusOnTab(),
              "the button that chooses a capture cannot be reached by Tab");
        pressKey(Qt::Key_Escape);
        score_->undo(); // the capture block goes, and its view with it
        rig->setCurrent(0);
        rig->setOpenId(rig->currentId());
        return true;
    });
    steps_.emplace_back([this, check] {
        auto* view = findItem(window_->contentItem(), QStringLiteral("rigInspector"));
        auto* rig = window_->findChild<ghostnote::app::RigEditor*>(QStringLiteral("rigEditor"));
        if (view == nullptr || rig == nullptr || !view->isVisible()) {
            again_ = true;
            return false;
        }
        check(rig->open() == 0, "the rig's block did not open to its view");
        rig->setOpenId(0);
        score_->undo();
        check(!rig->hasRig() && rig->count() == 0, "the rig chosen was not undone");
        setLowerPanel("tab", QStringLiteral("piano-roll"));
        setLowerPanel("open", false);
        return true;
    });
    steps_.emplace_back([this, check, before, scoreView] {
        auto* view = scoreView();
        if (view == nullptr || view->height() < before->scoreHeight - 1.0) {
            again_ = true;
            return false;
        }
        check(std::abs(view->height() - before->scoreHeight) < 1.0,
              "closed, it did not give the score its room back");
        const auto* hub = window_->findChild<ghostnote::app::MeterHub*>(QStringLiteral("meterHub"));
        check(hub != nullptr && hub->asked() == 0, "closed, its meters still ask for their points");
        return false;
    });
}

// What the window keeps of the lower panel (`lowerPanelState` in Main.qml,
// ADR-0265): "open", "height" and "shown"; set, "open" and "tab" go to the
// panels' layout.
QVariant Startup::lowerPanel(const char* name) const {
    const auto* state = window_ != nullptr
                            ? window_->findChild<QObject*>(QStringLiteral("lowerPanelState"))
                            : nullptr;
    return state != nullptr ? state->property(name) : QVariant();
}

void Startup::setLowerPanel(const char* name, const QVariant& value) {
    // Whether the edge under the score shows, and which of its panels, are
    // the panels' layout's (ADR-0421).
    const bool open = qstrcmp(name, "open") == 0;
    if (open || qstrcmp(name, "tab") == 0) {
        auto* layout = window_ != nullptr
                           ? window_->findChild<QObject*>(QStringLiteral("panelLayout"))
                           : nullptr;
        if (auto* bottom =
                layout != nullptr ? layout->property("bottom").value<QObject*>() : nullptr) {
            bottom->setProperty(open ? "open" : "chosen", value);
        }
        return;
    }
    if (auto* state = window_ != nullptr
                          ? window_->findChild<QObject*>(QStringLiteral("lowerPanelState"))
                          : nullptr) {
        state->setProperty(name, value);
    }
}

// The item `name` made now, as its first use would: its loader is named after
// it (START-1).
QObject* Startup::made(const QString& name) const {
    if (auto* loader = window_->findChild<QObject*>(name + QStringLiteral("Loader"))) {
        loader->setProperty("active", true);
    }
    return window_->findChild<QObject*>(name);
}

// The Track inspector shows the caret's track alone. A
// mix change, and its undo, change it but must not make it again; a name typed
// in it goes to its track. The mix itself is checked in
// tests/app/test_score_editing.cpp (ADR-0181).
void Startup::queueTrackRow() {
    struct State {
        QString panels; ///< restore the original inspectors before checking mixer subscriptions
        QPointer<QObject> trackRow; ///< the inspector, which a mix change keeps
        QString trackName;          ///< the first track's name before it was renamed
        int trackProgram = -1;      ///< the first track's program before it was changed
    };
    const auto state = std::make_shared<State>();
    const auto check = scenario(QStringLiteral("track row"));
    // The song panel is made as it first opens, and kept once it closes; it
    // is left open or closed as it was.
    steps_.emplace_back([this, state, check] {
        state->panels = window_->findChild<PanelLayout*>()->state();
        const bool shown = window_->property("showSongPane").toBool();
        window_->setProperty("showSongPane", true);
        check(window_->findChild<QObject*>(QStringLiteral("songPane")) != nullptr,
              "the song panel is not made as it opens");
        window_->setProperty("showSongPane", shown);
        return false;
    });
    // Song and Track are made independently, then retained across moves.
    steps_.emplace_back([this, check] {
        auto* pane = window_->findChild<QObject*>(QStringLiteral("songPane"));
        check(pane != nullptr, "the song panel is not kept once it closes");
        check(pane && !pane->findChild<QObject*>(QStringLiteral("trackPanel")),
              "Song created a second Track inspector");
        window_->findChild<PanelLayout*>()->show(QStringLiteral("track"));
        return true;
    });
    steps_.emplace_back([this, state, check] {
        state->trackRow = findItem(window_->contentItem(), QStringLiteral("trackPanel"));
        check(state->trackRow != nullptr, "the Track tab shows no track");
        if (state->trackRow != nullptr) {
            check(state->trackRow->property("index").toInt() == score_->caretTrack(),
                  "the Track tab does not show the caret's track");
        }
        score_->setTrackMix(0, 0.25, -0.5, false, true);
        return true;
    });
    steps_.emplace_back([this] {
        score_->undo();
        return true;
    });
    steps_.emplace_back([this, state, check] {
        check(state->trackRow != nullptr, "a mix change made the Track tab again");
        if (state->trackRow == nullptr) {
            return false;
        }
        // The track's name typed in the Track tab.
        state->trackName = score_->trackNames().front();
        check(QMetaObject::invokeMethod(state->trackRow, "rename"),
              "the Track tab does not take another name");
        auto* field = state->trackRow->findChild<QObject*>(QStringLiteral("trackNameField"));
        check(field != nullptr, "the Track tab has no field for the name");
        if (field == nullptr) {
            return false;
        }
        check(field->property("text").toString() == state->trackName,
              "the field does not start with the track's name");
        field->setProperty("text", QStringLiteral("Renamed in the panel"));
        QMetaObject::invokeMethod(field, "textEdited");
        QMetaObject::invokeMethod(field, "editingFinished");
        check(score_->trackNames().front() == QStringLiteral("Renamed in the panel"),
              "the name typed in the Track tab was not given to the track");
        check(score_->undoName() == ScoreDocument::tr("Rename track"),
              "renaming a track is not undoable");
        score_->undo();
        return true;
    });
    steps_.emplace_back([this, state, check] {
        check(!score_->modified() && score_->trackNames().front() == state->trackName,
              "undoing the rename did not restore the song");
        return false;
    });
    // The track's sound (ADR-0206): one menu for every row, its 16 families
    // made the first time it opens, the track's program marked; choosing
    // another is one undo step. The document's side is in tests/app.
    const auto programOf = [this] {
        const QVariantList tracks = score_->tracks();
        return tracks.isEmpty()
                   ? -1
                   : tracks.front().toMap().value(QStringLiteral("program"), -1).toInt();
    };
    steps_.emplace_back([this, state, check, programOf] {
        auto* menu = window_->findChild<QObject*>(QStringLiteral("programMenu"));
        auto* soundMenu = window_->findChild<QObject*>(QStringLiteral("trackSoundMenu"));
        auto* button =
            state->trackRow != nullptr
                ? state->trackRow->findChild<QObject*>(QStringLiteral("trackSoundButton"))
                : nullptr;
        check(menu != nullptr && soundMenu != nullptr && button != nullptr,
              "no sound menu in the song panel or the Sound menu");
        if (menu == nullptr || soundMenu == nullptr || button == nullptr) {
            return false;
        }
        const int program = programOf();
        // The row is out of sight while the song panel is closed.
        check(button->property("visible").toBool() ==
                  (program >= 0 && state->trackRow->property("visible").toBool()),
              "the Track tab's sound button shows on a drum track, or hides on another");
        check(soundMenu->property("enabled").toBool() == (program >= 0),
              "the Sound menu's sound of the track is off, or on for drums");
        if (program < 0) {
            return false;
        }
        check(menu->property("count").toInt() == 0 && soundMenu->property("count").toInt() == 0,
              "a sound menu made its items with the window");
        QMetaObject::invokeMethod(button, "clicked");
        check(menu->property("count").toInt() == 16 && menu->property("track").toInt() == 0 &&
                  soundMenu->property("count").toInt() == 0,
              "opening the row's sound menu did not make its 16 families, and only its own");
        QVariant mine;
        QVariant other;
        const int wanted = program == 29 ? 30 : 29;
        QMetaObject::invokeMethod(menu, "itemOf", Q_RETURN_ARG(QVariant, mine),
                                  Q_ARG(QVariant, program));
        QMetaObject::invokeMethod(menu, "itemOf", Q_RETURN_ARG(QVariant, other),
                                  Q_ARG(QVariant, wanted));
        auto* chosen = mine.value<QObject*>();
        auto* next = other.value<QObject*>();
        check(chosen != nullptr && chosen->property("chosen").toBool() && next != nullptr &&
                  !next->property("chosen").toBool(),
              "the sound menu does not mark the track's program alone");
        if (next == nullptr) {
            return false;
        }
        QMetaObject::invokeMethod(next, "triggered");
        check(programOf() == wanted && score_->undoName() == ScoreDocument::tr("Change sound"),
              "choosing a sound did not give it to the track as one undo step");
        state->trackProgram = program;
        score_->undo();
        return true;
    });
    steps_.emplace_back([this, state, check, programOf] {
        auto* menu = window_->findChild<QObject*>(QStringLiteral("programMenu"));
        if (menu != nullptr && menu->property("visible").toBool()) {
            again_ = true; // it fades out
            return false;
        }
        check(!score_->modified() && programOf() == state->trackProgram,
              "undoing the sound did not restore the track's");
        return false;
    });
    // While the Track tab is open: one that closes slides out of sight, sooner
    // or later than the capo is moved and undone.
    queueTuningFields();
    steps_.emplace_back([this, state] {
        window_->findChild<PanelLayout*>()->setState(state->panels);
        return false;
    });
}

// A symbol edited where it is drawn (ADR-0130): what a click on the time
// signature of the first page calls opens the measure popup for the measure
// the signature starts at. Nothing is changed. What the document finds where
// is checked in tests/app/test_symbols.cpp (ADR-0181).
void Startup::queueSymbols() {
    const auto check = scenario(QStringLiteral("symbol"));
    steps_.emplace_back([this, check] {
        const auto page = score_->page(0);
        auto* view = window_->findChild<QObject*>(QStringLiteral("scoreView"));
        if (!page || view == nullptr) {
            return false;
        }
        const auto digit = std::ranges::find(page->glyphs, notation::Role::TimeSignature,
                                             &notation::GlyphItem::role);
        if (digit == page->glyphs.end()) {
            return false; // a view that writes none on its first page
        }
        const QVariantMap symbol = score_->symbolAt(0, digit->origin.x + 0.5, digit->origin.y);
        check(QMetaObject::invokeMethod(view, "editSymbol", Q_ARG(int, 0),
                                        Q_ARG(QVariant, QVariant(symbol))),
              "the score view does not edit a symbol");
        const auto* popup = window_->findChild<QObject*>(QStringLiteral("measurePopup"));
        check(popup != nullptr && popup->property("visible").toBool(),
              "the time signature's measure popup did not open");
        if (popup != nullptr) {
            const int measure = symbol.value(QStringLiteral("measure")).toInt();
            check(popup->property("focusedKind").toString() == QStringLiteral("time") &&
                      score_->caretMeasure() == measure,
                  "the measure popup is not for the time signature of that measure");
            const QVariantMap written = score_->signatureAt(measure);
            check(!written.isEmpty() &&
                      score_->caretTimeNumerator() ==
                          written.value(QStringLiteral("numerator")).toInt() &&
                      score_->caretTimeDenominator() ==
                          written.value(QStringLiteral("denominator")).toInt(),
                  "the measure popup does not show the measure's time signature");
        }
        return false;
    });
    steps_.emplace_back([this, check] {
        // It closes as it opened, and the song is as it was.
        if (auto* popup = window_->findChild<QObject*>(QStringLiteral("measurePopup"));
            popup != nullptr && popup->property("visible").toBool()) {
            QMetaObject::invokeMethod(popup, "close");
        }
        check(!score_->modified(), "opening a symbol's measure popup changed the song");
        return false;
    });
}

// A symbol edited with the pointer, as a hand does it (ADR-0130, ADR-0178):
// over the first page's time signature the page lights it, and one click
// there opens the measure popup.
void Startup::queueSymbolClick() {
    const auto check = scenario(QStringLiteral("symbol click"));
    const auto send = [this](QEvent::Type type, QPointF at) {
        QMouseEvent event(type, at, at, window_->mapToGlobal(at),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(window_, &event);
    };
    // Where the time signature is in the window, and whether the song had
    // unsaved changes; no point for a view that writes none on its first page.
    struct Found {
        std::optional<QPointF> at;
        QPointF onPaper;
        bool modified = false;
    };
    const auto found = std::make_shared<Found>();
    steps_.emplace_back([this, found, send] {
        const auto page = score_->page(0);
        auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        if (!page || view == nullptr) {
            return false;
        }
        const auto digit = std::ranges::find(page->glyphs, notation::Role::TimeSignature,
                                             &notation::GlyphItem::role);
        if (digit == page->glyphs.end()) {
            return false;
        }
        if (!uncoverScore()) {
            return false;
        }
        // The view shows the top of the first page, and stands still there.
        if (view->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        const QQuickItem* light = symbolHighlight(view, 0);
        const double scale =
            view->property("unit").toDouble() * view->property("shownZoom").toDouble();
        const QPointF onPaper((digit->origin.x + 0.5) * scale, digit->origin.y * scale);
        if (light == nullptr || light->parentItem() == nullptr ||
            !view->contains(view->mapFromScene(light->parentItem()->mapToScene(onPaper)))) {
            QMetaObject::invokeMethod(view, "toTop");
            again_ = true;
            return false;
        }
        found->onPaper = onPaper;
        found->at = light->parentItem()->mapToScene(onPaper);
        found->modified = score_->modified();
        send(QEvent::MouseMove, *found->at);
        return false;
    });
    steps_.emplace_back([this, found, send, check] {
        if (!found->at) {
            return false;
        }
        auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        const QQuickItem* light = symbolHighlight(view, 0);
        check(light != nullptr && light->isVisible(),
              "the time signature under the pointer is not lit");
        if (light != nullptr) {
            check(QRectF(light->position(), light->size()).contains(found->onPaper),
                  "what is lit is not round the pointer");
        }
        send(QEvent::MouseButtonPress, *found->at);
        send(QEvent::MouseButtonRelease, *found->at);
        return false;
    });
    steps_.emplace_back([this, found, send, check] {
        if (!found->at) {
            return false;
        }
        auto* popup = window_->findChild<QObject*>(QStringLiteral("measurePopup"));
        check(popup != nullptr && popup->property("visible").toBool() &&
                  popup->property("focusedKind").toString() == QStringLiteral("time"),
              "a click on the time signature did not open the measure popup");
        if (popup != nullptr) {
            const QVariantMap written = score_->signatureAt(score_->caretMeasure());
            check(!written.isEmpty() &&
                      score_->caretTimeNumerator() ==
                          written.value(QStringLiteral("numerator")).toInt() &&
                      score_->caretTimeDenominator() ==
                          written.value(QStringLiteral("denominator")).toInt(),
                  "the measure popup does not show the time signature that was clicked");
            QMetaObject::invokeMethod(popup, "close");
        }
        // The pointer leaves the page.
        send(QEvent::MouseMove, QPointF(1, 1));
        return false;
    });
    steps_.emplace_back([this, found, check] {
        if (!found->at) {
            return false;
        }
        auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        const QQuickItem* light = symbolHighlight(view, 0);
        check(light == nullptr || !light->isVisible(),
              "the time signature stays lit with the pointer away");
        check(score_->modified() == found->modified, "a click on a symbol changed the song");
        return false;
    });
}

// Writing on the notation (ADR-0491): a click on a staff marks a note there,
// where the document places its head, and writes nothing; a second one writes
// it as one undo step, and Escape goes back to the tablature. Nothing to check
// on a first page without notation.
void Startup::queueNoteClick() {
    const auto check = scenario(QStringLiteral("note click"));
    const auto send = [this](QEvent::Type type, QPointF at) {
        QMouseEvent event(type, at, at, window_->mapToGlobal(at),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(window_, &event);
    };
    struct Found {
        std::optional<QPointF> at; // in the window
        QPointF head;              // where the ghost's head goes on the paper
        std::optional<core::Song> before;
    };
    const auto found = std::make_shared<Found>();
    steps_.emplace_back([this, found, send] {
        const auto page = score_->page(0);
        auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        if (!page || view == nullptr) {
            return false;
        }
        const auto staff = std::ranges::find(page->staves, notation::StaffView::Standard,
                                             &notation::StaffBox::view);
        if (staff == page->staves.end()) {
            return false;
        }
        const auto measure = std::ranges::find_if(page->measures, [&](const auto& box) {
            return staff->y >= box.y - 1e-9 && staff->y <= box.y + box.height + 1e-9;
        });
        if (measure == page->measures.end() || !uncoverScore()) {
            return false;
        }
        if (view->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        // The middle line, in the middle of the system's first measure.
        const double x = measure->x + measure->width / 2;
        const double y = staff->y + staff->height / 2;
        const QVariantMap place = score_->notePlaceAt(0, x, y);
        const QQuickItem* light = symbolHighlight(view, 0);
        const double scale =
            view->property("unit").toDouble() * view->property("shownZoom").toDouble();
        const QPointF onPaper(x * scale, y * scale);
        if (place.isEmpty() || light == nullptr || light->parentItem() == nullptr) {
            return false;
        }
        if (!view->contains(view->mapFromScene(light->parentItem()->mapToScene(onPaper)))) {
            QMetaObject::invokeMethod(view, "toTop");
            again_ = true;
            return false;
        }
        found->head = QPointF(place.value(QStringLiteral("x")).toDouble() * scale,
                              place.value(QStringLiteral("y")).toDouble() * scale);
        found->at = light->parentItem()->mapToScene(onPaper);
        found->before = *score_->song();
        send(QEvent::MouseMove, *found->at);
        return false;
    });
    steps_.emplace_back([this, found, send, check] {
        if (!found->at) {
            return false;
        }
        auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        const QQuickItem* light = symbolHighlight(view, 0);
        const auto click = [&] {
            send(QEvent::MouseButtonPress, *found->at);
            send(QEvent::MouseButtonRelease, *found->at);
        };
        click();
        check(*score_->song() == *found->before, "one click on the notation wrote a note");
        const QQuickItem* mark = light != nullptr
                                     ? findItem(light->parentItem(), QStringLiteral("staffCaret"))
                                     : nullptr;
        check(mark != nullptr && mark->isVisible(),
              "a click on the notation does not mark a note there");
        if (mark != nullptr) {
            check(std::abs(mark->x() - found->head.x()) < 0.5 &&
                      std::abs(mark->y() - found->head.y()) < 0.5,
                  "the note marked is not where the document puts it");
        }
        click();
        return false;
    });
    steps_.emplace_back([this, found, send, check] {
        if (!found->at) {
            return false;
        }
        check(*score_->song() != *found->before &&
                  score_->undoName() == ScoreDocument::tr("Enter note"),
              "a second click did not put the note");
        score_->undo();
        check(*score_->song() == *found->before, "the note a click put is not one undo step");
        pressKey(Qt::Key_Escape); // back to the tablature
        send(QEvent::MouseMove, *found->at + QPointF(0, 1));
        return false;
    });
    steps_.emplace_back([this, found, check] {
        if (!found->at) {
            return false;
        }
        // The steps after this one start from the song laid out again.
        if (score_->busy()) {
            again_ = true;
            return false;
        }
        auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        const QQuickItem* light = symbolHighlight(view, 0);
        check(light == nullptr ||
                  findItem(light->parentItem(), QStringLiteral("staffCaret")) == nullptr,
              "Escape leaves the caret on the notation");
        return false;
    });
}

// The tuner open over a track with strings tunes to them: by its preset,
// or by an entry of the track's own for a tuning no preset has, and back
// when the tuning comes back. Prints "tuner: <strings>" each time.
void Startup::queueTunerFollowsTrack() {
    struct State {
        QVariantMap tuningBefore; ///< the first track's tuning before it changed
    };
    const auto state = std::make_shared<State>();
    const auto strings = [this] {
        const auto* tuner = window_->findChild<TunerController*>();
        return tuner != nullptr ? tuner->stringNames().join(QLatin1Char(' ')) : QString();
    };
    const auto check = scenario(QStringLiteral("tuner"));
    steps_.emplace_back([this, state, strings, check] {
        state->tuningBefore = score_->trackTuning(score_->track());
        std::printf("tuner: %s\n", qPrintable(strings()));
        check(state->tuningBefore.value(QStringLiteral("fretted")).toBool() &&
                  strings() == state->tuningBefore.value(QStringLiteral("notes")).toString(),
              "the tuner does not tune to the track's strings");
        // A whole step down, which no preset has.
        score_->setTrackTuning(score_->track(), QStringLiteral("D1 G1 C2 F2"), 0, false);
        return true;
    });
    steps_.emplace_back([this, strings, check] {
        const auto* tuner = window_->findChild<TunerController*>();
        const QString track = score_->trackNames().value(score_->track());
        std::printf("tuner: %s\n", qPrintable(strings()));
        check(tuner != nullptr &&
                  tuner->tuning() == static_cast<int>(tuner->tuningLabels().size()) - 1 &&
                  tuner->tuningLabels().last() == TunerController::tr("Track: %1").arg(track),
              "the tuner has no entry for the track's own tuning");
        score_->undo();
        return true;
    });
    steps_.emplace_back([this, state, strings, check] {
        const auto* tuner = window_->findChild<TunerController*>();
        std::printf("tuner: %s\n", qPrintable(strings()));
        check(strings() == state->tuningBefore.value(QStringLiteral("notes")).toString(),
              "the tuner did not follow the tuning back");
        check(tuner != nullptr && !tuner->tuningLabels().last().startsWith(
                                      TunerController::tr("Track: %1").arg(QString())),
              "the track's own entry outlived its tuning");
        return false;
    });
}

// Whatever tuning the tuner shows, its parts stay inside its pane: the eight
// strings of the widest one fit beside each other, and the controls under
// them keep their width.
void Startup::queueTunerFits() {
    steps_.emplace_back([this] {
        auto* tuner = window_->findChild<TunerController*>();
        auto* pane = findItem(window_->contentItem(), QStringLiteral("tunerPane"));
        if (tuner == nullptr || pane == nullptr) {
            failure_ = QStringLiteral("no tuner");
            return false;
        }
        const int shown = tuner->tuning();
        const QStringList labels = tuner->tuningLabels();
        for (int index = 0; index < labels.size() && failure_.isEmpty(); ++index) {
            tuner->setTuning(index);
            polishShown(pane);
            if (const QString leaving = leavingSides(pane, pane); !leaving.isEmpty()) {
                failure_ = QStringLiteral("with %1 the tuner's %2 leaves its pane (%3 wide)")
                               .arg(labels.at(index), leaving)
                               .arg(pane->width());
            }
        }
        tuner->setTuning(shown);
        return false;
    });
}

// The tuner widens with the window (ADR-0290): 320 px up to a window 1280 px
// wide and 440 px from 1600, its parts inside it. The window goes back to
// its size after.
void Startup::queueTunerWidens() {
    struct Widths {
        int window;
        int tuner;
    };
    auto size = std::make_shared<QSize>();
    steps_.emplace_back([this, size] {
        *size = window_->size();
        return false;
    });
    for (const Widths widths : {Widths{1280, 320}, Widths{1700, 440}}) {
        steps_.emplace_back([this, widths] {
            window_->resize(widths.window, window_->height());
            return false;
        });
        steps_.emplace_back([this, widths] {
            auto* pane = findItem(window_->contentItem(), QStringLiteral("tunerPane"));
            if (pane == nullptr) {
                failure_ = QStringLiteral("no tuner");
                return false;
            }
            // The new size comes as an event.
            if (qRound(window_->contentItem()->width()) != widths.window) {
                again_ = true;
                return false;
            }
            polishShown(pane);
            if (qRound(pane->width()) != widths.tuner) {
                failure_ = QStringLiteral("in a window %1 wide the tuner is %2 wide, not %3")
                               .arg(widths.window)
                               .arg(pane->width())
                               .arg(widths.tuner);
            } else if (const QString leaving = leavingSides(pane, pane); !leaving.isEmpty()) {
                failure_ = QStringLiteral("in a window %1 wide the tuner's %2 leaves its pane")
                               .arg(widths.window)
                               .arg(leaving);
            }
            return false;
        });
    }
    steps_.emplace_back([this, size] {
        window_->resize(*size);
        return false;
    });
}

// The lyric sheet (ADR-0480) opens over the score on the line at the caret,
// writes there what is typed and gives the keyboard back to the score. What it
// does with a line is checked in tests/app/test_lyric_sheet_model.cpp.
void Startup::queueLyricSheet() {
    struct State {
        bool singing = false; ///< whether the lyric sheet steps run
    };
    const auto state = std::make_shared<State>();
    const auto check = scenario(QStringLiteral("lyric sheet"));
    // A note to sing.
    steps_.emplace_back([this, state] {
        state->singing =
            score_->caretPage() >= 0 && editor_->caretPitched() && score_->caret().voice == 0;
        if (!state->singing) {
            return false;
        }
        if (editor_->caretFretted()) {
            score_->typeDigit(5);
        } else {
            editor_->typeNoteName(0, false);
        }
        return true;
    });
    steps_.emplace_back([this, state, check] {
        if (!state->singing) {
            return false;
        }
        QMetaObject::invokeMethod(window_, "openLyrics");
        auto* pane = window_->findChild<QQuickItem*>(QStringLiteral("lyricSheet"));
        auto* model = pane == nullptr
                          ? nullptr
                          : pane->findChild<LyricSheetModel*>(QStringLiteral("lyricSheetModel"));
        check(pane != nullptr && pane->isVisible() && model != nullptr, "it does not open");
        if (pane == nullptr || model == nullptr) {
            return true;
        }
        const auto* field = pane->findChild<QQuickItem*>(QStringLiteral("lyricField"));
        check(field != nullptr && field->hasActiveFocus(), "it does not take the keyboard");
        check(model->row() >= 0 && model->row() == model->rowAtCaret(),
              "it does not write on the line at the caret");
        model->type(QStringLiteral("la"));
        check(field != nullptr && model->text() == QStringLiteral("la"),
              "the line does not say what was typed");
        QMetaObject::invokeMethod(pane, "close");
        check(!pane->isVisible(), "it does not close");
        for (int i = 0; i < 4 && score_->modified() && score_->canUndo(); ++i) {
            score_->undo();
        }
        return true;
    });
    steps_.emplace_back([this, state, check] {
        if (!state->singing) {
            return false;
        }
        check(!score_->modified(), "undoing the line did not restore the song");
        return false;
    });
}

// The note effects palette open at the caret (`--effects`, ADR-0109) lights
// the tiles of what the caret's note has: staccato, a wide vibrato, a
// diminuendo and a long fermata put on a note typed there, out again once undone.
// The effects themselves are checked in tests/app/test_caret_editor.cpp
// (ADR-0181).
void Startup::queueEffectsPalette() {
    struct State {
        std::optional<QStringList> litBefore; ///< the palette's tiles lit before its steps
    };
    const auto state = std::make_shared<State>();
    const auto check = scenario(QStringLiteral("effects palette"));
    constexpr int kStaccato = static_cast<int>(core::NoteEffect::Staccato);
    const auto lit = [this] {
        QStringList tips;
        litTips(qobject_cast<const QQuickItem*>(effectsPanel_.data()), tips);
        tips.sort();
        return tips;
    };
    const auto tip = [](const char* text) {
        return QCoreApplication::translate("EffectsPalette", text);
    };
    steps_.emplace_back([this, state, lit] {
        state->litBefore.reset();
        if (effectsPanel_ == nullptr || !effectsPanel_->property("opened").toBool() ||
            score_->caretPage() < 0 || !editor_->caretPitched()) {
            return false;
        }
        if (!effectsPanel_->property("ready").toBool()) {
            again_ = true; // its tiles are made between frames
            return false;
        }
        state->litBefore = lit();
        if (editor_->caretFretted()) {
            score_->typeDigit(5);
        } else {
            editor_->typeNoteName(0, false);
        }
        return true;
    });
    steps_.emplace_back([this, state, check] {
        if (!state->litBefore) {
            return false;
        }
        auto* const symbols = effectsPanel_->findChild<SymbolPanel*>();
        check(symbols != nullptr, "the palette has no symbols");
        if (symbols == nullptr) {
            state->litBefore.reset();
            return false;
        }
        editor_->toggleEffect(kStaccato);
        editor_->setVibrato(static_cast<int>(core::Vibrato::Wide));
        symbols->apply(QStringLiteral("diminuendo"), QStringLiteral("on"));
        symbols->apply(QStringLiteral("fermata"), QStringLiteral("long"));
        return true;
    });
    steps_.emplace_back([this, state, lit, tip, check] {
        if (!state->litBefore) {
            return false;
        }
        const QStringList tips = lit();
        const bool staccato = (editor_->caretEffects() & (1 << kStaccato)) != 0;
        check(tips.contains(tip("%1 (%2)")
                                .arg(editor_->effectName(kStaccato))
                                .arg(editor_->effectKey(kStaccato))) == staccato,
              "the staccato tile is not lit as the note is");
        check(tips.contains(tip("Wide vibrato")) && tips.contains(tip("Diminuendo")) &&
                  tips.contains(tip("Long fermata")),
              "the tiles of the vibrato, the hairpin and the fermata are not lit");
        for (int i = 0; i < 8 && score_->modified() && score_->canUndo(); ++i) {
            score_->undo();
        }
        return true;
    });
    steps_.emplace_back([this, state, lit, check] {
        if (!state->litBefore) {
            return false;
        }
        check(!score_->modified() && lit() == *state->litBefore,
              "the tiles lit did not go out with the effects undone");
        return false;
    });
}

void Startup::pressKey(int key, Qt::KeyboardModifiers modifiers, const QString& text) {
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        qt_handleKeyEvent(window_, type, key, modifiers, text, false, 1);
    }
}

void Startup::typeText(const QString& text) {
    for (const QChar c : text) {
        // A printable key's code is its character, in capitals.
        pressKey(static_cast<int>(c.toUpper().unicode()), Qt::NoModifier, QString(c));
    }
}

// The command palette (ADR-0135), typed into as a person would: Ctrl+E opens
// it, a few letters find a note effect, Enter puts it on the caret's note and
// closes; Ctrl+E and Enter run the command used last again. A number goes to
// its measure, with playback; "tempo 90" sets the tempo there, and the space
// typed into it plays nothing; Escape closes it with nothing done, and Ctrl+E
// opens it again as it fades and closes it. Undone, the song must end as it
// started.
void Startup::queueCommands() {
    struct State {
        QPointer<QObject> commandPalette; ///< the command palette, for its steps
        bool commanding = false;          ///< whether the command palette steps run
        int commandMeasure = 0;           ///< the measure the palette was asked to go to
    };
    const auto state = std::make_shared<State>();
    const auto check = scenario(QStringLiteral("command palette"));
    constexpr int kPalmMute = static_cast<int>(core::NoteEffect::PalmMute);
    const auto palmMuted = [this] {
        return (editor_->caretEffects() & (1 << kPalmMute)) != 0;
    };
    const auto chosen = [state] {
        return state->commandPalette != nullptr
                   ? state->commandPalette->property("chosenId").toString()
                   : QString();
    };
    const auto shows = [state] {
        return state->commandPalette != nullptr &&
               state->commandPalette->property("visible").toBool();
    };
    // Another popup holds the window's shortcuts while it shows, fading out
    // included (the lyrics popup the effects opened and closed): Ctrl+E waits
    // for it to go, as a person sees it go. Tooltips hold nothing.
    const auto anotherPopupShows = [this, state] {
        const auto objects = window_->findChildren<QObject*>();
        return std::ranges::any_of(objects, [state](const QObject* object) {
            return object != state->commandPalette && object->inherits("QQuickPopup") &&
                   !object->inherits("QQuickToolTip") && object->property("visible").toBool();
        });
    };
    // Where the keys went, for a failure: the window with the keyboard, the
    // item with the focus and the popups that show.
    const auto keyboard = [this] {
        const QWindow* focused = QGuiApplication::focusWindow();
        const QQuickItem* item = window_->activeFocusItem();
        QStringList popups;
        for (const QObject* object : window_->findChildren<QObject*>()) {
            if (object->inherits("QQuickPopup") && object->property("visible").toBool()) {
                popups << QStringLiteral("%1 %2").arg(
                    QLatin1StringView(object->metaObject()->className()), object->objectName());
            }
        }
        return QStringLiteral("keys to %1, focus on %2 %3, popups: %4")
            .arg(focused == window_   ? QStringLiteral("the window")
                 : focused == nullptr ? QStringLiteral("no window")
                                      : QLatin1StringView(focused->metaObject()->className()),
                 item != nullptr ? QLatin1StringView(item->metaObject()->className())
                                 : QLatin1StringView("nothing"),
                 item != nullptr ? item->objectName() : QString(),
                 popups.isEmpty() ? QStringLiteral("none") : popups.join(QStringLiteral(", ")));
    };
    // A note of its own, typed once the wait for a second digit has ended.
    steps_.emplace_back([this, state, check] {
        state->commandPalette = window_->findChild<QObject*>(QStringLiteral("commandPalette"));
        check(state->commandPalette != nullptr, "the window has none");
        state->commanding =
            state->commandPalette != nullptr && score_->caretPage() >= 0 && editor_->caretFretted();
        if (!state->commanding) {
            return false;
        }
        score_->moveCaret(ScoreDocument::CaretMove::StringDown);
        score_->moveCaret(ScoreDocument::CaretMove::StringUp);
        score_->typeDigit(7);
        score_->moveCaret(ScoreDocument::CaretMove::StringDown);
        score_->moveCaret(ScoreDocument::CaretMove::StringUp);
        return true;
    });
    // Its command runs once it has closed: the step waits for the edit.
    const auto focusWaitStarted = std::make_shared<qint64>(-1);
    steps_.emplace_back([this, state, check, palmMuted, chosen, shows, anotherPopupShows, keyboard,
                         focusWaitStarted] {
        if (!state->commanding) {
            return false;
        }
        if (anotherPopupShows()) {
            again_ = true;
            return false;
        }
        if (!ensureWindowFocus(*focusWaitStarted)) {
            return false;
        }
        check(!palmMuted(), "the note typed is already palm muted");
        pressKey(Qt::Key_E, Qt::ControlModifier);
        if (!shows()) {
            // What would be typed into it must not go into the score.
            check(false, qPrintable(QStringLiteral("Ctrl+E did not open it (%1)").arg(keyboard())));
            state->commanding = false;
            return false;
        }
        check(state->commandPalette->property("commandCount").toInt() > 150,
              "it offers fewer commands than the window has");
        typeText(QStringLiteral("palm"));
        check(chosen() == QStringLiteral("symbol.palm-mute.on"), "palm did not find palm mute");
        pressKey(Qt::Key_Return);
        return true;
    });
    steps_.emplace_back([this, state, check, palmMuted, chosen, shows] {
        if (!state->commanding) {
            return false;
        }
        check(palmMuted() && score_->undoName() == ScoreDocument::tr("Change effect"),
              "Enter did not palm mute the caret's note");
        check(!state->commandPalette->property("opened").toBool(), "Enter did not close it");
        pressKey(Qt::Key_E, Qt::ControlModifier);
        check(shows() && chosen() == QStringLiteral("symbol.palm-mute.on"),
              "it did not open on the command used last");
        pressKey(Qt::Key_Return);
        return true;
    });
    steps_.emplace_back([this, state, check, palmMuted, chosen] {
        if (!state->commanding) {
            return false;
        }
        check(!palmMuted(), "Ctrl+E and Enter did not run the command used last again");
        state->commandMeasure = std::min(3, score_->measureCount());
        pressKey(Qt::Key_E, Qt::ControlModifier);
        typeText(QString::number(state->commandMeasure));
        check(chosen() == QStringLiteral("typed.measure"), "a number did not offer its measure");
        pressKey(Qt::Key_Return);
        // The caret moves without a layout: this waits a tick for the command.
        return true;
    });
    steps_.emplace_back([this, state, check, chosen] {
        if (!state->commanding) {
            return false;
        }
        const auto* audio = window_->findChild<AudioController*>();
        check(score_->caretMeasure() == state->commandMeasure - 1,
              "the number did not take the caret to its measure");
        check(audio != nullptr && std::abs(audio->position() -
                                           score_->measureStart(state->commandMeasure - 1)) < 1e-6,
              "the number did not take playback to its measure");
        pressKey(Qt::Key_E, Qt::ControlModifier);
        typeText(QStringLiteral("tempo 90"));
        check(audio != nullptr && !audio->playingSong(), "a space typed into it started playback");
        check(chosen() == QStringLiteral("typed.tempo"), "tempo 90 was not offered");
        pressKey(Qt::Key_Return);
        return true;
    });
    steps_.emplace_back([this, state, check, shows] {
        if (!state->commanding) {
            return false;
        }
        check(score_->caretTempo().value(QStringLiteral("bpm")).toInt() == 90,
              "tempo 90 did not set the tempo at the caret's measure");
        const QString undo = score_->undoName();
        pressKey(Qt::Key_E, Qt::ControlModifier);
        typeText(QStringLiteral("zqzqzq"));
        check(state->commandPalette->property("rowCount").toInt() == 0, "nonsense found commands");
        pressKey(Qt::Key_Escape);
        check(!state->commandPalette->property("opened").toBool() && score_->undoName() == undo,
              "Escape did not close it with nothing done");
        // Its keys open it again as it fades, and close it.
        pressKey(Qt::Key_E, Qt::ControlModifier);
        check(shows() && !state->commandPalette->property("leaving").toBool() &&
                  state->commandPalette->property("rowCount").toInt() > 0,
              "Ctrl+E did not open it again as it closed");
        pressKey(Qt::Key_E, Qt::ControlModifier);
        check(state->commandPalette->property("leaving").toBool(), "Ctrl+E did not close it");
        for (int i = 0; i < 6 && score_->modified() && score_->canUndo(); ++i) {
            score_->undo();
        }
        return true;
    });
    steps_.emplace_back([this, state, check] {
        if (!state->commanding) {
            return false;
        }
        check(!score_->modified(), "undoing what it did did not restore the song");
        return false;
    });
}

// A window the system does not present (behind another, covered, on a locked
// screen) gets no frames from Qt Quick's vsync-driven updates, though the steps
// wait for pages, lanes and popups to be drawn: a step that has waited a moment
// has a frame drawn here, synchronously, as a screenshot does. A window that is
// shown gets its frames as always and this does nothing.
void Startup::drawAFrameIfWaiting(qint64 since) {
    if (!options_.checking() || window_ == nullptr || since < 0) {
        return;
    }
    const qint64 now = clock_.elapsed();
    if (now - since < kDrawAfterMilliseconds ||
        (drawnAt_ >= 0 && now - drawnAt_ < kDrawEveryMilliseconds)) {
        return;
    }
    drawnAt_ = now;
    ++framesDrawn_;
    static_cast<void>(window_->grabWindow());
}

void Startup::tick() {
    // The panel closes again once the smoke test clicks the score; it must
    // have opened at some point.
    if (effectsPanel_ != nullptr && effectsPanel_->property("opened").toBool()) {
        effectsOpened_ = true;
    }
    if (options_.commands && !commandsOpened_ && window_ != nullptr) {
        const auto* palette = window_->findChild<QObject*>(QStringLiteral("commandPalette"));
        commandsOpened_ = palette != nullptr && palette->property("opened").toBool();
    }
    if (!options_.menu.isEmpty() && !menuOpened_ && window_ != nullptr) {
        const auto* menu = window_->findChild<QObject*>(options_.menu + QStringLiteral("Menu"));
        menuOpened_ = menu != nullptr && menu->property("visible").toBool();
    }
    // A popup the caret opened lies inside the view it belongs to, however
    // short the window is: the measure popup scrolls rather than leave it.
    if (window_ != nullptr && popupProblem_.isEmpty()) {
        for (const QString& name : {QStringLiteral("measurePopup"), QStringLiteral("chordPopup"),
                                    QStringLiteral("textPopup")}) {
            const auto* popup = window_->findChild<QObject*>(name);
            if (popup == nullptr || !popup->property("opened").toBool()) {
                continue;
            }
            const auto* view = popup->property("parent").value<QQuickItem*>();
            const double top = popup->property("y").toDouble();
            const double bottom = top + popup->property("height").toDouble();
            if (view != nullptr && (top < 0.0 || bottom > view->height() + 0.5)) {
                popupProblem_ = QStringLiteral("%1 (from %2 to %3) leaves its view, %4 high")
                                    .arg(name)
                                    .arg(top)
                                    .arg(bottom)
                                    .arg(view->height());
            }
        }
    }
    if (!options_.file.isEmpty() && score_ != nullptr &&
        score_->status() == ScoreDocument::Status::Error) {
        finish(false, score_->errorMessage());
        return;
    }
    if (!options_.file.isEmpty() && !openFailure_.isEmpty()) {
        finish(false, openFailure_);
        return;
    }
    if (waiting_) {
        // An edit that changes nothing drawn asks for no layout (ADR-0111).
        const bool noVisibleBands = ScorePage::paintingCount() == 0 &&
                                    !anyScorePage(window_->contentItem()) &&
                                    clock_.elapsed() - stepStarted_ > 150;
        const bool laidOut =
            score_ != nullptr && (score_->layoutWork().asked == layoutsAskedBefore_ ||
                                  (laidOut_ && (score_->pageCount() == 0 ||
                                                pagesUpdated() > paintsBefore_ || noVisibleBands)));
        const bool settled =
            laidOut && !score_->busy() && score_->status() == ScoreDocument::Status::Ready;
        if (!settled) {
            drawAFrameIfWaiting(stepStarted_);
            if (clock_.elapsed() - stepStarted_ > kStepTimeoutMilliseconds) {
                finish(false,
                       QStringLiteral("timed out waiting for layout at step %1 (layouts asked "
                                      "%2 of %3, laid out %4, busy %5, pages %6, painted "
                                      "%7 of %8 needed, bands painting %9)")
                           .arg(stepsRun_)
                           .arg(score_ != nullptr ? score_->layoutWork().asked : 0)
                           .arg(layoutsAskedBefore_)
                           .arg(laidOut_ ? 1 : 0)
                           .arg(score_ != nullptr && score_->busy() ? 1 : 0)
                           .arg(score_ != nullptr ? score_->pageCount() : 0)
                           .arg(pagesUpdated())
                           .arg(paintsBefore_ + 1)
                           .arg(ScorePage::paintingCount()));
            }
            return;
        }
        waiting_ = false;
        // Playback plays the song the pages show, once its layout is done:
        // an edit's sequence is built with it (ADR-0031).
        if (score_ != nullptr && score_->song() && editProblem_.isEmpty() &&
            (!score_->sequence() ||
             *score_->sequence() != audio::Sequence(*score_->song(), score_->practice()))) {
            editProblem_ = QStringLiteral("playback does not play the song the pages show");
        }
    }
    if (!queued_) {
        queued_ = true;
        queueSteps();
    }
    while (!steps_.empty()) {
        auto step = std::move(steps_.front());
        steps_.pop_front();
        laidOut_ = false;
        paintsBefore_ = pagesUpdated();
        layoutsAskedBefore_ = score_ != nullptr ? score_->layoutWork().asked : 0;
        if (againSince_ < 0) {
            ++stepsRun_;
            // Every control the window shows as the step starts has a name
            // and takes the keyboard (ADR-0235).
            if (options_.smokeTest && window_ != nullptr) {
                controls_.walk(window_->contentItem());
            }
        }
        const bool changed = step();
        if (!failure_.isEmpty()) {
            finish(false, failure_);
            return;
        }
        if (again_) {
            again_ = false;
            if (againSince_ < 0) {
                againSince_ = clock_.elapsed();
            } else {
                drawAFrameIfWaiting(againSince_);
            }
            if (clock_.elapsed() - againSince_ > kStepTimeoutMilliseconds) {
                finish(false, againWhy_.isEmpty()
                                  ? QStringLiteral("timed out retrying step %1").arg(stepsRun_)
                                  : QStringLiteral("timed out retrying step %1: %2")
                                        .arg(stepsRun_)
                                        .arg(againWhy_));
                return;
            }
            steps_.push_front(std::move(step));
            return;
        }
        againSince_ = -1;
        againWhy_.clear();
        if (changed) {
            waiting_ = true;
            stepStarted_ = clock_.elapsed();
            return;
        }
    }
    if (options_.play && !played_) {
        played_ = true;
        auto* audio = window_ != nullptr ? window_->findChild<AudioController*>() : nullptr;
        if (audio != nullptr && !audio->playing()) {
            audio->togglePlayback();
        }
    }
    if (!options_.checking()) {
        timer_.stop();
        return;
    }
    if (!options_.screenshot.isEmpty()) {
        // Let animations settle first, the note effects palette's too once
        // `--effects` opened it, and the menu `--menu` names.
        if (((effectsPanel_ != nullptr && !effectsOpened_) ||
             (!options_.menu.isEmpty() && !menuOpened_) ||
             (options_.commands && !commandsOpened_)) &&
            clock_.elapsed() - stepStarted_ < kStepTimeoutMilliseconds) {
            return;
        }
        if (settledAt_ < 0) {
            settledAt_ = clock_.elapsed();
        }
        if (clock_.elapsed() - settledAt_ < kSettleMilliseconds) {
            return;
        }
    }
    if (!editProblem_.isEmpty()) {
        finish(false, editProblem_);
        return;
    }
    // A window given another size lays its items out at that size once its
    // resize event comes, which a loaded machine can deliver after the last
    // step: the bars are measured then.
    if (const QQuickItem* content = window_->contentItem();
        content != nullptr && content->size() != QSizeF(window_->size()) &&
        clock_.elapsed() - stepStarted_ < kStepTimeoutMilliseconds) {
        return;
    }
    if (const QString overlap = overlappingBars(); !overlap.isEmpty()) {
        finish(false, overlap);
        return;
    }
    if (measureFirst()) {
        return;
    }
    // `--hold`: the window stays open with the check's timer stopped, so
    // that only the app's own work runs, then the check ends as usual. Over
    // its second half, once opening has settled, the app counts the wake-ups
    // of its event loop and the frames it shows.
    if (options_.hold && !held_) {
        held_ = true;
        timer_.stop();
        std::printf("hold: %g s\n", *options_.hold);
        std::fflush(stdout);
        const double counted = *options_.hold / 2.0;
        const int half = static_cast<int>(std::lround(counted * 1000.0));
        QTimer::singleShot(half, this, [this, counted, half] {
            auto* activity = new ActivityCount(window_);
            QTimer::singleShot(half, this, [this, activity, counted] {
                std::printf("held: %g s, %d wake-ups, %d frames\n", counted, activity->wakeUps(),
                            activity->frames());
                std::fflush(stdout);
                delete activity;
                timer_.start();
            });
        });
        return;
    }
    QString detail;
    if (score_ != nullptr && score_->pageCount() > 0) {
        std::printf("pages kept: %d\n", ScorePage::keptCount());
        detail = QStringLiteral("%1 pages, %2 painted, %3 layouts")
                     .arg(score_->pageCount())
                     .arg(ScorePage::paintCount())
                     .arg(layouts_);
    }
    if (const auto* audio = window_ != nullptr ? window_->findChild<AudioController*>() : nullptr;
        audio != nullptr) {
        if (const audio::BlockTiming timing = audio->blockTiming(); timing.count > 0) {
            std::printf("%s\n", audio::formatBlockTiming(timing).c_str());
            std::fflush(stdout);
        }
    }
    finish(true, detail);
    if (score_ != nullptr) {
        // What the edits asked of the workers and what they ran (ADR-0110),
        // after the outcome, which the checks read beside the lines before it.
        for (const auto& [name, work] : {std::pair{"layouts", score_->layoutWork()},
                                         std::pair{"sequences", score_->sequenceWork()}}) {
            std::printf("%s: %llu asked, %llu run, %llu skipped, %llu stale\n", name,
                        static_cast<unsigned long long>(work.asked),
                        static_cast<unsigned long long>(work.run),
                        static_cast<unsigned long long>(work.skipped),
                        static_cast<unsigned long long>(work.stale));
        }
        std::fflush(stdout);
    }
}

// A recording served on a fresh loopback port. No account or installed
// program is involved. The next request receives the streamed answer.
static QTcpServer* recordedTurn(QObject* parent) {
    auto* server = new QTcpServer(parent);
    if (!server->listen(QHostAddress::LocalHost)) {
        delete server;
        return nullptr;
    }
    QObject::connect(server, &QTcpServer::newConnection, server, [server] {
        auto* socket = server->nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(
            socket, &QTcpSocket::readyRead, socket,
            [socket, server, data = QByteArray()]() mutable {
                data += socket->readAll();
                if (data.size() > 1024 * 1024) {
                    socket->abort();
                    return;
                }
                const auto body = data.indexOf("\r\n\r\n");
                if (body < 0) {
                    return;
                }
                for (const auto& line : data.first(body).toLower().split('\n')) {
                    if (line.startsWith("content-length:") &&
                        data.size() < body + 4 + line.mid(15).trimmed().toInt()) {
                        return;
                    }
                }
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                              "Connection: close\r\n\r\n");
                if (data.mid(body).contains("\"tool_call_id\"")) {
                    server->close();
                    socket->write(
                        R"(data: {"choices":[{"delta":{"content":"Marked "}}]})"
                        "\n\n"
                        R"(data: {"choices":[{"delta":{"content":"the intro."},"finish_reason":"stop"}]})"
                        "\n\n");
                } else {
                    socket->write(
                        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"e","function":{"name":"edit","arguments":"{\"steps\":[\"section 0 Recorded intro\"]}"}}]},"finish_reason":"tool_calls"}]})"
                        "\n\n");
                }
                socket->write("data: [DONE]\n\n");
                socket->disconnectFromHost();
            });
    });
    return server;
}

bool Startup::measureChat() {
    const auto& mode = options_.chatCheck;
    auto* panel = window_->findChild<QQuickItem*>(QStringLiteral("chatPane"));
    auto* controller = window_->findChild<ChatController*>(QStringLiteral("chatController"));
    if (!chatClock_.isValid()) {
        if (panel || controller) {
            finish(false, QStringLiteral("the conversation was loaded before use"));
            return true;
        }
        chatClock_.start();
        if (mode != QStringLiteral("closed")) {
            if (!QMetaObject::invokeMethod(window_, "openChat", Q_ARG(QString, QString()))) {
                finish(false, QStringLiteral("could not open the conversation"));
            }
            return true;
        }
    }
    if (chatClock_.elapsed() > kStepTimeoutMilliseconds) {
        finish(false, QStringLiteral("timed out measuring the conversation"));
        return true;
    }
    if (mode != QStringLiteral("closed")) {
        if (!panel || !controller || !panel->isVisible() || panel->width() <= 0 ||
            panel->height() <= 0) {
            return true;
        }
        if (!chatSent_) {
            chatPanelMs_ = static_cast<double>(chatClock_.nsecsElapsed()) / 1e6;
        }
    }
    double turn = 0;
    if (mode == QStringLiteral("turn")) {
        if (!chatSent_) {
            if (!scratch_) {
                scratch_.emplace();
            }
            auto* server = recordedTurn(this);
            if (!server || !scratch_->isValid()) {
                finish(false, QStringLiteral("could not prepare the recorded conversation"));
                return true;
            }
            static_cast<ChatLog*>(controller->messages())
                ->isolate(scratch_->filePath(QStringLiteral("chat")));
            const QString url =
                QStringLiteral("http://127.0.0.1:%1/v1/chat/completions").arg(server->serverPort());
            controller->chooseServer(url, QStringLiteral("recording"), 32768, {});
            chatRevision_ = score_->editRevision();
            chatSent_ = true;
            chatClock_.restart();
            if (!controller->send(QStringLiteral("Mark the intro"))) {
                finish(false, QStringLiteral("could not start the recorded turn"));
            }
            return true;
        }
        if (!controller->ask().isEmpty()) {
            if (chatAnswered_ || !controller->repeatable() ||
                controller->ask() !=
                    QStringLiteral("edit\n{\"steps\":[\"section 0 Recorded intro\"]}")) {
                finish(false, QStringLiteral("unexpected permission in the recorded turn"));
                return true;
            }
            chatAnswered_ = true;
            const auto number = controller->requestNumber();
            controller->decide(number + 1, true, true);
            if (controller->requestNumber() != number) {
                finish(false, QStringLiteral("a stale approval changed the recorded turn"));
                return true;
            }
            controller->decide(number, true, false);
            return true;
        }
        if (controller->busy() || score_->busy()) {
            return true;
        }
        auto* messages = controller->messages();
        const auto last = messages->index(messages->rowCount() - 1, 0);
        const auto reply = messages->index(messages->rowCount() - 2, 0);
        if (!last.isValid() || controller->undoRow() != last.row() ||
            messages->data(last, ChatLog::Speaker).toString() != QStringLiteral("edit") ||
            !chatAnswered_ || !score_->editedSong() || score_->measureCount() == 0 ||
            score_->editedSong()->measureHeader(0).section != "Recorded intro" ||
            messages->data(reply, ChatLog::Body).toString() !=
                QStringLiteral("Marked the intro.")) {
            finish(false, QStringLiteral("the recorded turn did not complete"));
            return true;
        }
        turn = static_cast<double>(chatClock_.nsecsElapsed()) / 1e6;
        controller->undo();
        if (score_->editRevision() != chatRevision_) {
            finish(false, QStringLiteral("undo did not restore the recorded turn"));
            return true;
        }
    }
    std::printf("chat: %s, panel %.1f ms, turn %.1f ms\n", qPrintable(mode), chatPanelMs_, turn);
    std::fflush(stdout);
    chatDone_ = true;
    return false;
}

bool Startup::measureFirst() {
    if (!options_.chatCheck.isEmpty()) {
        if (!chatDone_ && measureChat()) {
            return true;
        }
        if (score_->busy()) {
            if (chatClock_.elapsed() > kStepTimeoutMilliseconds) {
                finish(false, QStringLiteral("timed out waiting for the recorded undo"));
            }
            return true;
        }
    }
    if (options_.stopAfter && !stopped_) {
        stopped_ = true;
        timer_.stop();
        QTimer::singleShot(
            static_cast<int>(std::lround(*options_.stopAfter * 1000.0)), this, [this] {
                auto* audio = window_ != nullptr ? window_->findChild<AudioController*>() : nullptr;
                if (audio != nullptr && audio->playingSong()) {
                    audio->togglePlayback();
                }
                timer_.start();
            });
        return true;
    }
    if (options_.typeNotes > 0 && !typed_) {
        typed_ = true;
        timer_.stop();
        auto* keys =
            new KeyTimes(window_, songs_ != nullptr ? songs_->current() : score_.data(),
                         options_.typeNotes, kNotePaceMilliseconds, [this](const QString& line) {
                             std::printf("%s\n", qPrintable(line));
                             std::fflush(stdout);
                             timer_.start();
                         });
        keys->start();
        return true;
    }
    if (options_.cycles > 0 && !cycled_) {
        cycled_ = true;
        timer_.stop();
        auto* cycles = new UseCycles(window_, songs_, options_.cycleFiles, options_.cycles,
                                     [this](bool ok, const QString& detail) {
                                         if (!ok) {
                                             finish(false, detail);
                                             return;
                                         }
                                         std::printf("cycles: %s\n", qPrintable(detail));
                                         std::fflush(stdout);
                                         timer_.start();
                                     });
        cycles->start();
        return true;
    }
    if (options_.minimised && !minimised_ && window_ != nullptr) {
        minimised_ = true;
        window_->showMinimized();
    }
    return false;
}

// Nothing may cover the score where the pointer goes, as a popup open at the
// caret or a menu can: they close first. False while one was still there, and
// the step runs again once it is gone.
bool Startup::uncoverScore() {
    QStringList covering{QStringLiteral("measurePopup"), QStringLiteral("chordPopup"),
                         QStringLiteral("textPopup"), QStringLiteral("lyricSheet")};
    for (const QString& menu : menuNames()) {
        covering.append(menu + QStringLiteral("Menu"));
    }
    for (const QString& name : covering) {
        if (auto* popup = window_->findChild<QObject*>(name);
            popup != nullptr && popup->property("visible").toBool()) {
            QMetaObject::invokeMethod(popup, "close");
            again_ = true;
            return false;
        }
    }
    // Nor may a notice: in a short window it lies over the foot of the score.
    if (auto* toast = window_->findChild<QQuickItem*>(QStringLiteral("toast"));
        toast != nullptr && toast->isVisible()) {
        toast->setProperty("shown", false);
        again_ = true;
        return false;
    }
    return true;
}

ScenarioCheck Startup::scenario(QString name, Report report) {
    return {report == Report::Now ? &failure_ : &editProblem_, std::move(name), &stepsRun_};
}

bool Startup::settle(qint64& since, qint64 milliseconds) {
    if (since < 0) {
        since = clock_.elapsed();
    }
    if (clock_.elapsed() - since < milliseconds) {
        again_ = true;
        return false;
    }
    return true;
}

bool Startup::ensureWindowFocus(qint64& waitStarted) {
    if (window_ == nullptr || QGuiApplication::focusWindow() == window_) {
        return true;
    }
    window_->requestActivate();
    return settle(waitStarted, 1000);
}

// Clicks in the middle of the playback cursor, as a user would on the score:
// playback must move to where ScoreDocument::secondsAt puts that point, which
// checks that the cursor is drawn where the pages say and that the click is
// read back in the same coordinates.
void Startup::clickCursor() {
    auto* audio = window_->findChild<AudioController*>();
    auto* playhead = window_->findChild<QQuickItem*>(QStringLiteral("playhead"));
    if (audio == nullptr || playhead == nullptr || !playhead->isVisible()) {
        failure_ = QStringLiteral("no playback cursor");
        return;
    }
    if (!uncoverScore()) {
        return;
    }
    const QVariantMap cursor = score_->cursorAt(audio->position());
    const double expected = score_->secondsAt(
        cursor.value(QStringLiteral("page")).toInt(), cursor.value(QStringLiteral("x")).toDouble(),
        cursor.value(QStringLiteral("y")).toDouble() +
            cursor.value(QStringLiteral("height")).toDouble() / 2.0);
    const QPointF at = playhead->mapToScene(QPointF(playhead->width() / 2, playhead->height() / 2));
    // The view scrolls after the cursor when it stands out of sight, as in a
    // short window: the click waits until the view has stopped moving and the
    // cursor has stood in one place for two ticks.
    const auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    if (view == nullptr || view->property("settling").toBool() || !cursorRest_ ||
        *cursorRest_ != at) {
        cursorRest_ = at;
        again_ = true;
        return;
    }
    for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, at, at, window_->mapToGlobal(at), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(window_, &event);
    }
    if (expected < 0.0 || std::abs(audio->position() - expected) > 1e-6) {
        // What lay under the click, to tell a covered cursor from a misplaced one.
        QStringList under;
        QPointF point = at;
        for (QQuickItem* item = window_->contentItem(); item != nullptr;) {
            QQuickItem* child = item->childAt(point.x(), point.y());
            if (child == nullptr) {
                break;
            }
            point = item->mapToItem(child, point);
            under.append(child->objectName().isEmpty()
                             ? QString::fromLatin1(child->metaObject()->className())
                             : child->objectName());
            item = child;
        }
        failure_ = QStringLiteral("a click on the cursor at %1, %2 moved playback to %3 s, not "
                                  "%4 s; under it: %5")
                       .arg(at.x())
                       .arg(at.y())
                       .arg(audio->position())
                       .arg(expected)
                       .arg(under.join(QStringLiteral(" > ")));
        return;
    }
    // The transport reads the measure playing there, from 1, and the song
    // string carries it.
    const QString playing = QString::number(score_->measureAt(audio->position()) + 1);
    const auto* readout = window_->findChild<QQuickItem*>(QStringLiteral("measureReadout"));
    const auto* string = window_->findChild<QQuickItem*>(QStringLiteral("songString"));
    if (readout == nullptr || readout->property("value").toString() != playing) {
        failure_ = QStringLiteral("the transport does not read measure %1").arg(playing);
    } else if (string == nullptr || string->property("marker").toString() != playing) {
        failure_ = QStringLiteral("the song string does not carry measure %1").arg(playing);
    } else {
        // It has a tick where the measures start, every one or one in so
        // many, and a taller one where the caret's measure does.
        const int starts = static_cast<int>(score_->measureStarts().size());
        const int step = string->property("tickStep").toInt();
        const double caret = score_->measureStart(score_->caretMeasure());
        if (starts == 0 || step < 1 ||
            string->property("tickCount").toInt() != (starts - 1) / step) {
            failure_ = QStringLiteral("the song string has %1 ticks for %2 measures played")
                           .arg(string->property("tickCount").toInt())
                           .arg(starts);
        } else if (std::abs(string->property("caretSeconds").toDouble() - caret) > 1e-9) {
            failure_ = QStringLiteral("the song string does not mark the caret's measure");
        }
    }
}

// The SoundFont given with `--soundfont` opens on a worker; once it has, the
// window plays through it and prints its name: the window was given the sound
// the command line names. A file that does not open, and the built-in
// synthesizer coming back, are AudioController's, checked in
// tests/app/test_sound_files.cpp (ADR-0181).
void Startup::queueSoundFont() {
    const auto check = scenario(QStringLiteral("SoundFont"));
    steps_.emplace_back([this, check] {
        auto* audio = window_->findChild<AudioController*>();
        if (audio == nullptr || audio->loadingSoundFont()) {
            again_ = true;
            return false;
        }
        std::printf("sound: %s\n", qPrintable(audio->soundFontName()));
        check(audio->soundFont() == options_.soundFont && audio->errorMessage().isEmpty(),
              QStringLiteral("%1 did not open: %2").arg(options_.soundFont, audio->errorMessage()));
        audio->useBuiltinSound();
        return false;
    });
}

// The SFZ instruments given with `--guitar-sfz` and `--bass-sfz` open on a
// worker; once they have, the window prints the sound of each track: the
// window was given the instruments the command line names. A file that is no
// instrument, taking an instrument away and the built-in synthesizer coming
// back are AudioController's, checked in tests/app/test_sound_files.cpp
// (ADR-0181).
void Startup::queueSfz() {
    const auto check = scenario(QStringLiteral("SFZ"));
    steps_.emplace_back([this, check] {
        auto* audio = window_->findChild<AudioController*>();
        if (audio == nullptr || audio->loadingSoundFont()) {
            again_ = true;
            return false;
        }
        QStringList sounds;
        for (int track = 0; track < score_->trackNames().size(); ++track) {
            sounds << audio->trackSound(track);
        }
        const auto orNone = [](const QString& name) {
            return name.isEmpty() ? QStringLiteral("none") : name;
        };
        std::printf("sfz: guitars %s, basses %s\nsounds: %s\n",
                    qPrintable(orNone(audio->guitarSfzName())),
                    qPrintable(orNone(audio->bassSfzName())),
                    qPrintable(sounds.join(QStringLiteral(", "))));
        check(audio->guitarSfz() == options_.guitarSfz && audio->bassSfz() == options_.bassSfz &&
                  audio->errorMessage().isEmpty(),
              QStringLiteral("the instruments did not open: %1").arg(audio->errorMessage()));
        audio->useBuiltinSound();
        return false;
    });
}

// The view holds still while the layout changes: on a new song whose first
// page is full, the caret's staff in a system down that page stays at its
// height on screen while an edit makes the first system taller and while
// undo takes that back. A measure inserted after the caret's, which takes
// the caret on to the next system, shows it there, as the keys reveal it.
void Startup::queueHoldStill() {
    struct State {
        double heldY = 0.0;      ///< the caret's height on screen before an edit
        double heldTop = 0.0;    ///< its staff's, in staff spaces down the pages
        double heldScroll = 0.0; ///< the view's scroll position before an edit
        double heldZoom = 0.0;   ///< and its zoom
        QString heldBy;          ///< what the document last held still, if anything
        int heldMeasure = 0;     ///< the caret's measure before an edit
        int insertions = 0;      ///< measures inserted to take the caret on
    };
    const auto state = std::make_shared<State>();
    const auto view = [this] {
        return window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    };
    // The caret's bottom on screen, in the view's pixels.
    const auto screenY = [view] {
        QPointF point(0.0, -1.0);
        QMetaObject::invokeMethod(view(), "caretPoint", Q_RETURN_ARG(QPointF, point));
        return point.y();
    };
    // The caret's staff, in staff spaces from the top of the first page.
    const auto staffTop = [this] {
        const int page = score_->caretPage();
        const QList<qreal> tops = score_->pageTops();
        return page >= 0 && page < tops.size() ? tops[page] + score_->caretRect().y() : -1.0;
    };
    // How far the pages are scrolled, in the view's pixels.
    const auto scroll = [view] {
        const auto* pages = view()->findChild<QQuickItem*>(QStringLiteral("pages"));
        return pages != nullptr ? pages->property("contentY").toDouble() : -1.0;
    };
    // What a failure shows of the view, to tell why the caret moved.
    const auto scene = [state, view, screenY, scroll] {
        return QStringLiteral(
                   "the caret at %1 px of %2 by %3, scrolled from %4 to %5 px, zoom from "
                   "%6 to %7, held %8, a reveal pending: %9")
            .arg(screenY())
            .arg(view()->height())
            .arg(view()->width())
            .arg(state->heldScroll)
            .arg(scroll())
            .arg(state->heldZoom)
            .arg(view()->property("shownZoom").toDouble())
            .arg(state->heldBy)
            .arg(view()->property("revealPending").toBool());
    };
    const auto problem = [this](const QString& what) {
        if (editProblem_.isEmpty()) {
            editProblem_ = what;
        }
    };
    steps_.emplace_back([this, state] {
        score_->newSong(QStringLiteral("electric-guitar"));
        connect(score_, &ScoreDocument::caretHeld, score_, [state](double spaces, int pages) {
            state->heldBy = QStringLiteral("%1 staff spaces and %2 pages").arg(spaces).arg(pages);
        });
        return true;
    });
    steps_.emplace_back([this] {
        score_->setMeasureCount(150);
        return true;
    });
    // The caret at the start of the fourth system of the first page, in view.
    steps_.emplace_back([this, view] {
        const auto first = score_->page(0);
        if (!first || first->systems.size() < 5 || score_->pageCount() < 2) {
            failure_ = QStringLiteral("the new song does not fill its first page: %1 systems on "
                                      "it, %2 pages")
                           .arg(first ? static_cast<qsizetype>(first->systems.size()) : 0)
                           .arg(score_->pageCount());
            return false;
        }
        const auto target = static_cast<int>(first->systems[3].firstMeasure);
        for (int i = 0; i < 150 && score_->caretMeasure() > target; ++i) {
            score_->moveCaret(ScoreDocument::CaretMove::PreviousMeasure);
        }
        for (int i = 0; i < 150 && score_->caretMeasure() < target; ++i) {
            score_->moveCaret(ScoreDocument::CaretMove::NextMeasure);
        }
        QMetaObject::invokeMethod(view(), "reveal");
        return false;
    });
    // A section mark makes the first system taller.
    steps_.emplace_back([this, state, view, screenY, staffTop, scroll] {
        if (view()->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        // The caret well inside the view first: a window that got shorter
        // since the reveal can leave it under the bottom edge, where the view
        // does not hold it and the reveal still pending scrolls to it.
        const double height = view()->height();
        if (const double y = screenY(); y > height - 120.0 && height > 240.0) {
            auto* pages = view()->findChild<QQuickItem*>(QStringLiteral("pages"));
            pages->setProperty("contentY", scroll() + y - (height / 2.0));
            again_ = true;
            return false;
        }
        state->heldY = screenY();
        state->heldTop = staffTop();
        state->heldScroll = scroll();
        state->heldZoom = view()->property("shownZoom").toDouble();
        state->heldBy = QStringLiteral("nothing");
        score_->setSection(0, QStringLiteral("Intro"));
        return true;
    });
    steps_.emplace_back([this, state, view, screenY, staffTop, scroll, scene, problem] {
        if (view()->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        std::printf("hold still: the staff moved %.2f staff spaces, the caret %.2f px\n",
                    staffTop() - state->heldTop, screenY() - state->heldY);
        if (std::abs(staffTop() - state->heldTop) < 1.0) {
            problem(QStringLiteral("the section moved the staff below it only %1 staff spaces")
                        .arg(staffTop() - state->heldTop));
        } else if (std::abs(screenY() - state->heldY) > 1.0) {
            problem(QStringLiteral("the caret moved %1 px on screen as a system above it grew (%2)")
                        .arg(screenY() - state->heldY)
                        .arg(scene()));
        }
        state->heldScroll = scroll();
        state->heldZoom = view()->property("shownZoom").toDouble();
        state->heldBy = QStringLiteral("nothing");
        score_->undo();
        return true;
    });
    steps_.emplace_back([this, state, view, screenY, scene, problem] {
        if (view()->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        if (std::abs(screenY() - state->heldY) > 1.0) {
            problem(
                QStringLiteral("the caret moved %1 px on screen as undo took the section back (%2)")
                    .arg(screenY() - state->heldY)
                    .arg(scene()));
        }
        return false;
    });
    // Saving the new song, scrolled down its first pages, gives it its file
    // and leaves the view where it was: only a song opened or made goes to
    // its top.
    steps_.emplace_back([this, state, view, scroll] {
        if (view()->property("settling").toBool() || score_->busy()) {
            again_ = true;
            return false;
        }
        auto* pages = view()->findChild<QQuickItem*>(QStringLiteral("pages"));
        const double top =
            pages->property("originY").toDouble() - pages->property("topMargin").toDouble();
        if (scroll() < top + 100.0) {
            pages->setProperty("contentY", top + 200.0);
            again_ = true;
            return false;
        }
        if (!scratch_) {
            scratch_.emplace();
        }
        state->heldScroll = scroll();
        state->heldZoom = view()->property("shownZoom").toDouble();
        saved_.reset();
        score_->save(QUrl::fromLocalFile(scratch_->filePath(QStringLiteral("held.ghost"))));
        return false;
    });
    steps_.emplace_back([this, state, view, scroll, problem] {
        if (!saved_ || view()->property("settling").toBool() || score_->busy()) {
            again_ = true;
            return false;
        }
        if (!*saved_ || score_->source().fileName() != QStringLiteral("held.ghost")) {
            problem(QStringLiteral("the new song was not saved to its file"));
        } else if (std::abs(scroll() - state->heldScroll) > 1.0 ||
                   std::abs(view()->property("shownZoom").toDouble() - state->heldZoom) > 1e-9) {
            problem(QStringLiteral("saving the new song moved the view from %1 to %2 px, zoom "
                                   "from %3 to %4")
                        .arg(state->heldScroll)
                        .arg(scroll())
                        .arg(state->heldZoom)
                        .arg(view()->property("shownZoom").toDouble()));
        }
        return false;
    });
    // A measure inserted after the last of the caret's system, the caret in
    // it, until the caret goes on to another system: it is shown there, as the
    // keys show it, instead of held where it was.
    steps_.emplace_back([this, state, view, screenY, problem] {
        if (view()->property("settling").toBool() || score_->busy()) {
            again_ = true;
            return false;
        }
        // The system holding `measure` on the pages shown: its page and its
        // first measure, or -1.
        const auto systemOf = [this](int measure) {
            for (int p = 0; p < score_->pageCount(); ++p) {
                for (const notation::SystemBox& box : score_->page(p)->systems) {
                    const auto first = static_cast<int>(box.firstMeasure);
                    if (measure >= first && measure < first + static_cast<int>(box.measureCount)) {
                        return std::pair{p, first};
                    }
                }
            }
            return std::pair{-1, -1};
        };
        if (state->heldMeasure > 0 && score_->caretMeasure() == state->heldMeasure &&
            systemOf(state->heldMeasure) != systemOf(state->heldMeasure - 1)) {
            const double y = screenY();
            if (y < 0.0 || y > view()->height()) {
                problem(QStringLiteral("the caret on another system is out of view, at %1 px of %2")
                            .arg(y)
                            .arg(view()->height()));
            }
            return false;
        }
        if (++state->insertions > 12) {
            problem(QStringLiteral("inserted measures never took the caret to another system"));
            return false;
        }
        const auto [page, first] = systemOf(score_->caretMeasure());
        int last = first;
        while (systemOf(last + 1) == std::pair{page, first}) {
            ++last;
        }
        for (int i = 0; i < 150 && score_->caretMeasure() < last; ++i) {
            score_->moveCaret(ScoreDocument::CaretMove::NextMeasure);
        }
        state->heldMeasure = score_->caretMeasure() + 1;
        score_->insertMeasure(true);
        QMetaObject::invokeMethod(view(), "reveal");
        again_ = true;
        return false;
    });
}

// Following playback (ADR-0170), in a new song several pages long: playback is
// moved every tick as it moves while it plays. The view must bring the
// cursor's system in while the cursor goes on moving and hold still once
// scrolled by hand with the wheel, in the cursor's system. The pause after a
// scroll by hand, following turned off and on, and the shade of the measure
// playing are checked through ScoreView in
// tests/app/test_score_view_viewport.cpp (ADR-0463).
void Startup::queueFollow() {
    struct State {
        double followSeconds = 0.0; ///< where `--follow` moved playback to
        int followTicks = 0;        ///< ticks it has moved playback since
        double followScroll = 0.0;  ///< the view's scroll once scrolled by hand
    };
    const auto state = std::make_shared<State>();
    const auto view = [this] {
        return window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    };
    const auto pages = [view] {
        return view()->findChild<QQuickItem*>(QStringLiteral("pages"));
    };
    const auto audio = [this] {
        return window_->findChild<AudioController*>();
    };
    // Where the playback cursor is in the view, in its pixels; empty when hidden.
    const auto cursor = [this, view]() -> QRectF {
        auto* playhead = window_->findChild<QQuickItem*>(QStringLiteral("playhead"));
        if (playhead == nullptr || !playhead->isVisible()) {
            return {};
        }
        return playhead->mapRectToItem(view(),
                                       QRectF(0.0, 0.0, playhead->width(), playhead->height()));
    };
    const auto inView = [view, cursor] {
        const QRectF at = cursor();
        return !at.isEmpty() && at.top() >= 0.0 && at.bottom() <= view()->height();
    };
    const auto scene = [view, pages, cursor] {
        const QRectF at = cursor();
        return QStringLiteral("the cursor from %1 to %2 px in a view %3 px high, scrolled to %4")
            .arg(at.top())
            .arg(at.bottom())
            .arg(view()->height())
            .arg(pages()->property("contentY").toDouble());
    };
    const auto seek = [audio](double seconds) {
        if (auto* controller = audio(); controller != nullptr) {
            controller->seek(seconds);
        }
    };
    // The first measure of system `system` of page `page`, from 0; -1 when
    // there is none.
    const auto measureOf = [this](int page, std::size_t system) {
        const auto list = score_->page(page);
        return list && list->systems.size() > system
                   ? static_cast<int>(list->systems[system].firstMeasure)
                   : -1;
    };
    steps_.emplace_back([this] {
        score_->newSong(QStringLiteral("electric-guitar"));
        return true;
    });
    steps_.emplace_back([this] {
        score_->setMeasureCount(300);
        return true;
    });
    // Playback moves to the second system of the second page, out of view.
    steps_.emplace_back([this, state, view, measureOf, seek] {
        if (view()->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        const int measure = measureOf(1, 1);
        if (measure < 0 || measureOf(1, 2) < 0 || score_->pageCount() < 3) {
            failure_ = QStringLiteral("the new song has %1 pages").arg(score_->pageCount());
            return false;
        }
        state->followSeconds = score_->measureStart(measure);
        state->followTicks = 0;
        seek(state->followSeconds);
        return false;
    });
    // It goes on moving every tick, as it does while playing, a little longer
    // than the view takes to scroll: the cursor's system must be in view by then.
    steps_.emplace_back([this, state, inView, scene, seek] {
        if (++state->followTicks < 40) {
            seek(state->followSeconds + state->followTicks * 0.01);
            again_ = true;
            return false;
        }
        if (!inView()) {
            failure_ = QStringLiteral("the view did not follow playback: %1").arg(scene());
            return false;
        }
        std::printf("follow: in view after %d ticks\n", state->followTicks);
        return false;
    });
    // Scrolled by hand with the wheel, up and away from the cursor.
    steps_.emplace_back([this, view] {
        const QPointF at = view()->mapToScene(QPointF(view()->width() / 2, view()->height() / 2));
        QWheelEvent wheel(at, window_->mapToGlobal(at), QPoint(), QPoint(0, 1200), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window_, &wheel);
        return false;
    });
    steps_.emplace_back([this, state, view, pages, inView, scene] {
        if (pages()->property("moving").toBool() || view()->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        if (!view()->property("heldByHand").toBool()) {
            failure_ = QStringLiteral("the wheel did not count as a scroll by hand");
        } else if (inView()) {
            failure_ = QStringLiteral("the wheel left the cursor in view: %1").arg(scene());
        }
        state->followScroll = pages()->property("contentY").toDouble();
        state->followTicks = 0;
        return false;
    });
    // Playback goes on in the same system: the view stays where the hand left it.
    steps_.emplace_back([this, state, pages, seek] {
        if (++state->followTicks < 15) {
            seek(state->followSeconds + 0.5 + state->followTicks * 0.01);
            again_ = true;
            return false;
        }
        const double scrolled = pages()->property("contentY").toDouble();
        if (std::abs(scrolled - state->followScroll) > 0.5) {
            failure_ = QStringLiteral("the view went from %1 to %2 px after a scroll by hand, "
                                      "with the cursor in the same system")
                           .arg(state->followScroll)
                           .arg(scrolled);
        }
        return false;
    });
    // Ctrl + wheel zooms wherever the view is scrolled: in the middle of the
    // song, where the pages could scroll either way, and not only at its top
    // or bottom. Zoomed in and back out, the view is left at its zoom.
    steps_.emplace_back([this, view, pages] {
        QQuickItem* list = pages();
        const double top =
            list->property("originY").toDouble() - list->property("topMargin").toDouble();
        const double bottom = list->property("originY").toDouble() +
                              list->property("contentHeight").toDouble() +
                              list->property("bottomMargin").toDouble() - list->height();
        if (bottom - top < list->height()) {
            failure_ = QStringLiteral("the song scrolls %1 px, too little to zoom in its middle")
                           .arg(bottom - top);
            return false;
        }
        list->setProperty("contentY", (top + bottom) / 2.0);
        const QString fit = view()->property("fit").toString();
        const QPointF at = view()->mapToScene(QPointF(view()->width() / 2, view()->height() / 2));
        // Each turn of the wheel at its own time, as a mouse sends them: a
        // Flickable lets go of a turn that comes at the time of the last.
        auto wheel = [this, at, turns = quint64{0}](int delta) mutable {
            QWheelEvent event(at, window_->mapToGlobal(at), QPoint(), QPoint(0, delta),
                              Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            event.setTimestamp(static_cast<quint64>(clock_.elapsed()) + ++turns);
            QCoreApplication::sendEvent(window_, &event);
        };
        const double before = view()->property("zoom").toDouble();
        wheel(120);
        const double zoomed = view()->property("zoom").toDouble();
        if (std::abs(zoomed - before * std::pow(1.0015, 120)) > 1e-6) {
            failure_ = QStringLiteral("Ctrl + wheel in the middle of the song took the zoom from "
                                      "%1 % to %2 %; the pages scrolled to %3 px instead")
                           .arg(before * 100.0)
                           .arg(zoomed * 100.0)
                           .arg(list->property("contentY").toDouble());
        }
        wheel(-120);
        view()->setProperty("fit", fit);
        return false;
    });
    queueLoopOnScore();
}

void Startup::queueLoopOnScore() {
    const auto view = [this] {
        return window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    };
    const auto audio = [this] {
        return window_->findChild<AudioController*>();
    };
    // The loop's bands the pages show, in staff spaces, and those its measures
    // span on the pages: a system at a time, top to bottom.
    const auto byPlace = [](QList<QRectF>& spans) {
        std::ranges::sort(spans, [](const QRectF& a, const QRectF& b) {
            return std::pair(a.y(), a.x()) < std::pair(b.y(), b.x());
        });
        return spans;
    };
    const auto shown = [view, byPlace] {
        QList<QQuickItem*> bands;
        shownItems(view(), QLatin1StringView("loopSpan"), bands);
        QList<QRectF> spans;
        // Over which measures: the row they show in is over the system.
        for (const QQuickItem* band : bands) {
            const QRectF span = band->property("span").toRectF();
            spans.append(QRectF(span.x(), 0.0, span.width(), 0.0));
        }
        return byPlace(spans);
    };
    const auto spanned = [this, byPlace](int first, int last) {
        QList<QRectF> spans;
        for (int page = 0; page < score_->pageCount(); ++page) {
            for (const QVariant& each : score_->measureSpans(page, first, last)) {
                const QRectF span = each.toRectF();
                spans.append(QRectF(span.x(), 0.0, span.width(), 0.0));
            }
        }
        return byPlace(spans);
    };
    // A at the third measure: a band over it. The view follows playback to it:
    // the scroll by hand before, whose pause is not waited for here, holds
    // nothing off.
    steps_.emplace_back([this, view, audio] {
        QMetaObject::invokeMethod(view(), "followAgain");
        audio()->seek(score_->measureStart(2));
        audio()->markLoop();
        return false;
    });
    steps_.emplace_back([this, view, shown, spanned] {
        if (view()->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        if (shown().isEmpty() || shown() != spanned(2, 2)) {
            failure_ = QStringLiteral("A at measure 3 shows %1 loop bands").arg(shown().size());
        }
        return false;
    });
    // B at the start of the seventh: a band over the third to the sixth.
    steps_.emplace_back([this, audio] {
        audio()->seek(score_->measureStart(6));
        audio()->markLoop();
        return false;
    });
    steps_.emplace_back([this, view, audio, shown, spanned] {
        if (view()->property("settling").toBool()) {
            again_ = true;
            return false;
        }
        const QList<QRectF> bands = shown();
        if (!audio()->looping() || bands.isEmpty() || bands != spanned(2, 5)) {
            failure_ = QStringLiteral("the loop of measures 3 to 6 shows %1 bands, not the %2 "
                                      "over the systems its measures span")
                           .arg(bands.size())
                           .arg(spanned(2, 5).size());
            return false;
        }
        std::printf("loop: measures 3 to 6, %lld %s\n", static_cast<long long>(bands.size()),
                    bands.size() == 1 ? "band" : "bands");
        audio()->markLoop(); // a third time ends it
        return false;
    });
    steps_.emplace_back([this, shown] {
        if (!shown().isEmpty()) {
            failure_ = QStringLiteral("the loop's band stays after the loop ended");
        }
        return false;
    });
}

// A click on the score while playback is stopped puts the caret there and
// playback with it (ADR-0170): the cursor hides, since the caret marks the
// place, and the caret's measure is shaded across its system. The arrow keys
// move playback with the caret too. What the view does with a touch, an edit
// or playback moved by the transport is checked through ScoreView in
// tests/app/test_score_view_viewport.cpp (ADR-0463); here only the click and
// the key reach it through the window.
void Startup::queueParking() {
    const auto view = [this] {
        return window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    };
    // The shaded measure, from the shade drawn on its page: its box in staff
    // spaces, or an empty one when no shade shows or several do.
    const auto shade = [view] {
        QList<QQuickItem*> shades;
        shownItems(view(), QLatin1StringView("measureShade"), shades);
        return shades.size() == 1 ? shades.front()->property("box").toRectF() : QRectF();
    };
    const auto check = [this, view, shade](const char* after) {
        const QRectF expected = score_->measureBox(score_->caretPage(), score_->caretMeasure());
        if (view()->property("cursorShown").toBool()) {
            failure_ = QStringLiteral("the playback cursor shows after %1 with playback stopped")
                           .arg(QLatin1StringView(after));
        } else if (expected.isEmpty() || shade() != expected) {
            failure_ = QStringLiteral("after %1 the shade is at %2, %3, %4 by %5, not on the "
                                      "caret's measure %6")
                           .arg(QLatin1StringView(after))
                           .arg(shade().x())
                           .arg(shade().y())
                           .arg(shade().width())
                           .arg(shade().height())
                           .arg(score_->caretMeasure() + 1);
        }
    };
    steps_.emplace_back([this, check] {
        check("a click on the score");
        pressKey(Qt::Key_Right);
        return false;
    });
    steps_.emplace_back([this, check] {
        check("the right arrow");
        const QRectF caret = score_->caretRect();
        const double expected =
            score_->secondsAt(score_->caretPage(), caret.center().x(), caret.center().y());
        const auto* audio = window_->findChild<AudioController*>();
        if (failure_.isEmpty() &&
            (audio == nullptr || expected < 0.0 || std::abs(audio->position() - expected) > 1e-6)) {
            failure_ = QStringLiteral("the right arrow left playback at %1 s, not at the caret's "
                                      "beat, %2 s")
                           .arg(audio != nullptr ? audio->position() : -1.0)
                           .arg(expected);
        }
        return false;
    });
}

// Playback moved by the transport, here by the A-B loop's marks, shows its
// cursor; an edit made while playback is stopped hides it, since the caret
// marks the place while the score is worked on (ADR-0173). What an edit does
// to playback's place and to the loop is checked in
// tests/app/test_audio_controller.cpp (ADR-0181).
void Startup::queueCursorAfterEdit() {
    const auto check = scenario(QStringLiteral("playback cursor"));
    const auto cursorShown = [this] {
        const auto* view = window_->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        return view != nullptr && view->property("cursorShown").toBool();
    };
    steps_.emplace_back([this] {
        if (auto* audio = window_->findChild<AudioController*>()) {
            const double quarter = score_->duration() / 4.0;
            audio->seek(quarter);
            audio->markLoop();
            audio->seek(2.0 * quarter);
            audio->markLoop();
        }
        return false;
    });
    steps_.emplace_back([this, check, cursorShown] {
        check(cursorShown(), "it does not show before an edit");
        score_->addTrack(QStringLiteral("electric-bass"));
        return true;
    });
    steps_.emplace_back([this, check, cursorShown] {
        check(!cursorShown(), "it shows after an edit with playback stopped");
        score_->undo();
        return true;
    });
}

// The groups of the command bar (the menus, the file tools, the transport, its
// readings, the practice controls and the palette's button) and those of the
// tool row (the entry tools, the track picker and
// the view switch) must each lie inside the window, beside the others of their
// bar, however narrow the window is.
QString Startup::overlappingBars() const {
    const auto crowded = [this](const QStringList& names) -> QString {
        QList<std::pair<QString, QRectF>> shown;
        for (const QString& name : names) {
            auto* item = window_->findChild<QQuickItem*>(name);
            if (item == nullptr) {
                return QStringLiteral("the window has no %1").arg(name);
            }
            // Measured as laid out: a bar that has just changed is arranged
            // with the next frame.
            if (QQuickItem* bar = item->parentItem()) {
                bar->ensurePolished();
            }
            if (!item->isVisible() || item->width() <= 0.0) {
                continue;
            }
            const QRectF rect =
                item->mapRectToScene(QRectF(0.0, 0.0, item->width(), item->height()));
            if (rect.left() < -0.5 || rect.right() > window_->width() + 0.5) {
                return QStringLiteral("%1 (from %2 to %3) leaves the window (%4 wide)")
                    .arg(name)
                    .arg(rect.left())
                    .arg(rect.right())
                    .arg(window_->width());
            }
            for (const auto& [other, otherRect] : shown) {
                if (rect.intersects(otherRect)) {
                    return QStringLiteral("%1 (from %2 to %3) overlaps %4 (from %5 to %6)")
                        .arg(name)
                        .arg(rect.left())
                        .arg(rect.right())
                        .arg(other)
                        .arg(otherRect.left())
                        .arg(otherRect.right());
                }
            }
            shown.emplace_back(name, rect);
        }
        return {};
    };
    if (const QString problem =
            crowded({QStringLiteral("menus"), QStringLiteral("fileTools"),
                     QStringLiteral("transport"), QStringLiteral("readings"),
                     QStringLiteral("practiceTools"), QStringLiteral("panelTools")});
        !problem.isEmpty()) {
        return problem;
    }
    const auto* transport = window_->findChild<QQuickItem*>(QStringLiteral("transport"));
    if (transport != nullptr && transport->isVisible()) {
        for (const auto& name : {QStringLiteral("measureReadout"), QStringLiteral("timeReadout"),
                                 QStringLiteral("tempoReadout")}) {
            const auto* reading = window_->findChild<QQuickItem*>(name);
            if (reading == nullptr || !reading->isVisible()) {
                return QStringLiteral("the command bar lost %1").arg(name);
            }
        }
        const auto* readings = window_->findChild<QQuickItem*>(QStringLiteral("readings"));
        if (readings != nullptr && window_->width() >= 1040) {
            const double left = transport->mapToScene(QPointF()).x();
            const double right = readings->mapToScene(QPointF(readings->width(), 0)).x();
            if (std::abs((left + right) / 2 - window_->width() / 2.0) > 1.0) {
                return QStringLiteral("the transport and readings are off centre");
            }
        }
        const auto* more = window_->findChild<QQuickItem*>(QStringLiteral("practiceMore"));
        const auto* metro = window_->findChild<QQuickItem*>(QStringLiteral("metronomeButton"));
        const auto* count = window_->findChild<QQuickItem*>(QStringLiteral("countInButton"));
        if (more == nullptr || metro == nullptr || count == nullptr ||
            metro->isVisible() != count->isVisible() || more->isVisible() == metro->isVisible()) {
            return QStringLiteral("practice controls need either buttons or an overflow menu");
        }
    }
    return crowded({QStringLiteral("entryBar"), QStringLiteral("trackPicker")});
}

void Startup::finish(bool ok, const QString& detail) {
    timer_.stop();
    QString outcome = detail;
    if (ok && qmlWarnings_) {
        ok = false;
        outcome = QStringLiteral("QML warnings");
    }
    // `--effects` opened the note effects palette at the caret, and `--menu`
    // its menu.
    if (ok && options_.smokeTest && options_.effects && !effectsOpened_) {
        ok = false;
        outcome = QStringLiteral("the note effects palette did not open");
    }
    if (ok && options_.smokeTest && options_.commands && !commandsOpened_) {
        ok = false;
        outcome = QStringLiteral("the command palette did not open");
    }
    if (ok && options_.smokeTest && !options_.menu.isEmpty() && !menuOpened_) {
        ok = false;
        outcome = QStringLiteral("the %1 menu did not open").arg(options_.menu);
    }
    if (ok && !popupProblem_.isEmpty()) {
        ok = false;
        outcome = popupProblem_;
    }
    // The window as the check ends, too.
    if (options_.smokeTest && window_ != nullptr) {
        controls_.walk(window_->contentItem());
        for (const QString& problem : controls_.problems()) {
            std::fprintf(stderr, "control: %s\n", qPrintable(problem));
        }
        if (ok && !controls_.problems().isEmpty()) {
            ok = false;
            outcome = QStringLiteral("%1 controls lack a name, a role or the keyboard")
                          .arg(controls_.problems().size());
        }
    }
    // No signal came to QML from another thread, and none of those the
    // render thread emits on the window each frame would (ADR-0265).
    if (ok && options_.smokeTest && threadHops_ > 0) {
        ok = false;
        outcome = QStringLiteral("QML took %1 signals from another thread").arg(threadHops_);
    }
    if (ok && options_.smokeTest) {
        if (const QString hops = renderSignalHops(); !hops.isEmpty()) {
            ok = false;
            outcome = QStringLiteral("each frame would wake the interface thread: QML takes the "
                                     "window's %1 from the render thread, as it shares its bit of "
                                     "QML's mask (a signal's index modulo 64) with a signal bound "
                                     "in QML; keep that property off the window (ADR-0265)")
                          .arg(hops);
        }
    }
    // The update check reaches GitHub over HTTPS (ADR-0192): a TLS backend
    // comes with the app, which packages are smoke-tested from.
    if (ok && options_.smokeTest && !QSslSocket::supportsSsl()) {
        ok = false;
        outcome = QStringLiteral("no TLS backend for HTTPS (found: %1)")
                      .arg(QSslSocket::availableBackends().join(QStringLiteral(", ")));
    }
    // The window carries the app icon up to the largest size a taskbar asks
    // for (ADR-0064).
    if (ok && options_.smokeTest &&
        !QGuiApplication::windowIcon().availableSizes().contains(QSize(256, 256))) {
        ok = false;
        outcome = QStringLiteral("the window has no app icon");
    }
    if (ok && options_.smokeTest && networkFactory_ != nullptr &&
        networkFactory_->blockedCount() > 0) {
        ok = false;
        const QString first = networkFactory_->firstBlockedUrl();
        outcome = first.isEmpty()
                      ? QStringLiteral("QML attempted %1 non-qrc network request(s)")
                            .arg(networkFactory_->blockedCount())
                      : QStringLiteral("QML attempted %1 non-qrc network request(s) (first: %2)")
                            .arg(networkFactory_->blockedCount())
                            .arg(first);
    }
    if (ok && !options_.screenshot.isEmpty() && window_ != nullptr) {
        const QImage image = window_->grabWindow();
        if (image.isNull() || !image.save(options_.screenshot)) {
            ok = false;
            outcome = QStringLiteral("could not save %1").arg(options_.screenshot);
        }
    }
    reportSmokeTest(ok, outcome);
    if (options_.checking() && window_ != nullptr) {
        std::printf("%s\n", qPrintable(graphicsBackendLine(window_, graphicsApi_.load())));
        std::fflush(stdout);
    }
    // Which steps each layout followed, after the result the tests read: when
    // the count of layouts they expect is off on one platform, this says where.
    if (!layoutSteps_.isEmpty()) {
        std::printf("layouts after steps:%s\n", qPrintable(layoutSteps_));
    }
    // The frames the check drew itself, because the system presented none.
    if (framesDrawn_ > 0) {
        std::printf("frames drawn by the check: %d\n", framesDrawn_);
    }
    // Which TLS backend a package carries, for its smoke test's log.
    if (options_.smokeTest) {
        std::printf("tls: %s\n", qPrintable(QSslSocket::activeBackend()));
        // What the walks held to ADR-0235 and what they cost, and how the
        // Tab key went round the window.
        std::printf("controls: %lld in %lld items over %d walks, %.1f ms\n",
                    static_cast<long long>(controls_.controls()),
                    static_cast<long long>(controls_.items()), controls_.walks(),
                    static_cast<double>(controls_.nanoseconds()) / 1e6);
        if (!tabOrder_.isEmpty()) {
            std::printf("%s\n", qPrintable(tabOrder_));
        }
    }
    std::fflush(stdout);
    std::fflush(stderr);
    QCoreApplication::exit(ok ? EXIT_SUCCESS : EXIT_FAILURE);
}

} // namespace ghostnote::app
