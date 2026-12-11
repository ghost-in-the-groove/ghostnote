// SPDX-License-Identifier: AGPL-3.0-or-later
// The window as it was when the app last quit: its place and size, its
// panels, its zoom, its page and its view (ADR-0137).
#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QWindow>

#include <span>

namespace ghostnote::app {

/// What the window looked like when the app last quit, kept in the settings
/// for the next start while `remember` is on (off for checks and screenshots,
/// which leave the person's window alone). The state is read when `remember`
/// turns on, which also puts `appWindow` back where it was, and written as
/// the app quits (`save()`).
///
/// The place and size are followed here, from `appWindow`: they are kept
/// once they have settled and only while the window is neither maximized nor
/// full screen, so that a maximized window comes back maximized over the
/// place it had before.
///
/// The song panel, the lower panel (open, height, tab), the continuous view,
/// the layout marks, the second digit and the dimmed voices are held here
/// only: the window binds to them and writes them as the person changes them
/// (ADR-0403). What a command-line option opened before the state is read
/// stays open. The values another module owns and decides (the themes, the
/// lanes, the zoom, the effects palette) are written in as they change, with
/// `stateChanged`.
class WindowState : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    /// Keeps the state in this INI file instead of the app's settings
    /// (tests and `--window-state`). Set before `remember` turns on.
    Q_PROPERTY(
        QString settingsFile READ settingsFile WRITE setSettingsFile NOTIFY settingsFileChanged)
    /// Whether the settings held a state when `remember` turned on.
    Q_PROPERTY(bool restored READ restored NOTIFY rememberChanged)
    /// The window it puts back and follows.
    Q_PROPERTY(QWindow* appWindow READ appWindow WRITE setAppWindow NOTIFY appWindowChanged)
    /// The window's place and size the last time it was neither maximized
    /// nor full screen; invalid until it is known.
    Q_PROPERTY(QRect geometry READ geometry NOTIFY geometryChanged)
    /// Whether the window was maximized.
    Q_PROPERTY(bool maximized READ maximized NOTIFY geometryChanged)
    /// The note effects palette, at the left of the score.
    Q_PROPERTY(bool effects MEMBER effects_ NOTIFY stateChanged)
    /// The song panel, at the right of the score.
    Q_PROPERTY(bool songPane READ songPane WRITE setSongPane NOTIFY songPaneChanged)
    /// The lower panel, under the score (ADR-0265), its height in pixels
    /// (kLowerPanelHeight at first; read back within kLowestPanel and
    /// kHighestPanel) and its lanes (LowerLanes::state()).
    Q_PROPERTY(bool lowerPanel READ lowerPanel WRITE setLowerPanel NOTIFY lowerPanelChanged)
    Q_PROPERTY(int lowerPanelHeight READ lowerPanelHeight WRITE setLowerPanelHeight NOTIFY
                   lowerPanelHeightChanged)
    /// The lower panel spans the whole window, under the palette and the right
    /// dock (they end at its top), instead of the score's width.
    Q_PROPERTY(bool lowerPanelFullWidth MEMBER lowerPanelFullWidth_ NOTIFY stateChanged)
    Q_PROPERTY(QString lowerLanes MEMBER lowerLanes_ NOTIFY stateChanged)
    /// The effect whose full view the Effects tab showed (ADR-0413), as
    /// EffectChainEditor::view writes it ("track:3"); empty for none.
    Q_PROPERTY(QString lowerEffect MEMBER lowerEffect_ NOTIFY stateChanged)
    Q_PROPERTY(QString lowerTab READ lowerTab WRITE setLowerTab NOTIFY lowerTabChanged)
    /// What the zoom follows: "page" (the page across the view up to the
    /// reading zoom, ADR-0133), "width", or "" for `zoom`, chosen by hand.
    Q_PROPERTY(QString zoomFit READ zoomFit WRITE setZoomFit NOTIFY stateChanged)
    Q_PROPERTY(double zoom MEMBER zoom_ NOTIFY stateChanged)
    /// Whether the window is light or dark (Themes::appearance, ADR-0288):
    /// "system", "light" or "dark"; anything else read back is "system".
    Q_PROPERTY(QString appearance READ appearance WRITE setAppearance NOTIFY stateChanged)
    /// The theme kept for a light window and for a dark one, by id; "" for
    /// the default. Themes takes only the ids it knows.
    Q_PROPERTY(QString lightTheme MEMBER lightTheme_ NOTIFY stateChanged)
    Q_PROPERTY(QString darkTheme MEMBER darkTheme_ NOTIFY stateChanged)
    /// The page in the light themes and in the dark ones (Themes, ADR-0289),
    /// by id; "" for each theme's own. Themes takes only the ids it knows.
    /// Kept before as the dark page in dark themes (ADR-0114): read back
    /// turned off, it is the white page in the dark themes.
    Q_PROPERTY(QString lightThemePage MEMBER lightThemePage_ NOTIFY stateChanged)
    Q_PROPERTY(QString darkThemePage MEMBER darkThemePage_ NOTIFY stateChanged)
    /// The continuous view (ADR-0057).
    Q_PROPERTY(bool continuous READ continuous WRITE setContinuous NOTIFY continuousChanged)
    /// The marks where the layout is adjusted (ADR-0152).
    Q_PROPERTY(bool layoutMarks READ layoutMarks WRITE setLayoutMarks NOTIFY layoutMarksChanged)
    /// Softens voices other than the caret's on the score and Piano roll.
    Q_PROPERTY(bool dimInactiveVoices READ dimInactiveVoices WRITE setDimInactiveVoices NOTIFY
                   dimInactiveVoicesChanged)
    /// How long after a digit, in milliseconds, a second one makes a
    /// two-digit fret: 700 or 1500, or 0 for until another key; a time read
    /// back that is none of these is 700.
    Q_PROPERTY(int secondDigit READ secondDigit WRITE setSecondDigit NOTIFY secondDigitChanged)

public:
    /// How long the place and size must stay still to be kept: maximizing
    /// moves and resizes the window before it says it is maximized.
    static constexpr int kSettleMilliseconds = 250;
    /// Room left around a window placed again for its frame and title bar.
    static constexpr QSize kFrameRoom{16, 48};
    /// The lower panel's height at first, and the least and the most read
    /// back.
    static constexpr int kLowerPanelHeight = 300;
    static constexpr int kLowestPanel = 120;
    static constexpr int kHighestPanel = 4000;

    explicit WindowState(QObject* parent = nullptr);

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);

    [[nodiscard]] QString settingsFile() const { return settingsFile_; }
    void setSettingsFile(const QString& file);

    [[nodiscard]] bool restored() const noexcept { return restored_; }

    [[nodiscard]] QWindow* appWindow() const { return window_; }
    void setAppWindow(QWindow* window);

    [[nodiscard]] QRect geometry() const { return geometry_; }
    [[nodiscard]] bool maximized() const noexcept { return maximized_; }

    [[nodiscard]] bool effects() const noexcept { return effects_; }
    [[nodiscard]] bool songPane() const noexcept { return songPane_; }
    void setSongPane(bool open);
    [[nodiscard]] bool lowerPanel() const noexcept { return lowerPanel_; }
    void setLowerPanel(bool open);
    [[nodiscard]] int lowerPanelHeight() const noexcept { return lowerPanelHeight_; }
    void setLowerPanelHeight(int height);
    [[nodiscard]] QString lowerLanes() const { return lowerLanes_; }
    [[nodiscard]] QString lowerEffect() const { return lowerEffect_; }
    [[nodiscard]] QString lowerTab() const { return lowerTab_; }
    void setLowerTab(const QString& tab);
    [[nodiscard]] QString zoomFit() const { return zoomFit_; }
    void setZoomFit(const QString& fit);
    [[nodiscard]] double zoom() const noexcept { return zoom_; }
    [[nodiscard]] QString appearance() const { return appearance_; }
    void setAppearance(const QString& appearance);
    [[nodiscard]] QString lightTheme() const { return lightTheme_; }
    [[nodiscard]] QString darkTheme() const { return darkTheme_; }
    [[nodiscard]] QString lightThemePage() const { return lightThemePage_; }
    [[nodiscard]] QString darkThemePage() const { return darkThemePage_; }
    [[nodiscard]] bool continuous() const noexcept { return continuous_; }
    void setContinuous(bool on);
    [[nodiscard]] bool layoutMarks() const noexcept { return layoutMarks_; }
    void setLayoutMarks(bool on);
    [[nodiscard]] bool dimInactiveVoices() const noexcept { return dimInactiveVoices_; }
    void setDimInactiveVoices(bool on);
    [[nodiscard]] int secondDigit() const noexcept { return secondDigit_; }
    void setSecondDigit(int milliseconds);

    /// Writes the state to the settings, while `remember` is on. Called as
    /// the app quits.
    Q_INVOKABLE void save() const;

    /// Where a window kept at `saved` opens on screens whose free areas
    /// (without task bars) are `screens`, the primary one first: where it
    /// was while all of it is still on them; otherwise centred on the screen
    /// that holds most of it (the primary one when none does), no larger than
    /// that screen leaves room for with `kFrameRoom`. Invalid when `saved` is
    /// or there is no screen.
    [[nodiscard]] static QRect placed(const QRect& saved, std::span<const QRect> screens);

signals:
    void rememberChanged();
    void settingsFileChanged();
    void appWindowChanged();
    void geometryChanged();
    /// Each value the window shows straight from here announces itself alone,
    /// so that the zoom changing every frame wakes none of them.
    void songPaneChanged();
    void lowerPanelChanged();
    void lowerPanelHeightChanged();
    void lowerTabChanged();
    void continuousChanged();
    void layoutMarksChanged();
    void dimInactiveVoicesChanged();
    void secondDigitChanged();
    /// The values other modules own (themes, lanes, zoom, effects palette),
    /// which the window copies in as they change.
    void stateChanged();

private:
    void read();
    void putBack();
    void follow();
    void settled();
    template <typename T>
    void set(T& member, const T& value, void (WindowState::*changed)());

    bool remember_ = false;
    bool restored_ = false;
    bool wentBack_ = false; ///< whether the window was put back where it was
    QString settingsFile_;
    QPointer<QWindow> window_;
    QTimer settle_;
    QRect geometry_;
    bool maximized_ = false;
    bool effects_ = true;
    bool songPane_ = false;
    bool lowerPanel_ = false;
    int lowerPanelHeight_ = kLowerPanelHeight;
    bool lowerPanelFullWidth_ = false;
    QString lowerLanes_;
    QString lowerEffect_;
    QString lowerTab_ = QStringLiteral("piano-roll");
    QString zoomFit_ = QStringLiteral("page");
    double zoom_ = 1.0;
    QString appearance_ = QStringLiteral("system");
    QString lightTheme_;
    QString darkTheme_;
    QString lightThemePage_;
    QString darkThemePage_;
    bool continuous_ = false;
    bool layoutMarks_ = false;
    bool dimInactiveVoices_ = true;
    int secondDigit_ = 700;
};

} // namespace ghostnote::app
