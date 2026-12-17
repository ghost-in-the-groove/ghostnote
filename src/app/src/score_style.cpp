// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_style.hpp"

#include <QByteArray>
#include <QResource>

#include <memory>
#include <mutex>

namespace ghostnote::app {
namespace {

QByteArray asset(std::string_view name, const QString& extension) {
    const QResource resource(QStringLiteral(":/fonts/") + QString::fromLatin1(name.data()) +
                             extension);
    return resource.uncompressedData();
}

std::span<const std::uint8_t> bytes(const QByteArray& data) {
    return {reinterpret_cast<const std::uint8_t*>(data.constData()),
            static_cast<std::size_t>(data.size())};
}

QPainterPath pathFor(const std::vector<notation::OutlineStep>& steps) {
    QPainterPath path;
    using Kind = notation::OutlineStep::Kind;
    for (const auto& step : steps) {
        switch (step.kind) {
        case Kind::Move:
            path.moveTo(step.to.x, -step.to.y);
            break;
        case Kind::Line:
            path.lineTo(step.to.x, -step.to.y);
            break;
        case Kind::Curve:
            path.cubicTo(step.control1.x, -step.control1.y, step.control2.x, -step.control2.y,
                         step.to.x, -step.to.y);
            break;
        case Kind::Close:
            path.closeSubpath();
            break;
        }
    }
    path.setFillRule(Qt::WindingFill);
    return path;
}

auto metadata(std::string_view name) {
    const auto json = asset(name, QStringLiteral(".json"));
    return notation::EngravingFont::fromMetadata(
        {json.constData(), static_cast<std::size_t>(json.size())});
}

std::unique_ptr<ScoreArtwork> load(const notation::FaceSpec& spec) {
    static const auto base = metadata("Bravura");
    const auto metrics = metadata(spec.name);
    auto face = notation::FontOutlines::fromBytes(bytes(asset(spec.name, QStringLiteral(".otf"))));
    if (!base || !metrics || !face) {
        return nullptr;
    }
    face->fitTo(*metrics, *base);
    auto art = std::make_unique<ScoreArtwork>();
    for (std::size_t i = 0; i < art->symbols.size(); ++i) {
        art->symbols[i] = pathFor(face->outline(static_cast<notation::Glyph>(i)));
    }
    if (!spec.chords.empty()) {
        auto font =
            notation::ChordFont::fromBytes(bytes(asset(spec.chords, QStringLiteral(".otf"))));
        if (font) {
            for (std::size_t i = 0; i < art->letters.size(); ++i) {
                art->letters[i] = pathFor(font->letters[i].outline);
                std::vector<notation::OutlineStep>().swap(font->letters[i].outline);
            }
            art->chords = std::move(*font);
        }
    }
    return art;
}

} // namespace

const ScoreArtwork* ScoreArtwork::forFace(notation::ScoreFace face) {
    if (face == notation::ScoreFace::Bravura) {
        return nullptr;
    }
    struct Entry {
        std::once_flag once;
        std::unique_ptr<ScoreArtwork> art;
    };
    static std::array<Entry, notation::kScoreFaces.size()> cache;
    auto& entry = cache[static_cast<std::size_t>(face)];
    std::call_once(entry.once, [&] { entry.art = load(notation::ScoreStyle{face}.spec()); });
    return entry.art.get();
}

} // namespace ghostnote::app
