// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_painter.hpp"

#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/tried_marks.hpp>

#include "score_style.hpp"
#include <QCoreApplication>
#include <QFile>
#include <QFont>
#include <QHash>
#include <QList>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRawFont>
#include <QRectF>
#include <QResource>
#include <QStringList>
#include <QThreadStorage>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

using notation::DisplayList;

// One em of the music font is four staff spaces (SMuFL).
constexpr double kStaffSpacesPerEm = 4.0;

QPointF at(const notation::Point& p, double scale) {
    return {p.x * scale, p.y * scale};
}

QColor dimmedInk(const QColor& paper, const QColor& ink) {
    if (!paper.isValid() || !ink.isValid()) {
        return ink;
    }
    const bool darkPaper = paper.lightnessF() < 0.5F;
    const float t = darkPaper ? 0.42F : 0.50F;
    return QColor::fromRgbF(paper.redF() + (ink.redF() - paper.redF()) * t,
                            paper.greenF() + (ink.greenF() - paper.greenF()) * t,
                            paper.blueF() + (ink.blueF() - paper.blueF()) * t, ink.alphaF());
}

struct PaintInk {
    QColor full;
    QColor faded;
    QColor tried;
    QColor styled; // of what the playing style decides (ADR-0495)
    int activeVoice = 0;
    std::array<QColor, 3> voices{};
    std::array<QColor, notation::kSymbolKindCount> symbols{};
    bool coloured = false; // any of `symbols` is valid

    [[nodiscard]] const QColor& of(notation::Role role, std::uint8_t voice) const noexcept {
        if (voice == notation::kTriedVoice) {
            return tried;
        }
        if (activeVoice > 0 && voice > 0 && static_cast<int>(voice) != activeVoice) {
            return faded;
        }
        if (role == notation::Role::PlayedStroke) {
            return styled;
        }
        if (coloured) {
            const auto kind = notation::symbolKind(role);
            if (kind && symbols[static_cast<std::size_t>(*kind)].isValid()) {
                return symbols[static_cast<std::size_t>(*kind)];
            }
        }
        return activeVoice == 0 && voice >= 2 && voice <= 4 && voices[voice - 2U].isValid()
                   ? voices[voice - 2U]
                   : full;
    }
};

// The inks of `colours`, those of the symbols as they read on its paper.
PaintInk inkOf(const ScoreColours& colours) {
    PaintInk ink{
        .full = colours.ink,
        .faded = colours.activeVoice > 0 ? dimmedInk(colours.paper, colours.ink) : colours.ink,
        .tried = colours.tried.isValid() ? colours.tried : colours.ink,
        .styled = dimmedInk(colours.paper, colours.ink),
        .activeVoice = colours.activeVoice,
        .voices = colours.voiceInks,
    };
    const std::uint32_t paper = colours.paper.rgb() & 0xffffffU;
    for (const notation::SymbolKind kind : notation::kSymbolKinds) {
        if (const auto rgb = colours.symbols[kind].on(paper)) {
            ink.symbols[static_cast<std::size_t>(kind)] = QColor::fromRgb(*rgb);
            ink.coloured = true;
        }
    }
    return ink;
}

// A face of the text font from its bytes or, without them, the system's
// sans-serif in that face.
QRawFont textFont(const ScoreFonts& fonts, notation::TextFace face) {
    const QByteArray& bytes = face == notation::TextFace::Italic ? fonts.italic
                              : face == notation::TextFace::Bold ? fonts.bold
                                                                 : fonts.text;
    if (!bytes.isEmpty()) {
        QRawFont font(bytes, 1.0, QFont::PreferNoHinting);
        if (font.isValid()) {
            return font;
        }
    }
    QFont font;
    font.setFamilies(
        {QStringLiteral("Arial"), QStringLiteral("Helvetica"), QStringLiteral("Liberation Sans")});
    font.setStyleHint(QFont::SansSerif);
    font.setItalic(face == notation::TextFace::Italic);
    font.setBold(face == notation::TextFace::Bold);
    return QRawFont::fromFont(font);
}

QByteArray readAll(const QString& path) {
    if (path.startsWith(QStringLiteral(":/"))) {
        const QResource resource(path);
        if (resource.isValid() && resource.compressionAlgorithm() == QResource::NoCompression &&
            resource.data() != nullptr && resource.size() > 0) {
            // Uncompressed resources stay mapped in static storage for the process lifetime.
            return QByteArray::fromRawData(reinterpret_cast<const char*>(resource.data()),
                                           static_cast<qsizetype>(resource.size()));
        }
    }
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Glyph outlines of one font at one size, each made once. Glyphs are painted
// as outlines rather than through the platform's glyph cache: that works the
// same on every platform, on worker threads and without a screen. Each glyph
// is filled on its own: Qt's rasteriser fills many small paths several times
// faster than one large path holding them all (docs/performance.md).
class Outlines {
public:
    explicit Outlines(QRawFont font) : font_(std::move(font)) {}

    [[nodiscard]] const QRawFont& font() const { return font_; }

    // Fills glyph `index` with its origin at `origin`, `size` times as large.
    void fill(QPainter& painter, quint32 index, const QPointF& origin, const QColor& ink,
              double size = 1.0, double stroke = 0.0) {
        auto found = outlines_.find(index);
        if (found == outlines_.end()) {
            found = outlines_.insert(index, font_.pathForGlyph(index));
        }
        if (found->isEmpty()) {
            return;
        }
        if (size == 1.0) {
            const auto path = found->translated(origin);
            painter.fillPath(path, ink);
            if (stroke > 0.0) {
                painter.strokePath(path, QPen(ink, stroke));
            }
            return;
        }
        QTransform transform;
        transform.translate(origin.x(), origin.y());
        transform.scale(size, size);
        painter.fillPath(transform.map(*found), ink);
    }

private:
    QRawFont font_;
    QHash<quint32, QPainterPath> outlines_;
};

enum class FontSlot : std::uint8_t { Music, Regular, Italic, Bold };

FontSlot textSlot(notation::TextFace face) noexcept {
    switch (face) {
    case notation::TextFace::Regular:
        return FontSlot::Regular;
    case notation::TextFace::Italic:
        return FontSlot::Italic;
    case notation::TextFace::Bold:
        return FontSlot::Bold;
    }
    return FontSlot::Regular;
}

struct FontCacheKey {
    std::uint64_t painterId = 0;
    FontSlot slot = FontSlot::Music;
    long long quantizedPixelSize = 0;

    friend bool operator==(const FontCacheKey&, const FontCacheKey&) = default;
};

struct BaseFontKey {
    std::uint64_t painterId = 0;
    FontSlot slot = FontSlot::Regular;

    friend bool operator==(const BaseFontKey&, const BaseFontKey&) = default;
};

bool isCacheablePixelSize(double pixelSize) noexcept {
    return std::isfinite(pixelSize) && pixelSize > 0.0 && pixelSize < 1e9;
}

// Per-thread bounded LRU cache of QRawFont instances and their glyph outlines.
// QRawFont is affine to the thread that created it, so keeping one cache per
// thread avoids locking and cross-thread QRawFont use while reusing fonts and
// outlines across pages, bands, and edits.
class ThreadFontCache {
public:
    static constexpr std::size_t kMaxFaces = ScorePainter::kMaxThreadCacheFaces;
    static constexpr std::size_t kMaxBaseFonts = 12;

    std::shared_ptr<Outlines> findOrCreateMusic(std::uint64_t painterId,
                                                const QByteArray& musicBytes, double pixelSize) {
        if (musicBytes.isEmpty() || !isCacheablePixelSize(pixelSize)) {
            return nullptr;
        }
        const FontCacheKey key{painterId, FontSlot::Music, std::llround(pixelSize * 64.0)};
        if (auto existing = findFace(key)) {
            return existing;
        }
        QRawFont font(musicBytes, pixelSize, QFont::PreferNoHinting);
        if (!font.isValid()) {
            return nullptr;
        }
        return insertFace(key, std::make_shared<Outlines>(std::move(font)));
    }

    std::shared_ptr<Outlines> findOrCreateText(std::uint64_t painterId, const ScoreFonts& fonts,
                                               notation::TextFace textFace, double pixelSize) {
        if (!isCacheablePixelSize(pixelSize)) {
            return nullptr;
        }
        const FontSlot slot = textSlot(textFace);
        const FontCacheKey key{painterId, slot, std::llround(pixelSize * 64.0)};
        if (auto existing = findFace(key)) {
            return existing;
        }
        QRawFont font = findOrCreateBaseText(painterId, fonts, textFace, slot);
        if (!font.isValid()) {
            return nullptr;
        }
        font.setPixelSize(pixelSize);
        return insertFace(key, std::make_shared<Outlines>(std::move(font)));
    }

    void clear() noexcept {
        faces_.clear();
        baseFonts_.clear();
    }

    [[nodiscard]] std::size_t size() const noexcept { return faces_.size(); }

private:
    struct FaceEntry {
        FontCacheKey key;
        std::shared_ptr<Outlines> outlines;
    };
    struct BaseEntry {
        BaseFontKey key;
        QRawFont font;
    };

    std::shared_ptr<Outlines> findFace(const FontCacheKey& key) {
        for (std::size_t i = 0; i < faces_.size(); ++i) {
            if (faces_[i].key == key) {
                if (i > 0) {
                    const auto it = faces_.begin() + static_cast<std::ptrdiff_t>(i);
                    std::rotate(faces_.begin(), it, it + 1);
                }
                return faces_.front().outlines;
            }
        }
        return nullptr;
    }

    std::shared_ptr<Outlines> insertFace(const FontCacheKey& key,
                                         std::shared_ptr<Outlines> outlines) {
        if (faces_.size() >= kMaxFaces) {
            faces_.pop_back();
        }
        faces_.insert(faces_.begin(), FaceEntry{key, outlines});
        return outlines;
    }

    QRawFont findOrCreateBaseText(std::uint64_t painterId, const ScoreFonts& fonts,
                                  notation::TextFace textFace, FontSlot slot) {
        const BaseFontKey key{painterId, slot};
        for (std::size_t i = 0; i < baseFonts_.size(); ++i) {
            if (baseFonts_[i].key == key) {
                if (i > 0) {
                    const auto it = baseFonts_.begin() + static_cast<std::ptrdiff_t>(i);
                    std::rotate(baseFonts_.begin(), it, it + 1);
                }
                return baseFonts_.front().font;
            }
        }
        QRawFont base = textFont(fonts, textFace);
        if (!base.isValid()) {
            return base;
        }
        if (baseFonts_.size() >= kMaxBaseFonts) {
            baseFonts_.pop_back();
        }
        baseFonts_.insert(baseFonts_.begin(), BaseEntry{key, base});
        return base;
    }

    std::vector<FaceEntry> faces_;
    std::vector<BaseEntry> baseFonts_;
};

QThreadStorage<ThreadFontCache>& threadFontStorage() {
    static QThreadStorage<ThreadFontCache> storage;
    static std::once_flag registered;
    std::call_once(registered, [] {
        if (QCoreApplication::instance() != nullptr) {
            qAddPostRoutine([] {
                if (storage.hasLocalData()) {
                    storage.localData().clear();
                }
            });
        }
    });
    return storage;
}

ThreadFontCache& threadFontCache() {
    return threadFontStorage().localData();
}

std::uint64_t nextPainterId() noexcept {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

struct RenderTicket {
    const std::atomic<std::uint64_t>* current = nullptr;
    std::uint64_t expected = 0;

    [[nodiscard]] bool cancelled() const noexcept {
        return current != nullptr && current->load(std::memory_order_acquire) != expected;
    }
};

constexpr std::size_t kCancelCheckInterval = 64;

void paintLines(QPainter& painter, const DisplayList& list, double scale,
                const ScoreColours& colours, const PaintInk& ink, notation::ScoreStyle style,
                RenderTicket ticket) {
    const QColor& staff = colours.staff.isValid() ? colours.staff : colours.ink;
    const bool lightPaper = colours.staff.isValid() && colours.paper.lightnessF() > 0.5F;
    QPen pen(ink.full);
    pen.setCapStyle(Qt::FlatCap);
    std::size_t count = 0;
    for (const notation::LineItem& line : list.lines) {
        if ((count++ % kCancelCheckInterval) == 0U && ticket.cancelled()) {
            return;
        }
        pen.setColor(line.role == notation::Role::StaffLine ? staff
                                                            : ink.of(line.role, line.voice));
        pen.setWidthF(style.width(line, lightPaper) * scale);
        if (line.dash > 0.0 && line.thickness > 0.0) {
            // Dash patterns are in pen widths.
            const double dash = line.dash / line.thickness;
            pen.setDashPattern({dash, dash});
        } else {
            pen.setStyle(Qt::SolidLine);
        }
        painter.setPen(pen);
        if (line.role == notation::Role::StaffLine && style.handStaff()) {
            const auto controls = notation::ScoreStyle::staffControls(line);
            QPainterPath path(at(line.from, scale));
            path.cubicTo(at(controls[0], scale), at(controls[1], scale), at(line.to, scale));
            painter.strokePath(path, pen);
        } else {
            painter.drawLine(at(line.from, scale), at(line.to, scale));
        }
    }
    painter.setPen(Qt::NoPen);
}

void paintBeams(QPainter& painter, const DisplayList& list, double scale, const PaintInk& ink,
                notation::ScoreStyle style, RenderTicket ticket) {
    const QColor* current = &ink.full;
    painter.setBrush(*current);
    std::size_t count = 0;
    for (const notation::BeamItem& beam : list.beams) {
        if ((count++ % kCancelCheckInterval) == 0U && ticket.cancelled()) {
            return;
        }
        const QColor& target = ink.of(notation::Role::Beam, beam.voice);
        if (&target != current) {
            current = &target;
            painter.setBrush(*current);
        }
        const notation::BeamQuad quad = notation::beamQuad(beam, style.beamWidth(beam.thickness));
        const std::array<QPointF, 4> corners{at(quad.corners[0], scale), at(quad.corners[1], scale),
                                             at(quad.corners[2], scale),
                                             at(quad.corners[3], scale)};
        painter.drawPolygon(corners.data(), static_cast<int>(corners.size()));
    }
}

void paintGlyphs(QPainter& painter, const DisplayList& list, double scale, std::uint64_t painterId,
                 const QByteArray& musicFont, const PaintInk& ink, const ScoreArtwork* art,
                 RenderTicket ticket) {
    if (list.glyphs.empty() || ticket.cancelled()) {
        return;
    }
    if (art) {
        std::shared_ptr<Outlines> fallback;
        std::size_t count = 0;
        for (const auto& item : list.glyphs) {
            if ((count++ % kCancelCheckInterval) == 0U && ticket.cancelled()) {
                return;
            }
            const auto& path = art->symbols[static_cast<std::size_t>(item.glyph)];
            const auto origin = at(item.origin, scale);
            if (!path.isEmpty()) {
                QTransform transform;
                transform.translate(origin.x(), origin.y());
                transform.scale(scale * item.scale, scale * item.scale);
                painter.fillPath(transform.map(path), ink.of(item.role, item.voice));
            } else {
                if (!fallback) {
                    fallback = threadFontCache().findOrCreateMusic(painterId, musicFont,
                                                                   kStaffSpacesPerEm * scale);
                }
                if (fallback) {
                    const auto indexes = fallback->font().glyphIndexesForString(
                        QString(QChar(static_cast<char16_t>(notation::codepoint(item.glyph)))));
                    if (!indexes.empty()) {
                        fallback->fill(painter, indexes.front(), origin,
                                       ink.of(item.role, item.voice), item.scale);
                    }
                }
            }
        }
        return;
    }
    const std::shared_ptr<Outlines> outlines =
        threadFontCache().findOrCreateMusic(painterId, musicFont, kStaffSpacesPerEm * scale);
    if (!outlines || ticket.cancelled()) {
        return;
    }
    QString text;
    text.reserve(static_cast<qsizetype>(list.glyphs.size()));
    for (const notation::GlyphItem& glyph : list.glyphs) {
        // SMuFL code points are in the Basic Multilingual Plane.
        text.append(QChar(static_cast<char16_t>(notation::codepoint(glyph.glyph))));
    }
    const QList<quint32> indexes = outlines->font().glyphIndexesForString(text);
    if (static_cast<std::size_t>(indexes.size()) != list.glyphs.size()) {
        return;
    }
    for (std::size_t i = 0; i < list.glyphs.size(); ++i) {
        if ((i % kCancelCheckInterval) == 0U && ticket.cancelled()) {
            return;
        }
        const notation::GlyphItem& item = list.glyphs[i];
        outlines->fill(painter, indexes[static_cast<qsizetype>(i)], at(item.origin, scale),
                       ink.of(item.role, item.voice), item.scale);
    }
}

// Knockouts first, then the letters, so that a knockout never clips a
// neighbouring text. Fonts and outlines come from the thread's cache and stay
// pinned for the duration of this call.
void paintTexts(QPainter& painter, const DisplayList& list, double scale, std::uint64_t painterId,
                const ScoreFonts& fonts, const ScoreColours& colours, const PaintInk& ink,
                const ScoreArtwork* art, RenderTicket ticket) {
    if (list.texts.empty() || ticket.cancelled()) {
        return;
    }
    ThreadFontCache& cache = threadFontCache();
    std::vector<std::shared_ptr<Outlines>> pinned;
    struct Letter {
        Outlines* outlines;
        quint32 index;
        QPointF origin;
        QColor color;
        bool fret;
    };
    std::vector<Letter> letters;
    letters.reserve(list.texts.size() * 2);
    std::size_t count = 0;
    for (const notation::TextItem& item : list.texts) {
        if (item.role == notation::Role::MeasureNumber && !colours.measureNumbers) {
            continue;
        }
        if ((count++ % kCancelCheckInterval) == 0U && ticket.cancelled()) {
            return;
        }
        if (art && art->chords) {
            if (const auto run = notation::chordRun(item, *art->chords)) {
                double x = run->left;
                for (const char c : item.text) {
                    const auto index = static_cast<unsigned char>(c);
                    QTransform transform;
                    transform.translate(x * scale, item.origin.y * scale);
                    transform.scale(run->xScale * scale, run->yScale * scale);
                    painter.fillPath(transform.map(art->letters[index]),
                                     ink.of(item.role, item.voice));
                    x += art->chords->letters[index].advance * run->xScale;
                }
                continue;
            }
        }
        const std::shared_ptr<Outlines> outlines =
            cache.findOrCreateText(painterId, fonts, item.face, item.size * scale);
        if (!outlines) {
            continue;
        }
        if (std::ranges::none_of(pinned, [&](const std::shared_ptr<Outlines>& entry) {
                return entry.get() == outlines.get();
            })) {
            pinned.push_back(outlines);
        }
        const QList<quint32> indexes = outlines->font().glyphIndexesForString(
            QString::fromUtf8(item.text.data(), static_cast<qsizetype>(item.text.size())));
        const QList<QPointF> advances =
            outlines->font().advancesForGlyphIndexes(indexes, QRawFont::KernedAdvances);
        double width = 0.0;
        for (const QPointF& advance : advances) {
            width += advance.x();
        }
        const QPointF origin = at(item.origin, scale);
        const double left = notation::textLeft(origin.x(), width, item.align);
        if (item.knockout) {
            const notation::Rect box =
                notation::textKnockoutBox(left, origin.y(), width, item.size * scale);
            painter.fillRect(QRectF(box.x, box.y, box.width, box.height), colours.paper);
        }
        const QColor& color = ink.of(item.role, item.voice);
        double x = left;
        for (qsizetype i = 0; i < indexes.size() && i < advances.size(); ++i) {
            letters.push_back({outlines.get(), indexes[i], QPointF(x, origin.y()), color,
                               item.role == notation::Role::FretNumber && colours.staff.isValid()});
            x += advances[i].x();
        }
    }
    count = 0;
    for (const Letter& letter : letters) {
        if ((count++ % kCancelCheckInterval) == 0U && ticket.cancelled()) {
            return;
        }
        letter.outlines->fill(painter, letter.index, letter.origin, letter.color, 1.0,
                              letter.fret ? 0.03 * scale : 0.0);
    }
}

void paintCurves(QPainter& painter, const DisplayList& list, double scale, const PaintInk& ink,
                 notation::ScoreStyle style, RenderTicket ticket) {
    const QColor* current = &ink.full;
    painter.setBrush(*current);
    std::size_t count = 0;
    for (const notation::CurveItem& curve : list.curves) {
        if ((count++ % kCancelCheckInterval) == 0U && ticket.cancelled()) {
            return;
        }
        const QColor& target = ink.of(curve.role, curve.voice);
        if (&target != current) {
            current = &target;
            painter.setBrush(*current);
        }
        QPainterPath path(at(curve.from, scale));
        const double thickness = style.curveWidth(curve);
        const auto lens = notation::curveLens(curve, thickness);
        if (!lens) {
            path.cubicTo(at(curve.control1, scale), at(curve.control2, scale), at(curve.to, scale));
            QPen pen(*current, thickness * scale);
            pen.setCapStyle(Qt::FlatCap);
            painter.strokePath(path, pen);
            continue;
        }
        path.cubicTo(at(lens->upper1, scale), at(lens->upper2, scale), at(curve.to, scale));
        path.cubicTo(at(lens->lower1, scale), at(lens->lower2, scale), at(curve.from, scale));
        path.closeSubpath();
        QPen pen(*current, curve.endThickness * scale);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.drawPath(path);
        painter.setPen(Qt::NoPen);
    }
}

void paintPolygons(QPainter& painter, const DisplayList& list, double scale, const PaintInk& ink,
                   RenderTicket ticket) {
    const QColor* current = &ink.full;
    painter.setBrush(*current);
    std::size_t count = 0;
    for (const notation::PolygonItem& polygon : list.polygons) {
        if ((count++ % kCancelCheckInterval) == 0U && ticket.cancelled()) {
            return;
        }
        const QColor& target = ink.of(polygon.role, polygon.voice);
        if (&target != current) {
            current = &target;
            painter.setBrush(*current);
        }
        QPolygonF points;
        points.reserve(static_cast<qsizetype>(polygon.points.size()));
        for (const notation::Point& p : polygon.points) {
            points.append(at(p, scale));
        }
        painter.drawPolygon(points);
    }
}

void paintWithTicket(QPainter& painter, const DisplayList& list, double scale,
                     std::uint64_t painterId, const ScoreFonts& fonts, const ScoreColours& colours,
                     notation::ScoreStyle style, RenderTicket ticket) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colours.ink);
    const PaintInk ink = inkOf(colours);
    // The order of the SVG writer: knockouts clear lines and glyphs, curves
    // and polygons go on top.
    const auto* art = ScoreArtwork::forFace(style.face);
    paintLines(painter, list, scale, colours, ink, style, ticket);
    if (!ticket.cancelled()) {
        paintBeams(painter, list, scale, ink, style, ticket);
    }
    if (!ticket.cancelled()) {
        paintGlyphs(painter, list, scale, painterId, fonts.music, ink, art, ticket);
    }
    if (!ticket.cancelled()) {
        paintTexts(painter, list, scale, painterId, fonts, colours, ink, art, ticket);
    }
    if (!ticket.cancelled()) {
        paintCurves(painter, list, scale, ink, style, ticket);
    }
    if (!ticket.cancelled()) {
        paintPolygons(painter, list, scale, ink, ticket);
    }
    painter.restore();
}

QImage renderWithTicket(const DisplayList& list, double scale, double devicePixelRatio,
                        std::uint64_t painterId, const ScoreFonts& fonts,
                        const ScoreColours& colours, notation::ScoreStyle style,
                        RenderTicket ticket) {
    if (ticket.cancelled()) {
        return {};
    }
    // Painted in device pixels so that glyphs get their real size, not a
    // scaled-up small one.
    const double pixels = scale * devicePixelRatio;
    const int width = std::max(1, static_cast<int>(std::ceil(list.width * pixels)));
    const int height = std::max(1, static_cast<int>(std::ceil((list.bottom - list.top) * pixels)));
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    if (ticket.cancelled()) {
        return {};
    }
    image.fill(colours.paper);
    if (ticket.cancelled()) {
        return {};
    }
    {
        QPainter painter(&image);
        painter.translate(0.0, -list.top * pixels);
        paintWithTicket(painter, list, pixels, painterId, fonts, colours, style, ticket);
    }
    if (ticket.cancelled()) {
        return {};
    }
    image.setDevicePixelRatio(devicePixelRatio);
    return image;
}

} // namespace

ScoreFonts ScoreFonts::fromDirectory(const QString& directory) {
    return ScoreFonts{.music = readAll(directory + QStringLiteral("/Bravura.otf")),
                      .text = readAll(directory + QStringLiteral("/Arimo.ttf")),
                      .italic = readAll(directory + QStringLiteral("/Arimo-Italic.ttf")),
                      .bold = readAll(directory + QStringLiteral("/Arimo-Bold.ttf"))};
}

ScorePainter::ScorePainter(ScoreFonts fonts) : fonts_(std::move(fonts)), id_(nextPainterId()) {}

bool ScorePainter::isValid() const {
    return QRawFont(fonts_.music, kStaffSpacesPerEm).isValid();
}

std::size_t ScorePainter::threadCacheSize() {
    auto& storage = threadFontStorage();
    return storage.hasLocalData() ? storage.localData().size() : 0;
}

void ScorePainter::paint(QPainter& painter, const DisplayList& list, double scale,
                         const ScoreColours& colours, notation::ScoreStyle style) const {
    paintWithTicket(painter, list, scale, id_, fonts_, colours, style, RenderTicket{});
}

QImage ScorePainter::render(const DisplayList& list, double scale, double devicePixelRatio,
                            const ScoreColours& colours, notation::ScoreStyle style) const {
    return renderWithTicket(list, scale, devicePixelRatio, id_, fonts_, colours, style,
                            RenderTicket{});
}

QImage ScorePainter::render(const DisplayList& list, double scale, double devicePixelRatio,
                            const ScoreColours& colours, notation::ScoreStyle style,
                            const std::atomic<std::uint64_t>& ticket,
                            std::uint64_t expected) const {
    return renderWithTicket(list, scale, devicePixelRatio, id_, fonts_, colours, style,
                            RenderTicket{&ticket, expected});
}

} // namespace ghostnote::app
