// SPDX-License-Identifier: AGPL-3.0-or-later
// The window's themes (ADR-0288): the themes there are, each for a light or a
// dark window, and the one in use, chosen from the appearance and the theme
// kept for each kind; and the page of the score, the theme's own or one
// chosen for each kind (ADR-0289).
#pragma once

#include <QColor>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringView>
#include <QVariantList>

#include <span>

namespace ghostnote::app {

/// The colours of a theme, by what each is for (docs/interface.md). What the
/// window works out from them, the states under the pointer, the washes and
/// the shadows, is Theme.qml's. Every theme gives every colour: a test holds
/// each to that and to the contrast its use asks for.
struct ThemeColours {
    Q_GADGET
    // The command bar: its ground, what is written on it, and the song string
    // and what is lit on it. Named after the first theme's night and pearl.
    Q_PROPERTY(QColor night MEMBER night)
    Q_PROPERTY(QColor pearl MEMBER pearl)
    Q_PROPERTY(QColor lilac MEMBER lilac)
    // Surfaces, from the furthest back to the nearest; hairlines.
    Q_PROPERTY(QColor desk MEMBER desk)
    Q_PROPERTY(QColor bar MEMBER bar)
    Q_PROPERTY(QColor surface MEMBER surface)
    Q_PROPERTY(QColor line MEMBER line)
    // Text and icons; text that explains or counts; what only hints.
    Q_PROPERTY(QColor ink MEMBER ink)
    Q_PROPERTY(QColor inkSoft MEMBER inkSoft)
    Q_PROPERTY(QColor faint MEMBER faint)
    // The accent as a fill, as text or an icon, and what is written on it.
    Q_PROPERTY(QColor accent MEMBER accent)
    Q_PROPERTY(QColor accentInk MEMBER accentInk)
    Q_PROPERTY(QColor accentText MEMBER accentText)
    // States, and what is written on a state's or a track's fill.
    Q_PROPERTY(QColor danger MEMBER danger)
    Q_PROPERTY(QColor dangerInk MEMBER dangerInk)
    Q_PROPERTY(QColor dangerSurface MEMBER dangerSurface)
    Q_PROPERTY(QColor success MEMBER success)
    // Success as text, where the fill may read only three to one.
    Q_PROPERTY(QColor successInk MEMBER successInk)
    Q_PROPERTY(QColor warning MEMBER warning)
    Q_PROPERTY(QColor solo MEMBER solo)
    Q_PROPERTY(QColor tintText MEMBER tintText)

public:
    QColor night;
    QColor pearl;
    QColor lilac;
    QColor desk;
    QColor bar;
    QColor surface;
    QColor line;
    QColor ink;
    QColor inkSoft;
    QColor faint;
    QColor accent;
    QColor accentInk;
    QColor accentText;
    QColor danger;
    QColor dangerInk;
    QColor dangerSurface;
    QColor success;
    QColor successInk;
    QColor warning;
    QColor solo;
    QColor tintText;

    friend bool operator==(const ThemeColours&, const ThemeColours&) = default;
};

/// The colours of a page of the score in the window (ADR-0289), and of what
/// is drawn over it and never in it, so that it reads on that page whatever
/// the theme around it. What leaves the program stays black on white.
struct PageColours {
    Q_GADGET
    // The paper, the ink (ADR-0114) and the lines of the staves, dimmer than
    // the ink on a dark page (ADR-0174).
    Q_PROPERTY(QColor paper MEMBER paper)
    Q_PROPERTY(QColor ink MEMBER ink)
    Q_PROPERTY(QColor staff MEMBER staff)
    // The accent over the page: as a wash (the measure playing, the caret's
    // band, the selection), as a line or a word (the caret's frame, the
    // playback cursor, the A-B loop), and what is written on its fill.
    Q_PROPERTY(QColor accent MEMBER accent)
    Q_PROPERTY(QColor accentInk MEMBER accentInk)
    Q_PROPERTY(QColor accentText MEMBER accentText)
    // The gaps of the short voices (ADR-0021).
    Q_PROPERTY(QColor warning MEMBER warning)

public:
    QColor paper;
    QColor ink;
    QColor staff;
    QColor accent;
    QColor accentInk;
    QColor accentText;
    QColor warning;

    friend bool operator==(const PageColours&, const PageColours&) = default;
};

/// A page of the score: light or dark, whatever the window is.
struct PageStyle {
    /// What the settings name it by: "white".
    QString id;
    /// Its name in English, translated by Themes::name().
    const char* name = "";
    /// Light ink on it.
    bool dark = false;
    PageColours colours;
};

/// A theme: the colours of a light window or of a dark one.
struct Theme {
    /// What the settings and `--theme` name it by: "ghostnote-dark".
    QString id;
    /// Its name in English, translated by Themes::name().
    const char* name = "";
    bool dark = false;
    /// Its own page, a PageStyle's id, of its kind.
    QString page;
    ThemeColours colours;
};

/// The themes there are and the one the window shows. The appearance says
/// whether the window is light or dark: as the system is ("system"), or
/// "light" or "dark" whatever it is. A theme is kept for each kind, and the
/// window shows the one of its kind. Choosing a theme keeps it for its kind
/// and makes the window that kind if it is not. The page is the theme's own,
/// or a page chosen for every theme of its kind.
class Themes : public QObject {
    Q_OBJECT
    /// "system", "light" or "dark"; anything else is not taken.
    Q_PROPERTY(QString appearance READ appearance WRITE setAppearance NOTIFY changed)
    /// The theme of a light window and of a dark one. An id that is not a
    /// theme of that kind (or "") gives the kind's first theme.
    Q_PROPERTY(QString lightTheme READ lightTheme WRITE setLightTheme NOTIFY changed)
    Q_PROPERTY(QString darkTheme READ darkTheme WRITE setDarkTheme NOTIFY changed)
    /// The themes of each kind, in the menus' order: {id, name}.
    Q_PROPERTY(QVariantList lightThemes READ lightThemes CONSTANT)
    Q_PROPERTY(QVariantList darkThemes READ darkThemes CONSTANT)
    /// The theme shown, whether it is dark, and its colours.
    Q_PROPERTY(
        QVariantMap paletteChoices READ paletteChoices WRITE setPaletteChoices NOTIFY changed)
    Q_PROPERTY(QVariantList palettes READ palettes NOTIFY changed)
    Q_PROPERTY(QString palette READ palette WRITE setPalette NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
    /// Whether the system is dark, which the appearance "system" follows.
    Q_PROPERTY(bool systemDark READ systemDark NOTIFY changed)
    Q_PROPERTY(ghostnote::app::ThemeColours colours READ colours NOTIFY changed)
    /// The page in the light themes and in the dark ones, by id: "" for each
    /// theme's own, as is anything that is no page.
    Q_PROPERTY(QString lightThemePage READ lightThemePage WRITE setLightThemePage NOTIFY changed)
    Q_PROPERTY(QString darkThemePage READ darkThemePage WRITE setDarkThemePage NOTIFY changed)
    /// The pages, in the menus' order: {id, name}.
    Q_PROPERTY(QVariantList pages READ pages CONSTANT)
    /// The page shown, whether it is dark, and its colours.
    Q_PROPERTY(QString currentPage READ currentPage NOTIFY changed)
    Q_PROPERTY(bool pageDark READ pageDark NOTIFY changed)
    Q_PROPERTY(ghostnote::app::PageColours page READ page NOTIFY changed)
    /// The colours of the song's tracks, as the song keeps them (ADR-0419),
    /// and as the window shows them in this theme, the same hue brought to
    /// what reads on its surfaces (shownTrackColour()).
    Q_PROPERTY(
        QList<QColor> songColours READ songColours WRITE setSongColours NOTIFY trackColoursChanged)
    Q_PROPERTY(QList<QColor> trackColours READ trackColours NOTIFY trackColoursChanged)
    /// The palettes a track's colour is chosen from: {name, colours, shown},
    /// the colours as stored ("#rrggbb") and as this theme shows them.
    Q_PROPERTY(QVariantList trackPalettes READ trackPalettes NOTIFY changed)

public:
    /// Every theme, the light ones first, each kind's first its default.
    [[nodiscard]] static std::span<const Theme> all();
    /// The theme named `id`, or none.
    [[nodiscard]] static const Theme* find(QStringView id);
    /// Every page, the light ones first.
    [[nodiscard]] static std::span<const PageStyle> pageStyles();
    /// The page named `id`, or none.
    [[nodiscard]] static const PageStyle* findPage(QStringView id);
    /// Its name in the language of the translations installed.
    [[nodiscard]] static QString name(const Theme& theme);
    [[nodiscard]] static QString name(const PageStyle& page);

    /// Follows the system's colour scheme while the appearance is "system".
    explicit Themes(QObject* parent = nullptr);

    [[nodiscard]] QString appearance() const { return appearance_; }
    void setAppearance(const QString& appearance);
    [[nodiscard]] QString lightTheme() const { return lightTheme_; }
    void setLightTheme(const QString& id);
    [[nodiscard]] QString darkTheme() const { return darkTheme_; }
    void setDarkTheme(const QString& id);
    [[nodiscard]] static QVariantList lightThemes() { return listed(false); }
    [[nodiscard]] static QVariantList darkThemes() { return listed(true); }

    [[nodiscard]] bool dark() const;
    [[nodiscard]] QString current() const { return dark() ? darkTheme_ : lightTheme_; }
    [[nodiscard]] QVariantMap paletteChoices() const { return paletteChoices_; }
    void setPaletteChoices(const QVariantMap& choices);
    [[nodiscard]] QVariantList palettes() const { return palettesFor(current()); }
    Q_INVOKABLE QVariantList palettesFor(const QString& themeId) const;
    [[nodiscard]] QString palette() const { return paletteChoices_.value(current()).toString(); }
    void setPalette(const QString& id);
    [[nodiscard]] ThemeColours colours() const;

    [[nodiscard]] QString lightThemePage() const { return lightThemePage_; }
    void setLightThemePage(const QString& id);
    [[nodiscard]] QString darkThemePage() const { return darkThemePage_; }
    void setDarkThemePage(const QString& id);
    [[nodiscard]] static QVariantList pages();
    [[nodiscard]] QString currentPage() const;
    [[nodiscard]] bool pageDark() const;
    [[nodiscard]] PageColours page() const;

    /// How the window looks with theme `theme`, its palette `palette` ("" for
    /// its own colours) and the page `page` ("" for the theme's own), whether
    /// or not they are in use, for a preview of them: `dark`, `colours`
    /// (ThemeColours), `pageDark` and `page` (PageColours). Empty for an id
    /// that is no theme.
    Q_INVOKABLE [[nodiscard]] static QVariantMap look(const QString& theme, const QString& palette,
                                                      const QString& page);

    /// Shows theme `id`: keeps it for its kind and, when the window is not of
    /// that kind, makes the appearance its kind. False, and nothing changes,
    /// for an id that is no theme.
    Q_INVOKABLE bool choose(const QString& id);

    [[nodiscard]] QList<QColor> songColours() const { return songColours_; }
    void setSongColours(const QList<QColor>& colours);
    [[nodiscard]] QList<QColor> trackColours() const { return trackColours_; }
    [[nodiscard]] QVariantList trackPalettes() const;
    /// `colour` as this theme shows a track's.
    Q_INVOKABLE [[nodiscard]] QColor shownTrackColour(const QColor& colour) const;

    /// Whether the system is dark, which the appearance "system" follows: read
    /// from the system's colour scheme as it changes, and set by tests.
    [[nodiscard]] bool systemDark() const noexcept { return systemDark_; }
    void setSystemDark(bool dark);

signals:
    void changed();
    void trackColoursChanged();

private:
    [[nodiscard]] static QVariantList listed(bool dark);
    /// Asks the system to draw what is its own, the title bar, in the
    /// appearance's kind, or in its own for "system", whose scheme it reads.
    void requestScheme();
    [[nodiscard]] const PageStyle& shownPage() const;
    /// Works out trackColours_ again from the song's colours and the theme.
    void adaptTrackColours();

    QVariantMap paletteChoices_;
    QString appearance_;
    QString lightTheme_;
    QString darkTheme_;
    QString lightThemePage_;
    QString darkThemePage_;
    bool systemDark_ = false;
    QList<QColor> songColours_;
    QList<QColor> trackColours_;
};

} // namespace ghostnote::app
