// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_window.hpp"

#include <ghostnote/notation/staff_layout.hpp>

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QJsonArray>
#include <QJsonValue>
#include <QString>

#include <algorithm>
#include <cstddef>
#include <format>
#include <vector>

namespace ghostnote::app {
namespace {

notation::TrackView trackView(ScoreDocument::View view) {
    switch (view) {
    case ScoreDocument::View::Standard:
        return notation::TrackView::Standard;
    case ScoreDocument::View::Tablature:
        return notation::TrackView::Tablature;
    case ScoreDocument::View::Both:
        return notation::TrackView::Both;
    }
    return notation::TrackView::Standard;
}

} // namespace

chat::Reply renderPassage(const ScoreDocument& score, const QJsonObject& args) {
    const auto start = args.value(QStringLiteral("first"));
    const int first = start.isUndefined() ? score.caretMeasure() : start.toInt(-1);
    const auto end = args.value(QStringLiteral("last"));
    const int last = end.isUndefined() ? first : end.toInt(-1);
    if (first < 0 || last < first || last >= score.measureCount() || last - first >= 8) {
        return {"Choose one to eight consecutive measures in the song", true};
    }
    const auto* font = ScoreDocument::musicFont();
    const auto* song = score.editedSong();
    if (!font || !song) {
        return {"No score available to render", true};
    }
    const auto requested = args.value(QStringLiteral("tracks"));
    const auto indices =
        requested.isUndefined() ? QJsonArray{score.caretTrack()} : requested.toArray();
    if (indices.isEmpty() || static_cast<std::size_t>(indices.size()) > song->trackCount()) {
        return {"Choose one or more tracks in the song", true};
    }
    std::vector<std::size_t> tracks;
    std::vector<notation::TrackView> views;
    for (const auto& value : indices) {
        const int index = value.toInt(-1);
        if (index < 0 || static_cast<std::size_t>(index) >= song->trackCount() ||
            std::ranges::contains(tracks, static_cast<std::size_t>(index))) {
            return {"Choose each track in the song at most once", true};
        }
        tracks.push_back(static_cast<std::size_t>(index));
        views.push_back(trackView(score.trackView(index)));
    }
    const auto staves = notation::selectTracks(*song, tracks, views);
    const auto system =
        notation::layoutSystem(*song, staves, *font,
                               {.firstMeasure = static_cast<std::size_t>(first),
                                .measureCount = static_cast<std::size_t>(last - first + 1)});
    // Bound the pixel allocation before painting, including a tall stack of tracks.
    const double extent = std::max(system.width, system.bottom - system.top);
    const double scale = std::min(12.0, 1023.0 / std::max(1.0, extent));
    const auto image = ScoreDocument::painter().render(system, scale);
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        return {"Could not encode the score image", true};
    }
    return {.text = std::format("Measures {}-{}", first, last),
            .error = false,
            .pngBase64 = png.toBase64().toStdString()};
}

chat::Reply requestFile(ScoreDocument& score, const QJsonObject& args,
                        const ChatHost::FileDialog& dialog) {
    const auto action = args.value(QStringLiteral("action")).toString();
    const auto format = args.value(QStringLiteral("format")).toString();
    const bool exporting = action == QStringLiteral("export");
    if (args.size() != (exporting ? 2 : 1) ||
        (!exporting && action != QStringLiteral("save") && action != QStringLiteral("open"))) {
        return {"Choose save, open or export with a format. The player chooses the file", true};
    }
    if (exporting && format != QStringLiteral("pdf") && format != QStringLiteral("midi") &&
        format != QStringLiteral("musicxml") && format != QStringLiteral("audio")) {
        return {"Choose pdf, midi, musicxml or audio", true};
    }
    if (action == QStringLiteral("save") && score.savesInPlace()) {
        score.save(score.source());
        return {"Save requested for the open song"};
    }
    if (!dialog || !dialog(action, format)) {
        return {"The file dialog could not be opened", true};
    }
    return {"File dialog opened for the player"};
}

} // namespace ghostnote::app
