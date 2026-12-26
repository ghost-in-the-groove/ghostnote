// SPDX-License-Identifier: AGPL-3.0-or-later
// How the lower panel's instruments look (ADR-0497): the wood, the metal and the
// keys, and over them the notes that sound and the next ones.
#pragma once

#include "instrument_view.hpp"
#include <QColor>
#include <QFont>
#include <QImage>
#include <QPointF>
#include <QSizeF>

#include <memory>
#include <optional>
#include <vector>

class QPainter;
class QSvgRenderer;

namespace ghostnote::app {

/// How a neck is built in one of its styles.
struct NeckLook {
    int material = 0; ///< rosewood, maple, ebony, walnut or a plain colour
    int inlay = 0;    ///< dots, blocks, trapezoids, diamonds or none
    int strings = 0;  ///< of their gauge, all alike or each of its colour
    bool even = false;
    bool numbersBelow = false;
};
[[nodiscard]] NeckLook neckLook(const InstrumentSnapshot& shown,
                                const InstrumentViewOptions& options);

/// The colour of what sounds on `shown`'s instrument, and of what comes next.
[[nodiscard]] QColor instrumentLit(const InstrumentSnapshot& shown);
[[nodiscard]] QColor instrumentNext(const InstrumentSnapshot& shown);

/// What the theme gives the drawing around the instrument.
struct InstrumentPalette {
    QColor bar{Qt::lightGray};
    QColor surface{Qt::white};
    QColor ink{Qt::black};
    QColor inkSoft{Qt::darkGray};
    QColor line{Qt::gray};
    std::vector<QColor> strings{};
    QFont font{};

    [[nodiscard]] bool dark() const { return surface.lightnessF() < 0.5F; }
    friend bool operator==(const InstrumentPalette&, const InstrumentPalette&) = default;
};

/// A place on the instrument: `string` is 0 without a neck.
struct InstrumentPlace {
    int midi = 60;
    int string = 0;
    int fret = -1;

    friend bool operator==(const InstrumentPlace&, const InstrumentPlace&) = default;
};

/// What one painting is of.
struct InstrumentScene {
    const InstrumentSnapshot& shown;
    const InstrumentViewOptions& options;
    const FretboardGeometry& neck;
    const KeyboardGeometry& keys;
    const InstrumentPalette& palette;
    QSizeF view{};    ///< of the item
    QPointF origin{}; ///< of the drawing in it, before `scale`
    double scale = 1.0;
    double ratio = 1.0;                      ///< device pixels in one of the view's
    std::optional<InstrumentPlace> struck{}; ///< just pressed
    std::optional<InstrumentPlace> under{};  ///< under the pointer
};

/// Paints a scene. What does not sound is kept in one picture until it changes,
/// so that a note costs its own marks.
class InstrumentArt {
public:
    InstrumentArt();
    ~InstrumentArt();
    InstrumentArt(const InstrumentArt&) = delete;
    InstrumentArt& operator=(const InstrumentArt&) = delete;

    void paint(QPainter& painter, const InstrumentScene& scene);

private:
    struct Still;

    QImage still_;
    std::unique_ptr<Still> made_; ///< what `still_` was painted of
    std::unique_ptr<QSvgRenderer> wind_;
    InstrumentBody windBody_ = InstrumentBody::None;
};

} // namespace ghostnote::app
