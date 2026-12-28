// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_art.hpp"

#include <ghostnote/core/midi.hpp>

#include <QBrush>
#include <QCoreApplication>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRadialGradient>
#include <QStringLiteral>
#include <QSvgRenderer>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>

namespace ghostnote::app {

namespace {

using enum InstrumentBody;

constexpr QRgb kLilac = 0xffbb9cff;
constexpr QRgb kMint = 0xff6ee2cb;
constexpr QRgb kGold = 0xffffd08a;
constexpr QRgb kSky = 0xff78bcff;
constexpr QRgb kCoral = 0xffff8b89;
constexpr std::array<QRgb, 7> kRainbow{kLilac, kMint, kGold, kSky, kCoral, 0xffed94d4, 0xffaadb72};
constexpr std::array<QRgb, 5> kWoods{0xff704236, 0xffd9a367, 0xff332c29, 0xff875239, 0xff333645};
constexpr double kNut = 83.0;

/// "#rrggbb" with an alpha of 0 to 255.
[[nodiscard]] QColor tone(QRgb rgb, int alpha = 255) {
    QColor colour = QColor::fromRgb(rgb);
    colour.setAlpha(alpha);
    return colour;
}

[[nodiscard]] QColor times(const QColor& colour, double by) {
    const auto part = [by](int value) {
        return std::clamp(static_cast<int>(std::lround(value * by)), 0, 255);
    };
    return {part(colour.red()), part(colour.green()), part(colour.blue())};
}

/// What is read on `colour`.
[[nodiscard]] QColor inkOn(const QColor& colour) {
    return colour.red() * 0.3 + colour.green() * 0.58 + colour.blue() * 0.12 > 144.0
               ? tone(0xff191623)
               : QColor(Qt::white);
}

/// Even stops across whatever is painted with it.
[[nodiscard]] QBrush across(std::initializer_list<QColor> colours, bool sideways = false) {
    QLinearGradient gradient(0.0, 0.0, sideways ? 1.0 : 0.0, sideways ? 0.0 : 1.0);
    gradient.setCoordinateMode(QGradient::ObjectMode);
    double at = 0.0;
    for (const QColor& colour : colours) {
        gradient.setColorAt(at, colour);
        at = std::min(1.0, at + 1.0 / static_cast<double>(colours.size() - 1));
    }
    return gradient;
}

[[nodiscard]] QBrush round(std::initializer_list<QColor> colours) {
    QRadialGradient gradient(0.42, 0.35, 0.7);
    gradient.setCoordinateMode(QGradient::ObjectMode);
    double at = 0.0;
    for (const QColor& colour : colours) {
        gradient.setColorAt(at, colour);
        at = std::min(1.0, at + 1.0 / static_cast<double>(colours.size() - 1));
    }
    return gradient;
}

[[nodiscard]] QBrush wire() {
    return across(
        {tone(0xff1b1b20), tone(0xffd6d3cb), tone(0xfff9f7ee), tone(0xff85817b), tone(0xff343134)});
}
[[nodiscard]] QBrush fretMetal() {
    return across({tone(0xff514d4d), tone(0xffa7a399), tone(0xfffffaf0), tone(0xffbeb8ad),
                   tone(0xff595658), tone(0xff2e2928)},
                  true);
}
[[nodiscard]] QBrush bolt() {
    return round(
        {tone(0xfffafbfa), tone(0xff828792), tone(0xffe7e3dc), tone(0xff64646b), tone(0xff181922)});
}

/// A painter that draws with the few shapes the instruments are made of.
class Pencil {
public:
    Pencil(QPainter& painter, const QFont& font) : painter_(painter), font_(font) {}

    void box(double x, double y, double w, double h, double r, const QBrush& fill,
             const QPen& edge = Qt::NoPen) {
        if (!(w > 0.0) || !(h > 0.0)) {
            return;
        }
        painter_.setPen(edge);
        painter_.setBrush(fill);
        painter_.drawRoundedRect(QRectF(x, y, w, h), r, r);
    }
    void ring(double x, double y, double a, double b, const QBrush& fill,
              const QPen& edge = Qt::NoPen) {
        painter_.setPen(flat(edge));
        painter_.setBrush(fill);
        painter_.drawEllipse(QPointF(x, y), a, b);
    }
    void line(double x, double y, double toX, double toY, const QPen& pen) {
        painter_.setPen(flat(pen));
        painter_.drawLine(QPointF(x, y), QPointF(toX, toY));
    }
    void path(const QPainterPath& path, const QBrush& fill, const QPen& edge = Qt::NoPen) {
        painter_.setPen(edge);
        painter_.setBrush(fill);
        painter_.drawPath(path);
    }
    /// `words` with their middle at (`x`, `y`).
    void text(double x, double y, const QString& words, double size, const QColor& colour,
              QFont::Weight weight = QFont::DemiBold) {
        painter_.setFont(sized(size, weight));
        painter_.setPen(colour);
        painter_.drawText(QRectF(x - 200.0, y - 40.0, 400.0, 80.0), Qt::AlignCenter, words);
    }
    [[nodiscard]] double wide(const QString& words, double size) const {
        return QFontMetricsF(sized(size, QFont::DemiBold)).horizontalAdvance(words);
    }
    /// A name in a cell `wide` across, its accidental over it when it is narrow.
    void name(double x, double y, const QString& words, double size, const QColor& colour,
              bool stacked) {
        if (stacked) {
            text(x, y - 5.0, words.last(1), 10.0, colour, QFont::Bold);
            text(x, y + 5.0, words.chopped(1), size, colour);
        } else {
            text(x, y, words, size, colour);
        }
    }
    [[nodiscard]] QPainter& painter() { return painter_; }

private:
    /// Qt's own pens end past their line, which closes the gaps between dashes.
    [[nodiscard]] static QPen flat(QPen pen) {
        if (pen.capStyle() == Qt::SquareCap) {
            pen.setCapStyle(Qt::FlatCap);
        }
        return pen;
    }
    [[nodiscard]] QFont sized(double size, QFont::Weight weight) const {
        QFont font = font_;
        font.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
        font.setWeight(weight);
        return font;
    }

    QPainter& painter_;
    const QFont& font_;
};

[[nodiscard]] bool endsRaised(const QString& name) {
    return name.size() > 1 && (name.back() == QChar(0x266F) || name.back() == QChar(0x266D));
}

enum class Mark : std::uint8_t { None, Guide, Other, Next, Now, Struck };

/// What stands at a key, or on `string` at `fret`: there a note is where it is
/// held, whatever it sounds like (a harmonic) and however the string is tuned then.
[[nodiscard]] Mark markOf(const InstrumentScene& scene, int midi, int string, int fret = -1) {
    const auto here = [&](const std::vector<InstrumentNote>& notes) {
        return std::ranges::any_of(notes, [&](const InstrumentNote& note) {
            return string == 0 ? note.midi == midi : note.string == string && note.fret == fret;
        });
    };
    if (scene.struck && scene.struck->midi == midi &&
        (string == 0 || scene.struck->string == string)) {
        return Mark::Struck;
    }
    if (here(scene.shown.active)) {
        return Mark::Now;
    }
    if (here(scene.shown.upcoming)) {
        return Mark::Next;
    }
    if (scene.shown
            .highlightedPitchClasses[static_cast<std::size_t>(midi % core::kSemitonesPerOctave)]) {
        return Mark::Guide;
    }
    return std::ranges::any_of(scene.shown.otherTracks,
                               [&](const InstrumentNote& note) { return note.midi == midi; })
               ? Mark::Other
               : Mark::None;
}

[[nodiscard]] bool isXylophone(const InstrumentScene& scene) {
    return scene.shown.body == Xylophone;
}

/// The one of `kind`'s four styles that is worn.
[[nodiscard]] int styleOf(const InstrumentScene& scene) {
    if (scene.options.style >= 0) {
        return scene.options.style;
    }
    return scene.shown.kind == InstrumentViewKind::Bars && scene.shown.body == Vibraphone ? 1 : 0;
}

[[nodiscard]] QColor litColour(const InstrumentScene& scene, int midi) {
    if (scene.shown.kind == InstrumentViewKind::Keyboard && scene.options.style == 1) {
        return tone(midi < 60 ? kSky : kCoral); // one colour for each hand
    }
    if (scene.shown.kind == InstrumentViewKind::Keyboard && scene.options.style == 3) {
        return tone(kRainbow[static_cast<std::size_t>(midi / 12) % kRainbow.size()]);
    }
    return instrumentLit(scene.shown);
}

/// `colour` for words on the panel, which a light theme needs darker.
[[nodiscard]] QColor written(const InstrumentScene& scene, const QColor& colour) {
    return scene.palette.dark() ? colour : colour.darker(200);
}

[[nodiscard]] QString labelOf(const InstrumentScene& scene, int midi, bool octave = false) {
    return instrumentNoteLabel(midi, scene.shown, scene.options.labelMode, octave);
}

// ---- The neck ----------------------------------------------------------------

void drawInlay(Pencil& pencil, double x, double y, double w, double h, int kind, bool onMaple) {
    const QColor colour = onMaple ? tone(0xff56361c, 170) : tone(0xffece8d6, 202);
    QPainterPath shape;
    switch (kind) {
    case 0:
        pencil.ring(x, y, std::min(7.0, w * 0.16), std::min(7.0, w * 0.16), colour,
                    QPen(tone(0xff25160e, 102), 1.0));
        return;
    case 1:
        pencil.box(x - w * 0.27, y - h * 0.25, w * 0.54, h * 0.5, 2.0, colour);
        return;
    case 2:
        shape.addPolygon(QPolygonF{{x - w * 0.24, y - h * 0.23},
                                   {x + w * 0.24, y - h * 0.23},
                                   {x + w * 0.33, y + h * 0.23},
                                   {x - w * 0.33, y + h * 0.23}});
        break;
    case 3:
        shape.addPolygon(QPolygonF{{x, y - 12.0}, {x + 8.0, y}, {x, y + 12.0}, {x - 8.0, y}});
        break;
    default:
        return;
    }
    shape.closeSubpath();
    pencil.path(shape, colour);
}

void drawNeck(Pencil& pencil, const InstrumentScene& scene) {
    const FretboardGeometry& neck = scene.neck;
    const NeckLook look = neckLook(scene.shown, scene.options);
    const bool fretless = scene.shown.body == Fretless;
    const double top = neck.boardRect.top();
    const double high = neck.boardRect.height();
    const double long_ = neck.boardRect.width();
    const QColor wood = tone(kWoods[static_cast<std::size_t>(look.material)]);
    QPainter& painter = pencil.painter();

    painter.save();
    if (neck.leftHanded) {
        painter.translate(neck.width, 0.0);
        painter.scale(-1.0, 1.0);
    }
    pencil.box(kNut - 8.0, top + high, long_ + 6.0, 14.0, 5.0,
               across({tone(0xff000000, 110), tone(0xff000000, 0)}));
    pencil.box(kNut - 10.0, top + 6.0, long_ + 12.0, high + 2.0, 5.0, tone(0xff0c090c));
    pencil.box(kNut - 13.0, top - 3.0, long_ + 15.0, high + 9.0, 4.0, times(wood, 0.65));
    pencil.box(kNut - 10.0, top - 1.0, long_ + 10.0, high + 2.0, 2.0, wood);
    if (look.material < 4) {
        constexpr std::array<QStringView, 4> kGrains{u"rosewood", u"maple", u"ebony", u"walnut"};
        const QImage grain(QStringLiteral(":/instruments-art/%1.jpg")
                               .arg(kGrains[static_cast<std::size_t>(look.material)]));
        const QRectF board(kNut - 10.0, top, long_ + 10.0, high);
        // As much of it as covers the board, from its middle.
        const double scale = std::max(board.width() / grain.width(), high / grain.height());
        const QSizeF part(board.width() / scale, high / scale);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(board, grain,
                          QRectF(QPointF(0.5 * (grain.width() - part.width()),
                                         0.5 * (grain.height() - part.height())),
                                 part));
    }
    pencil.line(kNut, top + 1.0, kNut + long_, top + 1.0, QPen(tone(0xffffffff, 68), 2.0));
    pencil.line(kNut, top + high - 1.0, kNut + long_, top + high - 1.0,
                QPen(tone(0xff000000, 119), 2.0));

    const auto fretX = [&](int fret) {
        const double x = neck.fretX[static_cast<std::size_t>(fret)];
        return neck.leftHanded ? neck.width - x : x;
    };
    const auto marked = [&](int fret) {
        const int within = (fret + scene.shown.capo) % 12;
        return within == 0 || within == 3 || within == 5 || within == 7 || within == 9;
    };
    const QBrush metal = fretMetal();
    for (int fret = 1; fret <= neck.fretCount; ++fret) {
        const double x = fretX(fret);
        const double w = x - fretX(fret - 1);
        if (fretless) {
            QPen dotted(tone(0xffffffff, 60), 1.0);
            dotted.setDashPattern({2.0, 5.0});
            pencil.line(x, top, x, top + high, dotted);
        } else {
            pencil.box(x - 3.5, top, 7.0, high, 1.0, tone(0xff000000, 136));
            pencil.box(x - 3.0, top, 5.0, high, 1.0, metal);
        }
        if (marked(fret)) {
            painter.setOpacity(look.inlay == 0 ? 0.85 : 0.58);
            if ((fret + scene.shown.capo) % 12 == 0) {
                drawInlay(pencil, x - 0.5 * w, top + high * 0.31, w, high * 0.48, look.inlay,
                          look.material == 1);
                drawInlay(pencil, x - 0.5 * w, top + high * 0.69, w, high * 0.48, look.inlay,
                          look.material == 1);
            } else {
                drawInlay(pencil, x - 0.5 * w, top + high * 0.5, w, high, look.inlay,
                          look.material == 1);
            }
            painter.setOpacity(1.0);
        }
    }
    pencil.box(kNut - 11.0, top - 1.0, 12.0, high + 2.0, 2.0,
               across({tone(0xffe8dfc7), tone(0xfff7f3e7), tone(0xff998e78)}, true));
    if (scene.shown.capo > 0) {
        pencil.box(kNut - 21.0, top - 9.0, 24.0, high + 18.0, 7.0, tone(0xff17171c));
        pencil.box(kNut - 19.0, top - 6.0, 19.0, high + 12.0, 6.0, metal);
        pencil.box(kNut - 15.0, top - 4.0, 10.0, high + 8.0, 4.0, tone(0xff2b2c33));
    }

    const bool bass = scene.shown.body == Bass;
    const QBrush steel = wire();
    for (std::size_t s = 0; s < neck.stringY.size(); ++s) {
        const double y = neck.stringY[s];
        const double gauge =
            look.strings == 1 ? 2.45
                              : (bass ? 3.5 : 1.55) + static_cast<double>(s) * (bass ? 1.26 : 0.61);
        const bool coloured = look.strings == 2 && !scene.palette.strings.empty();
        pencil.box(kNut - 25.0, y + 1.0, long_ + 28.0, gauge + 1.0, 2.0, tone(0xff000000, 119));
        pencil.box(kNut - 25.0, y - 0.5 * gauge, long_ + 27.0, gauge, 1.0,
                   coloured ? QBrush(scene.palette.strings[s % scene.palette.strings.size()])
                            : steel);
        if (gauge >= 3.0 && look.strings == 0) {
            QPainterPath winding;
            for (double x = kNut - 25.0; x < kNut + long_ + 2.0; x += 2.1) {
                winding.moveTo(x + 0.6, y - 0.5 * gauge);
                winding.lineTo(x, y + 0.5 * gauge);
            }
            pencil.path(winding, Qt::NoBrush, QPen(tone(0xff181413, 119), 0.65));
        }
    }
    painter.restore();

    for (int fret = 1; fret <= neck.fretCount; ++fret) {
        pencil.text(neck.fretSlots[static_cast<std::size_t>(fret)].center(),
                    look.numbersBelow ? top + high + 15.0 : top - 14.0, QString::number(fret), 13.0,
                    marked(fret) ? scene.palette.ink : scene.palette.inkSoft);
    }
    const InstrumentLabelMode names = instrumentNames(scene.options.labelMode);
    for (std::size_t s = 0; s < neck.stringY.size(); ++s) {
        pencil.text(neck.leftHanded ? neck.width - 20.0 : 20.0, neck.stringY[s],
                    instrumentPitchClassLabel(neck.openMidis[s], scene.shown.key, names), 13.0,
                    scene.palette.ink, QFont::Medium);
    }
    if (scene.shown.capo > 0) {
        pencil.text(neck.leftHanded ? neck.width - kNut + 10.0 : kNut - 10.0, top - 17.0,
                    QCoreApplication::translate("InstrumentView", "Capo %1").arg(scene.shown.capo),
                    11.0, written(scene, instrumentLit(scene.shown)), QFont::Bold);
    }
}

void drawMarker(Pencil& pencil, const InstrumentScene& scene, double x, double y, double r,
                Mark mark, const QString& name, bool dead) {
    if (mark == Mark::Guide || mark == Mark::Other) {
        pencil.ring(x, y, r * 0.67, r * 0.67,
                    mark == Mark::Other ? tone(0xffa56522, 230) : tone(0xff302a39, 230),
                    QPen(tone(0xffdbd1f0, 130), 1.0));
        if (r > 12.0 && name.size() <= 3) {
            pencil.text(x, y, name, 9.0, Qt::white);
        }
        return;
    }
    const double size =
        std::clamp(1.65 * r / std::max(1.0, static_cast<double>(name.size()) * 0.57), 9.0,
                   std::max(9.0, std::min(r * 1.1, 13.0)));
    const auto caption = [&](const QColor& colour, double most) {
        if (dead) {
            const double arm = r * 0.4;
            const QPen cross(colour, 1.8, Qt::SolidLine, Qt::RoundCap);
            pencil.line(x - arm, y - arm, x + arm, y + arm, cross);
            pencil.line(x - arm, y + arm, x + arm, y - arm, cross);
        } else if (name.size() == 4 && r < 14.0) {
            pencil.text(x, y - 3.6, name.chopped(1), 9.0, colour);
            pencil.text(x, y + 4.4, name.last(1), 8.0, colour);
        } else {
            pencil.text(x, y, name, std::min(size, most), colour);
        }
    };
    if (mark == Mark::Next) {
        const QColor next = instrumentNext(scene.shown);
        QPen dashed(next, 1.8);
        dashed.setDashPattern({4.0 / 1.8, 2.0 / 1.8});
        pencil.painter().setOpacity(0.88);
        pencil.ring(x, y, r * 0.88, r * 0.88, tone(0xff192729, 237), dashed);
        pencil.painter().setOpacity(1.0);
        caption(next, 12.0);
        return;
    }
    const QColor colour = mark == Mark::Struck ? tone(kMint) : instrumentLit(scene.shown);
    QRadialGradient glow(x, y, r + 10.0);
    QColor light = colour;
    light.setAlphaF(0.5F);
    glow.setColorAt(0.55, light);
    light.setAlphaF(0.0F);
    glow.setColorAt(1.0, light);
    pencil.ring(x, y, r + 10.0, r + 10.0, glow);
    pencil.ring(x, y, r + 2.0, r + 2.0, tone(0xff14111e, 153), QPen(colour, 0.7));
    pencil.ring(x, y, r, r, colour, QPen(tone(0xffffffff, 61), 1.25));
    caption(mark == Mark::Struck ? tone(0xff15312d) : inkOn(colour), 13.0);
}

void lightNeck(Pencil& pencil, const InstrumentScene& scene) {
    const FretboardGeometry& neck = scene.neck;
    if (scene.shown.hand) {
        const auto slot = [&](int fret) -> const FretSlot& {
            return neck.fretSlots[static_cast<std::size_t>(std::clamp(fret, 0, neck.fretCount))];
        };
        const FretSlot& from = slot(scene.shown.hand->first);
        const FretSlot& to = slot(scene.shown.hand->second);
        const double left = std::min(from.left, to.left);
        pencil.box(left, neck.boardRect.top(), std::max(from.right, to.right) - left,
                   neck.boardRect.height(), 3.0, tone(0xffffffff, 34));
    }
    // The fingers say more than nothing where the names are hidden.
    const auto fingerAt = [&](int string, int fret) {
        const auto note = std::ranges::find_if(scene.shown.active, [&](const InstrumentNote& each) {
            return each.string == string && each.fret == fret;
        });
        return note == scene.shown.active.end() ? nullptr : &*note;
    };
    for (std::size_t s = 0; s < neck.stringY.size(); ++s) {
        const int string = static_cast<int>(s) + 1;
        for (const FretSlot& slot : neck.fretSlots) {
            const int midi = neck.openMidis[s] + slot.fret;
            if (!core::isMidi(midi)) {
                continue;
            }
            const Mark mark = markOf(scene, midi, string, slot.fret);
            if (mark != Mark::None) {
                const InstrumentNote* note = fingerAt(string, slot.fret);
                QString name = labelOf(scene, midi);
                if (name.isEmpty() && note != nullptr) {
                    name = instrumentFingerLabel(note->finger, InstrumentViewKind::Fretboard);
                }
                drawMarker(
                    pencil, scene, slot.center(), neck.stringY[s],
                    std::min({15.0, neck.stringGap * 0.43, (slot.right - slot.left) * 0.425}), mark,
                    name, note != nullptr && note->dead);
            }
        }
    }
    if (scene.under && scene.under->string > 0 && scene.under->fret <= neck.fretCount) {
        const FretSlot& slot = neck.fretSlots[static_cast<std::size_t>(scene.under->fret)];
        const double y = neck.stringY[static_cast<std::size_t>(scene.under->string - 1)];
        const QColor lit = instrumentLit(scene.shown);
        QColor wash = lit;
        wash.setAlphaF(0.2F);
        pencil.box(slot.left + 1.0, y - neck.stringGap * 0.48, slot.right - slot.left - 2.0,
                   neck.stringGap * 0.96, 4.0, wash, QPen(lit, 1.3));
    }
}

// ---- The keyboard ------------------------------------------------------------

void drawKey(Pencil& pencil, const InstrumentScene& scene, const InstrumentKey& key, Mark mark) {
    const int style = std::max(0, scene.options.style);
    const bool modern = style == 1;
    const bool real = style == 2;
    const bool study = style == 3;
    const bool pressed = mark == Mark::Now || mark == Mark::Struck;
    const QColor lit = mark == Mark::Struck ? tone(kMint) : litColour(scene, key.midi);
    const double x = key.rect.x();
    const double y = key.rect.y();
    const double w = key.rect.width();
    const double h = key.rect.height();
    const double down = pressed ? 2.0 : 0.0;
    const double end = y + h + down;
    const double middle = x + 0.5 * w;
    QBrush fill = lit;
    if (!pressed) {
        fill =
            key.sharp
                ? across({tone(0xff111118), tone(0xff31343e), tone(0xff191920), tone(0xff33343e)})
            : real ? across({tone(0xff766c59), tone(0xffcdbfa3), tone(0xfffff6db), tone(0xfffffbee),
                             tone(0xffefe3c9)})
            : study ? QBrush(tone(0xfff0f3ff))
            : modern
                ? across({tone(0xff414355), tone(0xff36394c), tone(0xff242838)})
                : across({tone(0xffbcb9b7), tone(0xffefede9), tone(0xfffbfaf8), tone(0xffeceae8)});
    }
    const QColor ink = pressed               ? inkOn(lit)
                       : key.sharp || modern ? tone(0xfff4f4f7)
                                             : tone(0xff4c4a52);
    if (pressed) {
        pencil.box(x, y, w, 6.0, 0.0, tone(0xff0e0e12)); // it has gone down
    }
    pencil.box(x, y + 3.0, w, h + 1.0, 3.0,
               key.sharp || modern ? tone(0xff070810) : tone(0xff99979b));
    pencil.box(x, y + down, w, h, 3.0, fill, QPen(tone(0xff121116), 0.8));
    if (key.sharp) {
        pencil.line(x + 2.0, y + 2.0, x + 2.0, end - 4.0, QPen(tone(0xffffffff, 59), 1.2));
        pencil.line(x + 3.0, end - 3.0, x + w - 3.0, end - 3.0, QPen(tone(0xffffffff, 68), 1.3));
    } else if (real) {
        pencil.line(x + 2.0, end - 3.0, x + w - 2.0, end - 3.0, QPen(tone(0xffffffff, 153), 1.0));
        pencil.line(x + w - 2.0, y + 3.0, x + w - 2.0, end - 3.0, QPen(tone(0xff765c35, 60), 1.0));
    }
    if (study) {
        constexpr std::array<std::size_t, 12> kOf{0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
        pencil.box(x + 2.0, end - 4.0, w - 4.0, 3.0, 1.0,
                   tone(kRainbow[kOf[static_cast<std::size_t>(key.midi % 12)]]));
    }
    const bool shown = scene.options.labelMode != InstrumentLabelMode::None &&
                       (scene.options.named == InstrumentNamed::All ||
                        (scene.options.named == InstrumentNamed::OnlyC && key.midi % 12 == 0) ||
                        (scene.options.named == InstrumentNamed::Played && mark != Mark::None));
    double over = 14.0;
    if (shown) {
        const QString name =
            labelOf(scene, key.midi, scene.options.named == InstrumentNamed::OnlyC);
        const bool stacked = key.sharp && endsRaised(name) && w < 30.0;
        const double letters = static_cast<double>(name.size()) - (stacked ? 1.0 : 0.0);
        const double size = std::clamp(
            std::floor((w - 2.0) / std::max(1.7, letters * 0.62)), 9.0,
            std::max(9.0, std::min(key.sharp ? 12.0 : 14.0, std::round(scene.keys.unit * 0.43))));
        const double at = end - (study ? 13.0 : 11.0);
        if (stacked) {
            pencil.text(middle, at - 10.0, name.last(1), 10.0, ink);
        }
        pencil.text(middle, at, stacked ? name.chopped(1) : name, size, ink);
        over = stacked ? 39.0 : 29.0;
    }
    if (mark == Mark::Next || mark == Mark::Guide || mark == Mark::Other) {
        const double r = std::min(w * 0.22, 7.0);
        pencil.ring(
            middle, end - over, r, r,
            mark == Mark::Guide   ? tone(0xff885acc)
            : mark == Mark::Other ? tone(kGold)
                                  : tone(0xff18383d),
            QPen(mark == Mark::Next ? instrumentNext(scene.shown) : tone(0xff25232b, 136), 1.5));
    }
    if (pressed) {
        pencil.ring(middle, end - over, 3.3, 3.3, ink);
        const auto note = std::ranges::find_if(scene.shown.active, [&](const InstrumentNote& each) {
            return each.midi == key.midi && each.finger != core::Finger::None;
        });
        if (note != scene.shown.active.end() && !shown) {
            pencil.text(middle, end - over - 14.0,
                        instrumentFingerLabel(note->finger, InstrumentViewKind::Keyboard), 11.0,
                        ink, QFont::Bold);
        }
    }
}

void drawPiano(Pencil& pencil, const InstrumentScene& scene) {
    const KeyboardGeometry& keys = scene.keys;
    const int style = std::max(0, scene.options.style);
    const double w = keys.width;
    const double h = keys.height;
    pencil.box(1.0, 1.0, w - 2.0, h - 2.0, 9.0,
               style == 2 ? across({tone(0xff4c220f), tone(0xffb16b43), tone(0xff774121),
                                    tone(0xff9b6447), tone(0xff3a1c17)})
                          : QBrush(tone(0xff101118)),
               QPen(tone(0xff464755), 1.2));
    pencil.box(7.0, 6.0, w - 14.0, h - 12.0, 5.0, tone(0xff0e0e12));
    if (style == 2) {
        pencil.line(8.0, 5.0, w - 8.0, 5.0, QPen(tone(0xffffda88), 1.0));
        pencil.line(8.0, h - 5.0, w - 8.0, h - 5.0, QPen(tone(0xffffda88, 128), 1.5));
    }
    pencil.box(10.0, 7.0, w - 20.0, 6.0, 1.0,
               style == 1   ? instrumentLit(scene.shown)
               : style == 2 ? tone(0xff81231c)
               : style == 3 ? tone(kMint)
                            : tone(0xff9f433e));
    for (const InstrumentKey& key : keys.keys) {
        drawKey(pencil, scene, key, Mark::None);
    }
}

void lightPiano(Pencil& pencil, const InstrumentScene& scene) {
    // The naturals come first: a sharp lies on its neighbours, so that one that
    // is painted again takes the sharps over it with it.
    std::vector<int> covered;
    for (const InstrumentKey& key : scene.keys.keys) {
        const Mark mark = markOf(scene, key.midi, 0);
        if (!key.sharp && mark != Mark::None) {
            drawKey(pencil, scene, key, mark);
            covered.push_back(key.midi - 1);
            covered.push_back(key.midi + 1);
        } else if (key.sharp &&
                   (mark != Mark::None || std::ranges::find(covered, key.midi) != covered.end())) {
            drawKey(pencil, scene, key, mark);
        }
    }
}

// ---- The bars ----------------------------------------------------------------

[[nodiscard]] QPainterPath grainOf() {
    QPainterPath grain;
    for (int i = 0; i < 36; i += 2) {
        const double x = std::fmod(i * 17.987, 71.0);
        const double sway = i % 4;
        grain.moveTo(x, -1.0);
        grain.quadTo(x - sway, 29.0, x, 61.0);
        grain.quadTo(x + sway, 91.0, x, 120.0);
    }
    return grain;
}

void drawBar(Pencil& pencil, const InstrumentScene& scene, const InstrumentKey& key, Mark mark) {
    const int style = styleOf(scene);
    const bool wood = style == 0;
    const bool metal = style == 1;
    const bool xylophone = isXylophone(scene);
    const bool pressed = mark == Mark::Now || mark == Mark::Struck;
    const bool next = mark == Mark::Next;
    const QColor lit = mark == Mark::Struck ? tone(kMint) : instrumentLit(scene.shown);
    const double x = key.rect.x();
    const double y = key.rect.y();
    const double w = key.rect.width();
    const double h = key.rect.height();
    const double middle = x + 0.5 * w;
    const int midi = key.midi;
    QBrush fill = lit;
    if (!pressed) {
        fill = wood && xylophone ? across({tone(0xffaa5c20), tone(0xffe6a650), tone(0xfff9c675),
                                           tone(0xffe9a057), tone(0xffda8737), tone(0xff9e521b)},
                                          true)
               : wood            ? across({tone(0xff632e1c), tone(0xff9e502d), tone(0xffb06138),
                                           tone(0xff974427), tone(0xff884024), tone(0xff5b2b1d)},
                                          true)
               : metal
                   ? across({tone(0xff818990), tone(0xffd8e0e5), tone(0xfff5f7f6), tone(0xffb0bec6),
                             tone(0xffe8eef0), tone(0xffb6c3cb), tone(0xff72818f)},
                            true)
               : style == 3 ? QBrush(tone(kRainbow[static_cast<std::size_t>(midi) % 7]))
                            : QBrush(tone(0xff494f70));
    }
    const QColor ink = pressed              ? inkOn(lit)
                       : wood && !xylophone ? tone(0xfffff5dc)
                       : style == 2         ? tone(0xfffaf8ff)
                                            : tone(0xff1a1b22);
    const QColor side = pressed     ? times(lit, 0.48)
                        : metal     ? tone(0xff525964)
                        : !wood     ? tone(0xff171a26)
                        : xylophone ? tone(0xff69360e)
                                    : tone(0xff341712);
    pencil.box(x - 1.0, y + 3.0, w + 2.0, h + 2.0, 3.0, tone(0xff080810, 196));
    pencil.box(x, y + 2.0, w, h + 1.0, 2.6, side, QPen(tone(0xff090b0f), 1.0));
    pencil.box(x, y, w, h, 2.6, fill);
    if (wood && !pressed) {
        static const QPainterPath grain = grainOf();
        QPainter& painter = pencil.painter();
        painter.save();
        painter.setClipRect(key.rect, Qt::IntersectClip);
        painter.translate(x - static_cast<double>(midi * 13 % 31), y);
        pencil.path(grain, Qt::NoBrush, QPen(tone(0xff230c03, 48), 0.9));
        painter.translate(4.5, 0.0);
        pencil.path(grain, Qt::NoBrush, QPen(tone(0xffffeea3, 34), 0.8));
        painter.restore();
        pencil.box(x, y, w, h, 2.0,
                   midi % 3 == 0   ? tone(0xff200b01, 25)
                   : midi % 3 == 1 ? tone(0xffffc981, 10)
                                   : tone(0xff410d06, 27));
    }
    pencil.box(x, y, w, h, 2.5,
               pressed ? across({tone(0xffffffff, 107), tone(0xffffffff, 17), tone(0xff212448, 48)})
                       : across({tone(0xffffffed, 59), tone(0xffffffff, 8), tone(0xff000000, 8),
                                 tone(0xff110903, 48)}));
    pencil.line(x + 2.0, y + 1.0, x + w - 2.0, y + 1.0, QPen(tone(0xfffff6d8, 140), 1.0));
    pencil.line(x + 1.0, y + 3.0, x + 1.0, y + h - 2.0, QPen(tone(0xfffff6e1, 74), 0.9));
    if (metal && !pressed) {
        for (int j = 1; j <= 6; ++j) {
            pencil.line(x + w * j / 7.0, y + 3.0, x + w * j / 7.0, y + h - 3.0,
                        QPen(j % 2 == 1 ? tone(0xfffdfdff, 56) : tone(0xff536069, 34), 0.75));
        }
    }
    if (pressed || next) {
        pencil.box(x + 0.8, y + 0.8, w - 1.6, h - 1.6, 2.8, Qt::NoBrush,
                   QPen(next ? instrumentNext(scene.shown) : tone(0xffc9f3ff), next ? 2.0 : 1.55));
    }
    const QColor cord = scene.shown.body == Vibraphone ? tone(0xff222b36)
                        : xylophone                    ? tone(0xffe4b760)
                                                       : tone(0xffbc643d);
    for (const double at : {y + h * 0.19, y + h * 0.81}) {
        if (xylophone) {
            pencil.ring(middle, at, 3.25, 3.25, tone(0xff4d260d), QPen(tone(0xffffecb4, 129), 0.8));
            pencil.ring(middle, at, 2.35, 2.35, bolt(), QPen(tone(0xff302518), 0.6));
            continue;
        }
        for (const double to : {-1.0, 1.0}) {
            const double hole = middle + to * (w * 0.5 - 3.4);
            pencil.ring(hole, at, 2.35, 1.9, tone(0xff171013), QPen(tone(0xfffff9ec, 102), 0.55));
            pencil.line(hole, at, hole + to * 3.1, at, QPen(cord, 1.25));
        }
    }
    const bool named = scene.options.labelMode != InstrumentLabelMode::None &&
                       (scene.options.named == InstrumentNamed::All ||
                        (scene.options.named == InstrumentNamed::OnlyC && midi % 12 == 0) ||
                        (scene.options.named == InstrumentNamed::Played && mark != Mark::None));
    const double centre = y + 0.5 * h;
    if (named) {
        const QString name = labelOf(scene, midi, scene.options.named == InstrumentNamed::OnlyC);
        const double size =
            std::clamp(std::floor(12.0 * (w - 3.0) / std::max(1.0, pencil.wide(name, 12.0))), 9.0,
                       std::max(9.0, std::min(14.0, std::floor(w * 0.4))));
        const bool stacked = endsRaised(name) && pencil.wide(name, size) > w - 2.0;
        if (stacked) {
            pencil.text(middle, centre - 7.0, name.last(1), 10.0, ink);
        }
        pencil.text(middle, centre + (stacked ? 4.0 : 0.0), stacked ? name.chopped(1) : name, size,
                    ink);
    }
    if (mark == Mark::None) {
        return;
    }
    const QColor dot = pressed               ? ink
                       : next                ? instrumentNext(scene.shown)
                       : mark == Mark::Other ? tone(kGold)
                                             : tone(kLilac);
    if (named && (xylophone || h < 60.0)) {
        pencil.box(middle - w * 0.29, y + h - 5.0, w * 0.58, 3.0, 1.5, dot,
                   next ? QPen(tone(0xff193137), 0.8) : QPen(Qt::NoPen));
    } else {
        const double r = named ? 3.5 : 5.4;
        pencil.ring(middle, named ? centre + std::min(16.0, h * 0.22) : centre, r, r, dot,
                    pressed ? QPen(Qt::NoPen)
                            : QPen(next ? tone(0xff193137) : tone(0xff372a40), 1.45));
    }
}

void drawBars(Pencil& pencil, const InstrumentScene& scene) {
    const KeyboardGeometry& keys = scene.keys;
    const bool xylophone = isXylophone(scene);
    const bool vibraphone = scene.shown.body == Vibraphone;
    const double w = keys.width;
    const double h = keys.height;
    const double middle = keys.line;
    const double low = middle + 6.0;
    const double edge = vibraphone ? 37.0 : 23.0;
    const double from = edge - 10.0;
    const double to = w - edge + 10.0;
    const QBrush tube = vibraphone  ? across({tone(0xff493621), tone(0xffaa844e), tone(0xffe7c57f),
                                              tone(0xffcdab68), tone(0xff76562e), tone(0xff3d2c19)},
                                             true)
                        : xylophone ? across({tone(0xff19222a), tone(0xff687788), tone(0xffa3acb0),
                                              tone(0xff505c67), tone(0xff192733), tone(0xff0f171e)},
                                             true)
                                    : across({tone(0xff41210f), tone(0xff9a5521), tone(0xfff5c070),
                                              tone(0xffc38742), tone(0xff714116), tone(0xff35200d)},
                                             true);
    const QBrush support = across(
        {tone(0xff111118), tone(0xff4a4b56), tone(0xff262831), tone(0xff1b1b22), tone(0xff0e1016)},
        true);
    const QBrush rail =
        across({tone(0xff0f1215), tone(0xff616874), tone(0xff393d47), tone(0xff191d28),
                tone(0xff131516), tone(0xff424954), tone(0xff101118)});
    pencil.box(from, 15.0, to - from, std::round(h * 0.56), 3.0, tone(0xff0e1016));
    const double half = keys.unit * (vibraphone ? 0.423 : xylophone ? 0.335 : 0.398);
    const int first = keys.keys.empty() ? 0 : keys.keys.front().midi;
    // The resonators, from the lowest: each stands before the one before it.
    std::vector<const InstrumentKey*> inOrder(static_cast<std::size_t>(keys.count), nullptr);
    for (const InstrumentKey& key : keys.keys) {
        inOrder[static_cast<std::size_t>(key.midi - first)] = &key;
    }
    for (const InstrumentKey* key : inOrder) {
        const double t = static_cast<double>(key->midi - first) / std::max(1, keys.count - 1);
        const double x = key->rect.center().x();
        const double top = key->sharp ? key->rect.top() + 7.0 : low + 4.0;
        const double floor = key->sharp ? middle + 5.0
                                        : std::round(h - 6.0 -
                                                     (xylophone    ? 0.109
                                                      : vibraphone ? 0.135
                                                                   : 0.173) *
                                                         h * t);
        pencil.box(x - half, top, 2.0 * half, floor - top, 2.0, tube);
        pencil.ring(x, floor - 1.0, half, 2.4, tube, QPen(tone(0xff191413), 0.8));
        pencil.ring(x, top, half, 3.3, tone(0xff121418), QPen(tone(0xffa88c60), 1.3));
        if (!key->sharp) {
            pencil.box(x - half, std::max(top, key->rect.bottom() - 3.0), 2.0 * half, 10.0, 1.0,
                       across({tone(0xff0d0e15, 201), tone(0xff000000, 0)}));
        }
    }
    for (const double y : {16.0, middle - 2.0, low + 14.0, std::round(h * 0.686)}) {
        pencil.box(from, y - 5.0, to - from, 10.0, 2.0, rail);
        pencil.line(from, y - 4.0, to, y - 4.0, QPen(tone(0xff878e94), 0.7));
    }
    const QColor core = xylophone    ? tone(0xff7b411d)
                        : vibraphone ? tone(0xff304464)
                                     : tone(0xff693b2c);
    pencil.box(from, middle - 2.0, to - from, 6.0, 1.0, core);
    pencil.line(from, middle - 2.0, to, middle - 2.0, QPen(tone(0xffd7c09b, 154), 1.0));
    const auto joint = [&](double x, double y) {
        pencil.ring(x, y, 3.0, 3.0, bolt(), QPen(tone(0xff302518), 0.6));
        pencil.line(x - 1.5, y + 0.66, x + 1.5, y - 0.66, QPen(tone(0xff1b191e), 0.9));
    };
    double lowestEnd = 0.0;
    double highestEnd = 0.0;
    for (const InstrumentKey& key : keys.keys) {
        if (!key.sharp) {
            lowestEnd = lowestEnd == 0.0 ? key.rect.bottom() : lowestEnd;
            highestEnd = key.rect.bottom();
        }
    }
    for (const bool right : {false, true}) {
        const double x = right ? w - edge + 8.0 : edge - 8.0;
        const double tall = (right ? highestEnd : lowestEnd) - 9.0;
        pencil.box(x - 8.0, 8.0, 16.0, tall, 3.0, support, QPen(tone(0xff070911), 1.0));
        pencil.box(x - 4.0, 9.0, 8.0, tall - 1.0, 2.0, core);
        pencil.line(x - 3.0, 11.0, x - 3.0, tall + 6.0, QPen(tone(0xffffffff, 61), 1.0));
        for (const double y : {16.0, middle, tall}) {
            joint(x, y);
        }
    }
    const QColor cord = vibraphone  ? tone(0xff222b36)
                        : xylophone ? tone(0xffe4b760)
                                    : tone(0xffbc643d);
    for (const bool sharp : {true, false}) {
        for (const double at : {0.19, 0.81}) {
            QPainterPath along;
            double y = 0.0;
            for (const InstrumentKey& key : keys.keys) {
                if (key.sharp != sharp) {
                    continue;
                }
                y = std::round(key.rect.top() + key.rect.height() * at);
                if (along.isEmpty()) {
                    along.moveTo(from, y);
                }
                along.lineTo(key.rect.center().x(), y);
            }
            along.lineTo(to, y);
            pencil.path(along, Qt::NoBrush, QPen(tone(0xff0d0e14), 3.3));
            pencil.path(along, Qt::NoBrush, QPen(cord, 1.8));
        }
    }
    for (const InstrumentKey& key : keys.keys) {
        drawBar(pencil, scene, key, Mark::None);
    }
    if (vibraphone) { // its motor
        const double y = middle - 27.0;
        pencil.box(1.0, y, 21.0, 59.0, 3.0, tone(0xff191c27), QPen(tone(0xff616b80), 1.0));
        pencil.box(4.0, y + 3.0, 15.0, 51.0, 2.0, support);
        pencil.ring(11.0, y + 16.0, 6.0, 6.0, bolt(), QPen(tone(0xff0a0b0f), 1.0));
        pencil.ring(11.0, y + 16.0, 3.0, 3.0, tone(0xff303844));
        pencil.ring(11.0, y + 31.0, 2.0, 2.0, tone(kMint));
        for (int j = 0; j < 4; ++j) {
            pencil.line(6.0, y + 39.0 + j * 3.0, 16.0, y + 39.0 + j * 3.0,
                        QPen(tone(0xff0e1016), 1.4));
        }
    }
}

// ---- Winds and voices --------------------------------------------------------

void drawCell(Pencil& pencil, const InstrumentScene& scene, const InstrumentKey& key, Mark mark) {
    const bool sounds = mark == Mark::Now || mark == Mark::Struck;
    const bool next = mark == Mark::Next;
    const bool voice = scene.shown.kind == InstrumentViewKind::Voice;
    const QColor lit = mark == Mark::Struck ? tone(kMint) : instrumentLit(scene.shown);
    const double w = key.rect.width();
    const double h = key.rect.height();
    const QColor fill = sounds      ? lit
                        : key.sharp ? tone(0xff101116)
                        : voice     ? tone(0xff41424f)
                                    : tone(0xff30323d);
    const QColor ink = sounds      ? inkOn(lit)
                       : next      ? instrumentNext(scene.shown)
                       : key.sharp ? tone(0xffc6c8d6)
                                   : tone(0xfff0f0f6);
    const QColor edge = next        ? instrumentNext(scene.shown)
                        : sounds    ? tone(0xffc0deff)
                        : key.sharp ? tone(0xff42444f)
                                    : tone(0xff515360);
    pencil.box(key.rect.x(), key.rect.y() + 2.0, w, h, 5.0, tone(0xff0e0e14));
    pencil.box(key.rect.x(), key.rect.y(), w, h, 5.0, fill, QPen(edge, next ? 1.6 : 1.0));
    const QString name = labelOf(scene, key.midi);
    if (!name.isEmpty()) {
        pencil.name(key.rect.center().x(), key.rect.center().y(), name,
                    std::clamp((w + 3.0) * 0.31, 10.0, 13.0), ink, endsRaised(name) && w < 30.0);
    }
}

void lightCells(Pencil& pencil, const InstrumentScene& scene) {
    for (const InstrumentKey& key : scene.keys.keys) {
        const Mark mark = markOf(scene, key.midi, 0);
        if (mark == Mark::Now || mark == Mark::Next || mark == Mark::Struck) {
            drawCell(pencil, scene, key, mark);
        }
    }
}

/// The note a wind plays now, or none.
[[nodiscard]] std::optional<int> windNote(const InstrumentScene& scene) {
    if (scene.struck) {
        return scene.struck->midi;
    }
    return scene.shown.active.empty() ? std::nullopt
                                      : std::optional(scene.shown.active.front().midi);
}

/// Where the wind goes in the drawing.
[[nodiscard]] QRectF windPlace(const InstrumentScene& scene, const QSizeF& size) {
    const KeyboardGeometry& keys = scene.keys;
    const bool split = keys.split > 0.0;
    const bool small = keys.width < 740.0;
    const double shownHeight = split ? keys.height : keys.line - 3.0;
    const double beside = small ? 0.0 : std::min(143.0, keys.width * 0.135);
    const double width = split ? keys.split - 24.0 : keys.width - 2.0 * beside - 22.0;
    const double height = shownHeight - (small ? 33.0 : 14.0);
    const double scale =
        std::max(0.05, std::min({width / size.width(), height / size.height(), 1.55}));
    return {0.5 * ((split ? keys.split : keys.width) - size.width() * scale),
            0.5 * (height - size.height() * scale) + 5.0, size.width() * scale,
            size.height() * scale};
}

/// Draws the part `id` of `wind` where it belongs when the whole is in `place`.
void drawPart(QPainter& painter, QSvgRenderer& wind, const QString& id, const QRectF& place) {
    const QRectF whole = wind.viewBoxF();
    const double scale = place.width() / whole.width();
    const QRectF part = wind.boundsOnElement(id);
    wind.render(&painter, id,
                QRectF(place.x() + part.x() * scale, place.y() + part.y() * scale,
                       part.width() * scale, part.height() * scale));
}

void lightWind(Pencil& pencil, const InstrumentScene& scene, QSvgRenderer& wind) {
    const KeyboardGeometry& keys = scene.keys;
    const bool split = keys.split > 0.0;
    const bool small = keys.width < 740.0;
    const bool trumpet = scene.shown.body == Trumpet;
    const int parts = trumpet ? 3 : 6;
    const std::optional<int> now = windNote(scene);
    const std::array<bool, 6> fingers =
        now ? instrumentFingering(scene.shown.body, *now + scene.shown.writtenOffset)
            : std::array<bool, 6>{};
    const QRectF place = windPlace(scene, wind.viewBoxF().size());
    for (int i = 0; i < parts; ++i) {
        const bool down = fingers[static_cast<std::size_t>(i)];
        if (down || trumpet) {
            drawPart(pencil.painter(), wind,
                     (down ? QStringLiteral("key%1") : QStringLiteral("up%1")).arg(i), place);
        }
    }

    const QColor lit = written(scene, instrumentLit(scene.shown));
    const QColor next = written(scene, instrumentNext(scene.shown));
    const std::optional<int> then = scene.options.showNextNotes && !scene.shown.upcoming.empty()
                                        ? std::optional(scene.shown.upcoming.front().midi)
                                        : std::nullopt;
    const auto named = [&](std::optional<int> midi) {
        return !midi                                                  ? QStringLiteral("—")
               : scene.options.labelMode == InstrumentLabelMode::None ? QStringLiteral("♪")
                                                                      : labelOf(scene, *midi, true);
    };
    const auto told = [&](double x, double y, std::optional<int> midi, const QColor& colour,
                          bool lesser) {
        const QString name = named(midi);
        pencil.text(x, y - 7.0, name,
                    std::min(lesser ? 23.0 : 33.0,
                             (lesser ? 111.0 : 140.0) /
                                 std::max(static_cast<double>(name.size()) * 0.72, 2.0)),
                    colour);
        if (midi && scene.options.labelMode != InstrumentLabelMode::Midi) {
            pencil.text(x, y + (lesser ? 13.0 : 19.0), QStringLiteral("MIDI %1").arg(*midi), 11.0,
                        scene.palette.inkSoft, QFont::Medium);
        }
    };
    const auto fingering = [&](double x, double y, double apart) {
        for (int i = 0; i < parts; ++i) {
            const bool down = fingers[static_cast<std::size_t>(i)];
            const double at = x + (i - (parts - 1) / 2.0) * apart +
                              (trumpet ? 0.0
                               : i < 3 ? -5.0
                                       : 5.0);
            const double r = trumpet ? 10.0 : 7.7;
            pencil.ring(at, y, r, r, down ? instrumentLit(scene.shown) : tone(0xff17181e),
                        QPen(down ? tone(0xffbfe4ff) : tone(0xff666b7b), 1.25));
            if (trumpet) {
                pencil.text(at, y, QString::number(i + 1), 11.0,
                            down ? tone(0xff15283a) : tone(0xffd0d1dc));
            } else if (!down) {
                pencil.ring(at, y, 3.0, 3.0, tone(0xff373944));
            }
        }
    };
    if (split) {
        const double column = keys.width - keys.split - 14.0;
        const double centre = keys.split + column / 2.0 + 8.0;
        const double y = (keys.line + 4.0) * 0.48;
        told(keys.split + column * 0.153, y, now, lit, false);
        fingering(centre, y - 6.0, 26.0);
        if (scene.options.showNextNotes) {
            told(keys.split + column * 0.86, y, then, next, true);
        }
        pencil.text(centre, y + 16.0,
                    trumpet ? QCoreApplication::translate("InstrumentView", "Valves")
                            : QCoreApplication::translate("InstrumentView", "Guide fingering"),
                    11.0, scene.palette.inkSoft, QFont::Medium);
    } else if (!small) {
        const double beside = std::min(143.0, keys.width * 0.135);
        const double y = (keys.line - 3.0) / 2.0 - 2.0;
        told(beside * 0.54, y, now, lit, false);
        if (scene.options.showNextNotes) {
            told(keys.width - beside * 0.54, y, then, next, true);
        }
    } else {
        const double y = keys.line - 16.0;
        pencil.text(keys.width * 0.13, y, named(now), 17.0, lit, QFont::Bold);
        fingering(keys.width / 2.0, y, 21.0);
        if (scene.options.showNextNotes) {
            pencil.text(keys.width * 0.87, y, named(then), 14.0, next);
        }
    }
    lightCells(pencil, scene);
}

void lightVoice(Pencil& pencil, const InstrumentScene& scene) {
    const KeyboardGeometry& keys = scene.keys;
    const QColor lit = written(scene, instrumentLit(scene.shown));
    const double head = keys.line - 5.0;
    const double w = keys.width;
    const int sounding = windNote(scene).value_or(60);
    const bool any = scene.shown.lowest <= scene.shown.highest;
    const int low = any ? scene.shown.lowest : sounding;
    const int high = ((any ? scene.shown.highest : sounding) + 1 + 3) / 4 * 4;
    const int apart = std::max(3, (high - low + 1 + 3) / 4);
    const auto yOf = [&](double midi) {
        return 24.0 + (high - midi) * (head - 37.0) / (apart * 4);
    };
    const InstrumentLabelMode names = instrumentNames(scene.options.labelMode);
    QColor faint = scene.palette.inkSoft;
    faint.setAlphaF(0.36F);
    for (int i = 0; i < 5; ++i) {
        const int midi = high - i * apart;
        pencil.line(45.0, yOf(midi), w - 10.0, yOf(midi), QPen(faint, 1.0));
        const QString name = instrumentPitchClassLabel(midi, scene.shown.key, names) +
                             QString::number(scene.shown.key.spell(midi).octave());
        pencil.text(23.0, yOf(midi), name, 10.5, scene.palette.inkSoft, QFont::Medium);
    }
    const std::vector<PassageNote>& notes = scene.shown.passage;
    const auto xOf = [&](const PassageNote& note) {
        return 60.0 + note.at / std::max(1, scene.shown.passageMeasures) * (w - 83.0);
    };
    const auto at = static_cast<std::size_t>(std::max(0, scene.shown.passageAt));
    if (scene.shown.passageAt >= 0) {
        QColor soft = lit;
        soft.setAlpha(112);
        QPen dashed(soft, 1.25);
        dashed.setDashPattern({2.4, 3.2});
        pencil.line(xOf(notes[at]), 5.0, xOf(notes[at]), head - 5.0, dashed);
    }
    QColor shade = lit;
    shade.setAlpha(68);
    QColor none = lit;
    none.setAlpha(5);
    for (std::size_t i = 0; i + 1 < notes.size(); ++i) {
        const QPointF from(xOf(notes[i]), yOf(notes[i].midi));
        const QPointF to(xOf(notes[i + 1]), yOf(notes[i + 1].midi));
        const double half = 0.5 * (from.x() + to.x());
        QPainterPath curve(from);
        curve.cubicTo(QPointF(half, from.y()), QPointF(half, to.y()), to);
        QPainterPath under = curve;
        under.lineTo(to.x(), head - 4.0);
        under.lineTo(from.x(), head - 4.0);
        under.closeSubpath();
        pencil.path(under, across({shade, none}));
        pencil.path(curve, Qt::NoBrush,
                    QPen(i < at && scene.shown.passageAt >= 0 ? lit : tone(0xff9196af), 1.9));
    }
    double free = 0.0; // where the last name ended
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const double x = xOf(notes[i]);
        const double y = yOf(notes[i].midi);
        const bool now = scene.shown.passageAt == static_cast<int>(i);
        if (now) {
            QColor halo = lit;
            halo.setAlpha(51);
            QColor edge = lit;
            edge.setAlpha(92);
            pencil.ring(x, y, 11.0, 11.0, halo, QPen(edge, 1.0));
        }
        pencil.ring(x, y, now ? 6.0 : 4.0, now ? 6.0 : 4.0, now ? lit : tone(0xff9ca2bc),
                    QPen(tone(0xff252737), 1.0));
        const QString name = labelOf(scene, notes[i].midi);
        const double wide = pencil.wide(name, 12.0) + 6.0;
        if (!name.isEmpty() && (now || (w >= 648.0 && x - 0.5 * wide > free))) {
            const double over = y - (now ? 18.0 : 13.0);
            pencil.text(x, over, name, now ? 12.0 : 11.0, now ? lit : scene.palette.ink);
            free = x + 0.5 * wide;
        }
    }
    lightCells(pencil, scene);
}

} // namespace

NeckLook neckLook(const InstrumentSnapshot& shown, const InstrumentViewOptions& options) {
    constexpr std::array<NeckLook, 4> kStyles{{
        {.material = 2, .strings = 1, .even = true},
        {},
        {.material = 3, .inlay = 2, .numbersBelow = true},
        {.material = 4, .inlay = 3, .strings = 2, .even = true},
    }};
    NeckLook look;
    if (options.style >= 0) {
        look = kStyles[static_cast<std::size_t>(options.style) % kStyles.size()];
    } else if (shown.body == Bass) {
        look = {.material = 2, .inlay = 1};
    } else if (shown.body == Fretless) {
        look = {.material = 2, .strings = 1};
    } else if (shown.body == Folk) {
        look = {.numbersBelow = shown.openStringMidis.size() == 4};
    }
    if (shown.body == Fretless) {
        look.inlay = 4;
    }
    if (options.material >= 0) {
        look.material = options.material;
    }
    return look;
}

QColor instrumentLit(const InstrumentSnapshot& shown) {
    switch (shown.body) {
    case Guitar:
    case Piano:
        return tone(kLilac);
    case Bass:
        return tone(kMint);
    case Fretless:
        return tone(!shown.openStringMidis.empty() && shown.openStringMidis.back() < 36 ? kMint
                                                                                        : kSky);
    default:
        return tone(kSky);
    }
}

QColor instrumentNext(const InstrumentSnapshot& shown) {
    return tone(instrumentLit(shown) == tone(kMint) ? kLilac : kMint);
}

/// All that the picture of what does not sound depends on.
struct InstrumentArt::Still {
    InstrumentViewKind kind{};
    InstrumentBody body{};
    int capo = 0;
    InstrumentViewOptions options{};
    std::array<QString, 12> names{};
    core::KeySignature key{}; ///< spells the open strings
    FretboardGeometry neck{};
    KeyboardGeometry keys{};
    InstrumentPalette palette{};
    QSizeF view{};
    QPointF origin{};
    double scale = 1.0;
    double ratio = 1.0;

    explicit Still(const InstrumentScene& scene)
        : kind(scene.shown.kind), body(scene.shown.body), capo(scene.shown.capo),
          options(scene.options), names(scene.shown.pitchClassLabels), key(scene.shown.key),
          neck(scene.neck), keys(scene.keys), palette(scene.palette), view(scene.view),
          origin(scene.origin), scale(scene.scale), ratio(scene.ratio) {}
    friend bool operator==(const Still&, const Still&) = default;
};

InstrumentArt::InstrumentArt() = default;
InstrumentArt::~InstrumentArt() = default;

void InstrumentArt::paint(QPainter& painter, const InstrumentScene& scene) {
    const InstrumentViewKind kind = scene.shown.kind;
    if (kind == InstrumentViewKind::Wind && windBody_ != scene.shown.body) {
        const QString file = scene.shown.body == Flute       ? QStringLiteral("flute")
                             : scene.shown.body == Clarinet  ? QStringLiteral("clarinet")
                             : scene.shown.body == Saxophone ? QStringLiteral("saxophone")
                                                             : QStringLiteral("trumpet");
        wind_ =
            std::make_unique<QSvgRenderer>(QStringLiteral(":/instruments-art/%1.svg").arg(file));
        windBody_ = scene.shown.body;
    }
    const auto place = [&scene](QPainter& on) {
        on.setRenderHint(QPainter::Antialiasing, true);
        on.scale(scene.scale, scene.scale);
        on.translate(scene.origin);
    };
    auto now = std::make_unique<Still>(scene);
    if (!made_ || *made_ != *now) {
        const QSize pixels = (scene.view * scene.ratio).toSize().expandedTo({1, 1});
        if (still_.size() != pixels) {
            still_ = QImage(pixels, QImage::Format_RGB32);
        }
        still_.setDevicePixelRatio(scene.ratio);
        QRadialGradient light(0.5 * scene.view.width(), 0.5 * scene.view.height(),
                              0.6 * scene.view.width());
        light.setColorAt(0.0, scene.palette.surface);
        light.setColorAt(1.0, scene.palette.bar);
        QPainter on(&still_);
        on.fillRect(QRectF(QPointF(), scene.view), light);
        place(on);
        Pencil pencil(on, scene.palette.font);
        switch (kind) {
        case InstrumentViewKind::Fretboard:
            drawNeck(pencil, scene);
            break;
        case InstrumentViewKind::Keyboard:
            drawPiano(pencil, scene);
            break;
        case InstrumentViewKind::Bars:
            drawBars(pencil, scene);
            break;
        case InstrumentViewKind::Wind:
            drawPart(on, *wind_, QStringLiteral("body"),
                     windPlace(scene, wind_->viewBoxF().size()));
            if (scene.keys.split > 0.0) {
                pencil.line(scene.keys.split, 20.0, scene.keys.split, scene.keys.height - 20.0,
                            QPen(scene.palette.line, 1.0));
            }
            [[fallthrough]];
        case InstrumentViewKind::Voice:
            for (const InstrumentKey& key : scene.keys.keys) {
                drawCell(pencil, scene, key, Mark::None);
            }
            break;
        case InstrumentViewKind::None:
            break;
        }
        made_ = std::move(now);
    }
    painter.drawImage(QPointF(), still_);

    painter.save();
    place(painter);
    Pencil pencil(painter, scene.palette.font);
    switch (kind) {
    case InstrumentViewKind::Fretboard:
        lightNeck(pencil, scene);
        break;
    case InstrumentViewKind::Keyboard:
        lightPiano(pencil, scene);
        break;
    case InstrumentViewKind::Bars:
        for (const InstrumentKey& key : scene.keys.keys) {
            if (const Mark mark = markOf(scene, key.midi, 0); mark != Mark::None) {
                drawBar(pencil, scene, key, mark);
            }
        }
        break;
    case InstrumentViewKind::Wind:
        lightWind(pencil, scene, *wind_);
        break;
    case InstrumentViewKind::Voice:
        lightVoice(pencil, scene);
        break;
    case InstrumentViewKind::None:
        break;
    }
    if (scene.under && scene.under->string == 0) {
        const auto key =
            std::ranges::find(scene.keys.keys, scene.under->midi, &InstrumentKey::midi);
        if (key != scene.keys.keys.end()) {
            const QColor lit = instrumentLit(scene.shown);
            QColor wash = lit;
            wash.setAlphaF(0.2F);
            pencil.box(key->rect.x(), key->rect.y(), key->rect.width(), key->rect.height(), 4.0,
                       wash, QPen(lit, 1.3));
        }
    }
    painter.restore();
}

} // namespace ghostnote::app
