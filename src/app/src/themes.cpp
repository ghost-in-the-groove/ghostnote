// SPDX-License-Identifier: AGPL-3.0-or-later
#include "themes.hpp"

#include "track_colours.hpp"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QStyleHints>
#include <QVariantMap>

#include <algorithm>
#include <vector>

namespace ghostnote::app {

namespace {

const QString kSystem = QStringLiteral("system");
const QString kLight = QStringLiteral("light");
const QString kDark = QStringLiteral("dark");

QColor rgb(QRgb value) {
    return QColor::fromRgb(value);
}

// The pages of the score (ADR-0289), the light ones first: each theme's own,
// and the ones a kind of theme may take instead. tests/app/test_themes.cpp
// holds each to the contrast what is on it asks for.
std::vector<PageStyle> makePages() {
    std::vector<PageStyle> pages;
    // White paper with black ink and softer staff lines on screen.
    pages.push_back({
        .id = QStringLiteral("white"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "White"),
        .dark = false,
        .colours = {.paper = rgb(0xffffff),
                    .ink = rgb(0x000000),
                    .staff = rgb(0x69697a),
                    .accent = rgb(0x6c4cf5),
                    .accentInk = rgb(0x5a3de6),
                    .accentText = rgb(0xffffff),
                    .warning = rgb(0x925408)},
    });
    // Warm paper and brown ink, the accent a pen's blue.
    pages.push_back({
        .id = QStringLiteral("cream"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Cream"),
        .dark = false,
        .colours = {.paper = rgb(0xfbf6ea),
                    .ink = rgb(0x2a2119),
                    .staff = rgb(0x766757),
                    .accent = rgb(0x2f5d94),
                    .accentInk = rgb(0x29548a),
                    .accentText = rgb(0xffffff),
                    .warning = rgb(0x85570a)},
    });
    // The night of the app icon (ADR-0114), the staves' lines dimmer than the
    // ink (ADR-0174), lines over it in the lighter violet.
    pages.push_back({
        .id = QStringLiteral("dark"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Dark"),
        .dark = true,
        .colours = {.paper = rgb(0x302f3b),
                    .ink = rgb(0xe7e5ec),
                    .staff = rgb(0x9896a3),
                    .accent = rgb(0x9275ff),
                    .accentInk = rgb(0xa99bff),
                    .accentText = rgb(0x111116),
                    .warning = rgb(0xffb454)},
    });
    // White on near black, the accent yellow.
    pages.push_back({
        .id = QStringLiteral("black"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Black"),
        .dark = true,
        .colours = {.paper = rgb(0x1a1a1a),
                    .ink = rgb(0xffffff),
                    .staff = rgb(0xc4c4c4),
                    .accent = rgb(0xffd60a),
                    .accentInk = rgb(0xffd60a),
                    .accentText = rgb(0x000000),
                    .warning = rgb(0xffb020)},
    });
    return pages;
}

// Each theme's colours. Adding a theme is adding an entry here: the light
// ones first, each kind's default first of its kind. tests/app/test_themes.cpp
// holds every entry to the contrast its colours' uses ask for.
std::vector<Theme> makeThemes() {
    std::vector<Theme> themes;
    // The violet of the app icon on paper (ADR-0108).
    themes.push_back({
        .id = QStringLiteral("ghostnote-light"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Ghost Daylight"),
        .dark = false,
        .page = QStringLiteral("white"),
        .colours = {.night = rgb(0x1e1940),
                    .pearl = rgb(0xf1eef8),
                    .lilac = rgb(0xb3a4ff),
                    .desk = rgb(0xdfe2ee),
                    .bar = rgb(0xeef0f7),
                    .surface = rgb(0xfafbff),
                    .line = rgb(0xc9ccda),
                    .ink = rgb(0x1f2030),
                    .inkSoft = rgb(0x595b70),
                    .faint = rgb(0xb0b4c7),
                    .accent = rgb(0x6c4cf5),
                    .accentInk = rgb(0x5a3de6),
                    .accentText = rgb(0xffffff),
                    .danger = rgb(0xe5484d),
                    .dangerInk = rgb(0xa12622),
                    .dangerSurface = rgb(0xfdecee),
                    .success = rgb(0x1e9e57),
                    .successInk = rgb(0x146e3c),
                    .warning = rgb(0x925408),
                    .solo = rgb(0xf5a524),
                    .tintText = rgb(0x1a1408)},
    });
    // Warm paper and brown ink, the accent a pen's blue.
    themes.push_back({
        .id = QStringLiteral("sepia"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Sepia"),
        .dark = false,
        .page = QStringLiteral("cream"),
        .colours = {.night = rgb(0x2a2019),
                    .pearl = rgb(0xf6eee0),
                    .lilac = rgb(0xa8c4e8),
                    .desk = rgb(0xe2d7c2),
                    .bar = rgb(0xefe6d3),
                    .surface = rgb(0xf7f0e2),
                    .line = rgb(0xd3c5aa),
                    .ink = rgb(0x2a2119),
                    .inkSoft = rgb(0x665747),
                    .faint = rgb(0xc9b99c),
                    .accent = rgb(0x2f5d94),
                    .accentInk = rgb(0x29548a),
                    .accentText = rgb(0xffffff),
                    .danger = rgb(0xd4574a),
                    .dangerInk = rgb(0x962424),
                    .dangerSurface = rgb(0xf6dfd8),
                    .success = rgb(0x3c7a2c),
                    .successInk = rgb(0x2d6220),
                    .warning = rgb(0x85570a),
                    .solo = rgb(0xd99a22),
                    .tintText = rgb(0x1a1408)},
    });
    // The night of the app icon, on the dark page (ADR-0114).
    themes.push_back({
        .id = QStringLiteral("ghostnote-dark"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Ghost Midnight"),
        .dark = true,
        .page = QStringLiteral("dark"),
        .colours = {.night = rgb(0x191531),
                    .pearl = rgb(0xf1eef8),
                    .lilac = rgb(0xb3a4ff),
                    .desk = rgb(0x111116),
                    .bar = rgb(0x1c1c25),
                    .surface = rgb(0x2a2a37),
                    .line = rgb(0x403f4e),
                    .ink = rgb(0xedebf2),
                    .inkSoft = rgb(0xaaa6b4),
                    .faint = rgb(0x555465),
                    .accent = rgb(0x9275ff),
                    .accentInk = rgb(0xbbb1ff),
                    .accentText = rgb(0x111116),
                    .danger = rgb(0xe5484d),
                    .dangerInk = rgb(0xffb4b4),
                    .dangerSurface = rgb(0x3a2328),
                    .success = rgb(0x5fd38d),
                    .successInk = rgb(0x67dc95),
                    .warning = rgb(0xffb454),
                    .solo = rgb(0xf5a524),
                    .tintText = rgb(0x1a1408)},
    });
    // White on black, the accent yellow, hairlines that show: for low vision
    // and for a bright room.
    themes.push_back({
        .id = QStringLiteral("high-contrast"),
        .name = QT_TRANSLATE_NOOP("ghostnote::app::Themes", "High contrast"),
        .dark = true,
        .page = QStringLiteral("black"),
        .colours = {.night = rgb(0x000000),
                    .pearl = rgb(0xffffff),
                    .lilac = rgb(0xffd60a),
                    .desk = rgb(0x000000),
                    .bar = rgb(0x0b0b0b),
                    .surface = rgb(0x141414),
                    .line = rgb(0x8f8f8f),
                    .ink = rgb(0xffffff),
                    .inkSoft = rgb(0xd9d9d9),
                    .faint = rgb(0x8f8f8f),
                    .accent = rgb(0xffd60a),
                    .accentInk = rgb(0xffd60a),
                    .accentText = rgb(0x000000),
                    .danger = rgb(0xff6060),
                    .dangerInk = rgb(0xffa3a3),
                    .dangerSurface = rgb(0x420f0f),
                    .success = rgb(0x4ade80),
                    .successInk = rgb(0x4ade80),
                    .warning = rgb(0xffb020),
                    .solo = rgb(0xff9f1a),
                    .tintText = rgb(0x000000)},
    });
    return themes;
}

// The default of a kind: its first theme.
const Theme& firstOf(bool dark) {
    const auto themes = Themes::all();
    return *std::ranges::find_if(themes, [dark](const Theme& theme) { return theme.dark == dark; });
}

// `id` if it names a theme of that kind, else the kind's default.
QString ofKind(const QString& id, bool dark) {
    const Theme* theme = Themes::find(id);
    return theme != nullptr && theme->dark == dark ? id : firstOf(dark).id;
}

// `id` if it names a page, else "", the theme's own.
QString aPage(const QString& id) {
    return Themes::findPage(id) != nullptr ? id : QString();
}

} // namespace

std::span<const Theme> Themes::all() {
    static const std::vector<Theme> themes = makeThemes();
    return themes;
}

const Theme* Themes::find(QStringView id) {
    const auto themes = all();
    const auto found =
        std::ranges::find_if(themes, [id](const Theme& theme) { return theme.id == id; });
    return found != themes.end() ? &*found : nullptr;
}

std::span<const PageStyle> Themes::pageStyles() {
    static const std::vector<PageStyle> pages = makePages();
    return pages;
}

const PageStyle* Themes::findPage(QStringView id) {
    const auto pages = pageStyles();
    const auto found =
        std::ranges::find_if(pages, [id](const PageStyle& page) { return page.id == id; });
    return found != pages.end() ? &*found : nullptr;
}

QString Themes::name(const Theme& theme) {
    return tr(theme.name);
}

QString Themes::name(const PageStyle& page) {
    return tr(page.name);
}

Themes::Themes(QObject* parent)
    : QObject(parent), appearance_(kSystem), lightTheme_(firstOf(false).id),
      darkTheme_(firstOf(true).id) {
    if (qGuiApp != nullptr) {
        QStyleHints* hints = QGuiApplication::styleHints();
        systemDark_ = hints->colorScheme() == Qt::ColorScheme::Dark;
        // While the window is light or dark whatever the system is, the
        // scheme is the one asked for, not the system's: read again when the
        // appearance goes back to the system's.
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme scheme) {
            if (appearance_ == kSystem) {
                setSystemDark(scheme == Qt::ColorScheme::Dark);
            }
        });
    }
    connect(this, &Themes::changed, this, &Themes::adaptTrackColours);
}

void Themes::setSongColours(const QList<QColor>& colours) {
    if (colours != songColours_) {
        songColours_ = colours;
        adaptTrackColours();
    }
}

void Themes::adaptTrackColours() {
    const ThemeColours theme = colours();
    QList<QColor> shown;
    shown.reserve(songColours_.size());
    for (const QColor& colour : songColours_) {
        shown.append(app::shownTrackColour(colour, theme));
    }
    if (shown != trackColours_) {
        trackColours_ = std::move(shown);
        emit trackColoursChanged();
    }
}

QColor Themes::shownTrackColour(const QColor& colour) const {
    return app::shownTrackColour(colour, colours());
}

QVariantList Themes::trackPalettes() const {
    const ThemeColours theme = colours();
    QVariantList palettes = app::trackPalettes();
    for (QVariant& entry : palettes) {
        QVariantMap palette = entry.toMap();
        QVariantList shown;
        for (const QVariant& hex : palette.value(QStringLiteral("colours")).toList()) {
            shown.append(app::shownTrackColour(QColor(hex.toString()), theme));
        }
        palette.insert(QStringLiteral("name"),
                       tr(palette.value(QStringLiteral("name")).toString().toLatin1().constData()));
        palette.insert(QStringLiteral("shown"), shown);
        entry = palette;
    }
    return palettes;
}

void Themes::setAppearance(const QString& appearance) {
    if (appearance == appearance_ ||
        (appearance != kSystem && appearance != kLight && appearance != kDark)) {
        return;
    }
    appearance_ = appearance;
    requestScheme();
    emit changed();
}

void Themes::setLightTheme(const QString& id) {
    const QString theme = ofKind(id, false);
    if (theme != lightTheme_) {
        lightTheme_ = theme;
        emit changed();
    }
}

void Themes::setDarkTheme(const QString& id) {
    const QString theme = ofKind(id, true);
    if (theme != darkTheme_) {
        darkTheme_ = theme;
        emit changed();
    }
}

bool Themes::dark() const {
    return appearance_ == kDark || (appearance_ == kSystem && systemDark_);
}

namespace {
struct Palette {
    const char* theme;
    const char* id;
    const char* name;
    struct Swatches {
        QRgb desk, bar, surface, line, ink, soft, accent, accentInk, night, lilac;
    } tones;

    ThemeColours apply(ThemeColours c) const {
        if (!*id) {
            return c;
        }
        c.desk = rgb(tones.desk);
        c.bar = rgb(tones.bar);
        c.surface = rgb(tones.surface);
        c.line = rgb(tones.line);
        c.ink = rgb(tones.ink);
        c.inkSoft = rgb(tones.soft);
        c.accent = rgb(tones.accent);
        c.accentInk = rgb(tones.accentInk);
        c.night = rgb(tones.night);
        c.lilac = rgb(tones.lilac);
        return c;
    }
};

// A theme without entries keeps its own colours and has no palette picker.
constexpr Palette kPalettes[] = {
    {"ghostnote-light", "", QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Violet"), {}},
    {"ghostnote-light",
     "ocean",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Ocean"),
     {0xdae8f3, 0xeaf3fb, 0xf8fcff, 0xbed1e4, 0x122846, 0x4d627b, 0x1767ce, 0x115ebc, 0x102645,
      0x7cbcff}},
    {"ghostnote-light",
     "jade",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Jade"),
     {0xd8eae5, 0xe9f4f0, 0xf8fffa, 0xbcd6ce, 0x103830, 0x42665b, 0x087761, 0x006750, 0x0c302a,
      0x67c9a8}},
    {"ghostnote-light",
     "coral",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Coral"),
     {0xf5dfdf, 0xfbf0ee, 0xfffafa, 0xe5c5c6, 0x421f30, 0x79535f, 0xbf3650, 0xb12745, 0x421c32,
      0xff9f95}},
    {"sepia", "", QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Ink"), {}},
    {"sepia",
     "clay",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Clay"),
     {0xead1bd, 0xf6e5d6, 0xfff4e9, 0xddc0a8, 0x42251c, 0x765143, 0xac472a, 0x97391c, 0x391e16,
      0xe89569}},
    {"sepia",
     "olive",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Olive"),
     {0xdfddbc, 0xefecd4, 0xfaf7e6, 0xcbc6a3, 0x302f17, 0x5e5d40, 0x637122, 0x536019, 0x292c18,
      0xb2bd69}},
    {"sepia",
     "burgundy",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Burgundy"),
     {0xead1cb, 0xf3e2d9, 0xfdf5ec, 0xd9bab4, 0x421f25, 0x724f54, 0x902949, 0x7c1c3b, 0x391422,
      0xd88393}},
    {"ghostnote-dark", "", QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Ultraviolet"), {}},
    {"ghostnote-dark",
     "glacier",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Glacier"),
     {0x0c141e, 0x112130, 0x1e3246, 0x39536c, 0xe6f6ff, 0xa6c0d2, 0x55bdff, 0x86d4ff, 0x091723,
      0x91deff}},
    {"ghostnote-dark",
     "aurora",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Aurora"),
     {0x091816, 0x0e2423, 0x173532, 0x345450, 0xe6fcf6, 0xa3c4ba, 0x4cdeb6, 0x73edcc, 0x071918,
      0x9cf0c8}},
    {"ghostnote-dark",
     "neon",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Neon"),
     {0x180f20, 0x27192e, 0x38233e, 0x573654, 0xffeffa, 0xc9a9c8, 0xff82bc, 0xff9bcf, 0x200f24,
      0xffaddc}},
    {"high-contrast", "", QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Yellow"), {}},
    {"high-contrast",
     "cyan",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Cyan"),
     {0x000000, 0x051014, 0x081d24, 0x94aeb5, 0xffffff, 0xe2faff, 0x00eeff, 0x00eeff, 0x000000,
      0x7afaff}},
    {"high-contrast",
     "lime",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Lime"),
     {0x000000, 0x0c1004, 0x141d09, 0xa4b391, 0xffffff, 0xe4ffd2, 0xb5ff00, 0xb5ff00, 0x000000,
      0xddff78}},
    {"high-contrast",
     "pink",
     QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Pink"),
     {0x000000, 0x140510, 0x200819, 0xb59eac, 0xffffff, 0xffebf5, 0xff80d8, 0xff80d8, 0x000000,
      0xffacdf}}};
} // namespace

QVariantList Themes::palettesFor(const QString& themeId) const {
    QVariantList result;
    const auto* theme = find(themeId);
    if (!theme) {
        return result;
    }
    for (const auto& entry : kPalettes) {
        if (theme->id != QLatin1StringView(entry.theme)) {
            continue;
        }
        const auto c = entry.apply(theme->colours);
        const QVariantList samples = theme->dark
                                         ? QVariantList{c.desk, c.surface, c.line, c.accent, c.ink}
                                         : QVariantList{c.night, c.accent, c.lilac, c.desk, c.bar};
        result.append(
            QVariantMap{{QStringLiteral("id"), QString::fromLatin1(entry.id)},
                        {QStringLiteral("name"),
                         QCoreApplication::translate("ghostnote::app::Themes", entry.name)},
                        {QStringLiteral("samples"), samples}});
    }
    return result;
}

void Themes::setPaletteChoices(const QVariantMap& choices) {
    QVariantMap valid;
    for (const auto& p : kPalettes) {
        const auto key = QString::fromLatin1(p.theme);
        if (*p.id && choices.value(key).toString() == QLatin1StringView(p.id)) {
            valid.insert(key, QString::fromLatin1(p.id));
        }
    }
    if (valid != paletteChoices_) {
        paletteChoices_ = valid;
        emit changed();
    }
}

void Themes::setPalette(const QString& id) {
    auto updated = paletteChoices_;
    updated.insert(current(), id);
    setPaletteChoices(updated);
}

namespace {

ThemeColours coloursOf(const Theme& theme, const QString& palette) {
    if (!palette.isEmpty()) {
        for (const auto& p : kPalettes) {
            if (theme.id == QLatin1StringView(p.theme) && palette == QLatin1StringView(p.id)) {
                return p.apply(theme.colours);
            }
        }
    }
    return theme.colours;
}

// The page chosen, or the theme's own.
const PageStyle& pageStyleOf(const Theme& theme, const QString& chosen) {
    if (const PageStyle* page = Themes::findPage(chosen)) {
        return *page;
    }
    const PageStyle* own = Themes::findPage(theme.page);
    return own != nullptr ? *own : Themes::pageStyles().front();
}

// A theme's own page takes the accent of its palette.
PageColours pageColoursOf(const Theme& theme, const QString& palette, const PageStyle& page) {
    PageColours result = page.colours;
    if (theme.page == page.id && !palette.isEmpty()) {
        const ThemeColours scheme = coloursOf(theme, palette);
        result.accent = scheme.accent;
        result.accentInk = scheme.accentInk;
        result.accentText = scheme.accentText;
    }
    return result;
}

} // namespace

ThemeColours Themes::colours() const {
    const Theme* theme = find(current());
    return coloursOf(theme != nullptr ? *theme : firstOf(dark()), palette());
}

QVariantMap Themes::look(const QString& theme, const QString& palette, const QString& page) {
    const Theme* found = find(theme);
    if (found == nullptr) {
        return {};
    }
    const PageStyle& style = pageStyleOf(*found, page);
    return {{QStringLiteral("dark"), found->dark},
            {QStringLiteral("colours"), QVariant::fromValue(coloursOf(*found, palette))},
            {QStringLiteral("pageDark"), style.dark},
            {QStringLiteral("page"), QVariant::fromValue(pageColoursOf(*found, palette, style))}};
}

void Themes::setLightThemePage(const QString& id) {
    const QString page = aPage(id);
    if (page != lightThemePage_) {
        lightThemePage_ = page;
        emit changed();
    }
}

void Themes::setDarkThemePage(const QString& id) {
    const QString page = aPage(id);
    if (page != darkThemePage_) {
        darkThemePage_ = page;
        emit changed();
    }
}

QVariantList Themes::pages() {
    QVariantList list;
    for (const PageStyle& page : pageStyles()) {
        const auto& c = page.colours;
        list.append(QVariantMap{
            {QStringLiteral("id"), page.id},
            {QStringLiteral("name"), name(page)},
            {QStringLiteral("samples"), QVariantList{c.paper, c.staff, c.ink, c.accent}}});
    }
    return list;
}

const PageStyle& Themes::shownPage() const {
    const Theme* theme = find(current());
    return pageStyleOf(theme != nullptr ? *theme : firstOf(dark()),
                       dark() ? darkThemePage_ : lightThemePage_);
}

QString Themes::currentPage() const {
    return shownPage().id;
}

bool Themes::pageDark() const {
    return shownPage().dark;
}

PageColours Themes::page() const {
    const Theme* theme = find(current());
    return pageColoursOf(theme != nullptr ? *theme : firstOf(dark()), palette(), shownPage());
}

bool Themes::choose(const QString& id) {
    const Theme* theme = find(id);
    if (theme == nullptr) {
        return false;
    }
    if (theme->dark) {
        setDarkTheme(id);
    } else {
        setLightTheme(id);
    }
    if (dark() != theme->dark) {
        setAppearance(theme->dark ? kDark : kLight);
    }
    return true;
}

void Themes::setSystemDark(bool dark) {
    if (dark == systemDark_) {
        return;
    }
    systemDark_ = dark;
    if (appearance_ == kSystem) {
        emit changed();
    }
}

QVariantList Themes::listed(bool dark) {
    QVariantList list;
    for (const Theme& theme : all()) {
        if (theme.dark == dark) {
            const auto& c = theme.colours;
            list.append(QVariantMap{{QStringLiteral("id"), theme.id},
                                    {QStringLiteral("name"), name(theme)},
                                    {QStringLiteral("samples"),
                                     QVariantList{c.desk, c.surface, c.line, c.accent, c.ink}}});
        }
    }
    return list;
}

void Themes::requestScheme() {
    if (qGuiApp == nullptr) {
        return;
    }
    QStyleHints* hints = QGuiApplication::styleHints();
    if (appearance_ == kSystem) {
        hints->unsetColorScheme();
        systemDark_ = hints->colorScheme() == Qt::ColorScheme::Dark;
    } else {
        hints->setColorScheme(appearance_ == kDark ? Qt::ColorScheme::Dark
                                                   : Qt::ColorScheme::Light);
    }
}

} // namespace ghostnote::app
