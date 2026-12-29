// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_host.hpp"

#include "audio_controller.hpp"
#include "chat_window.hpp"
#include "document_set.hpp"
#include "score_common.hpp"
#include "song_memory.hpp"
#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

namespace ghostnote::app {
namespace {

using View = ScoreDocument::View;

std::string shown(const ScoreDocument& score) {
    switch (score.trackView(score.caretTrack())) {
    case View::Standard:
        return "score";
    case View::Tablature:
        return "tab";
    case View::Both:
        return "both";
    }
    return {};
}

int integer(const QJsonObject& args, const QString& key, int fallback) {
    const auto value = args.value(key);
    return value.isUndefined() ? fallback : value.toInt(-1);
}

chat::Reply show(ScoreDocument& score, const QJsonObject& args) {
    const int track = integer(args, QStringLiteral("track"), score.caretTrack());
    const int measure = integer(args, QStringLiteral("measure"), score.caretMeasure());
    if (track < 0 || static_cast<std::size_t>(track) >= score.editedSong()->trackCount() ||
        measure < 0 || measure >= score.measureCount()) {
        return {"Track or measure outside the song", true};
    }
    const auto view = args.value(QStringLiteral("view"));
    View mode = score.view();
    if (!view.isUndefined()) {
        if (view == QStringLiteral("score")) {
            mode = View::Standard;
        } else if (view == QStringLiteral("tab")) {
            mode = View::Tablature;
        } else if (view == QStringLiteral("both")) {
            mode = View::Both;
        } else {
            return {"Choose score, tab or both", true};
        }
    }
    if (args.contains(QStringLiteral("track"))) {
        score.setTrack(track);
    }
    if (!view.isUndefined()) {
        if (args.contains(QStringLiteral("track"))) {
            score.setTrackView(track, mode);
        } else {
            score.setView(mode);
        }
    }
    if (args.contains(QStringLiteral("measure"))) {
        score.caretToMeasure(measure);
    }
    return {std::format("{} track {} measure {}", shown(score), score.caretTrack(),
                        score.caretMeasure())};
}

} // namespace

ChatHost::ChatHost(DocumentSet& documents, AudioController* audio, Permission allow)
    : documents_(documents), audio_(audio), permission_(std::move(allow)) {
    if (audio) {
        // A stop or pause ends a requested passage. A later Play by the
        // player must not stop at the old endpoint.
        connect(audio, &AudioController::playingSongChanged, this, [this] {
            if (!audio_->playingSong()) {
                disconnect(rangeEnd_);
            }
        });
        connect(audio, &AudioController::documentChanged, this, [this] { disconnect(rangeEnd_); });
    }
}

ScoreDocument& ChatHost::current() const {
    ScoreDocument* score = documents_.current();
    if (active_ && (score != target_ || score->documentNumber() != documentNumber_)) {
        throw std::runtime_error("The open song changed during this turn");
    }
    if (!score->editedSong() || score->status() != ScoreDocument::Status::Ready) {
        throw std::runtime_error("Open a song first");
    }
    return *score;
}

void ChatHost::beginTurn(std::string_view request) {
    target_ = documents_.current();
    documentNumber_ = target_->documentNumber();
    run_ = {};
    measures_.reset();
    active_ = true;
    QString title = qstring(request).simplified().left(64);
    if (!title.isEmpty() && title.back().isHighSurrogate()) {
        title.chop(1);
    }
    name_ = title.isEmpty() ? "Chat: edit" : "Chat: " + title.toStdString();
}

bool ChatHost::canUndoTurn() const {
    return undoTarget_ && undoTarget_->documentNumber() == undoDocument_ &&
           undoTarget_->editRevision() == undoRevision_ && undoTarget_->canUndo();
}

bool ChatHost::undoTurn() {
    if (!canUndoTurn()) {
        return false;
    }
    auto* score = undoTarget_.data();
    undoTarget_.clear();
    score->undo();
    measures_.reset();
    return true;
}

bool ChatHost::failTurn() {
    finishTurn();
    return (run_.revision == 0 || undoTurn()) && !run_.split;
}

const core::Song& ChatHost::song() const {
    return *current().editedSong();
}

steps::StepState ChatHost::stepState() const {
    steps::StepState state;
    state.session = current().session();
    state.session.endTyping();
    state.session.shareClipboard(nullptr);
    state.font = ScoreDocument::musicFont();
    return state;
}

std::vector<core::Song> ChatHost::sources() const {
    std::vector<core::Song> songs;
    const auto* score = &current();
    for (int i = 0; i < documents_.count(); ++i) {
        const auto* other = documents_.at(i);
        if (other != score && other->editedSong() &&
            other->status() == ScoreDocument::Status::Ready) {
            songs.push_back(*other->editedSong());
        }
    }
    return songs;
}

std::string ChatHost::selection() const {
    const auto& session = current().session();
    if (!session.hasSelection()) {
        return {};
    }
    const auto range = session.selection();
    return std::format("{}-{}", range.first, range.last());
}

std::string ChatHost::viewName() const {
    return shown(current());
}

bool ChatHost::allow(const chat::ToolRequest& request) const {
    return permission_ ? permission_(request) : chat::Host::allow(request);
}

void ChatHost::apply(std::unique_ptr<core::Command> change,
                     std::span<const steps::MeasureSpan> measures) {
    auto& score = current();
    const bool continuing = run_.revision != 0 && score.editRevision() == run_.revision;
    if (!active_ ||
        !addingEffects(score, [&] { return score.executeEdit(std::move(change), run_); })) {
        throw std::runtime_error("Could not apply the edit to the current song");
    }
    undoTarget_ = target_;
    undoDocument_ = documentNumber_;
    undoRevision_ = run_.revision;
    if (!continuing || run_.measures.kind == core::IndexMove::Kind::Unknown) {
        measures_.reset();
    }
    if (!measures_ && measures.empty()) {
        return;
    }
    if (!measures_) {
        measures_ = std::make_shared<ScoreDocument::Highlights>();
    }
    auto& ranges = *measures_;
    // A later call can move the places the earlier calls changed. Drop a
    // removed range, or trim it to the measures that remain.
    const auto move = run_.measures;
    if (move.moves()) {
        std::size_t kept = 0;
        for (auto range : ranges) {
            const auto first = move.follow(range.first);
            const auto last = move.follow(range.last);
            if (!first && !last) {
                continue;
            }
            range.first = first.value_or(move.at);
            range.last = last ? *last : move.at - 1;
            ranges[kept++] = range;
        }
        ranges.resize(kept);
    }
    ranges.insert(ranges.end(), measures.begin(), measures.end());
    std::ranges::sort(ranges, {}, &steps::MeasureSpan::first);
    std::size_t count = 0;
    for (const auto range : ranges) {
        if (count && range.first <= ranges[count - 1].last + 1) {
            ranges[count - 1].last = std::max(ranges[count - 1].last, range.last);
        } else {
            ranges[count++] = range;
        }
    }
    ranges.resize(count);
    if (!ranges.empty() && score.editRevision() == run_.revision) {
        score.highlight(measures_);
    }
}

chat::Reply ChatHost::window(std::string_view tool, std::string_view arguments) {
    auto& score = current();
    const auto json = QJsonDocument::fromJson(
        QByteArray::fromRawData(arguments.data(), static_cast<qsizetype>(arguments.size())));
    if (!json.isObject()) {
        return {"Expected an object", true};
    }
    const auto args = json.object();
    if (tool == "render") {
        return renderPassage(score, args);
    }
    if (tool == "file") {
        return requestFile(score, args, fileDialog_);
    }
    if (tool == "view") {
        return show(score, args);
    }
    if (tool != "play") {
        return chat::Host::window(tool, arguments);
    }
    if (!audio_ || audio_->document() != &score) {
        return {"No transport for this song", true};
    }
    const auto action = args.value(QStringLiteral("action"));
    if (action == QStringLiteral("stop")) {
        disconnect(rangeEnd_);
        audio_->stopPlayback();
        return {"Stopped"};
    }
    const int first = integer(args, QStringLiteral("first"), score.caretMeasure());
    const int last = integer(args, QStringLiteral("last"), score.measureCount() - 1);
    const auto loop = args.value(QStringLiteral("loop"));
    const auto speed = args.value(QStringLiteral("speed"));
    const double ratio = speed.isUndefined() ? score.speed() / 100.0 : speed.toDouble(-1);
    if (action != QStringLiteral("play") || first < 0 || first > last ||
        last >= score.measureCount() || (!loop.isUndefined() && !loop.isBool()) || ratio < 0.25 ||
        ratio > 2.0) {
        return {"Choose play or stop, a measure range and a speed from 0.25 to 2", true};
    }
    if (!score.sequence() || score.sequenceSong() != score.song()) {
        return {"The song is still being sequenced", true};
    }
    const auto span = score.loopSpan(first, last);
    if (span.size() != 2) {
        return {"These measures never play", true};
    }
    const double from = span.front().toDouble();
    const double to = span.back().toDouble();
    disconnect(rangeEnd_);
    audio_->stopPlayback();
    audio_->clearLoop();
    if (loop.toBool()) {
        audio_->setLoop(from, to);
    } else {
        audio_->setPassage({}); // what is selected does not hold it
        audio_->seek(from);
        if (last < score.measureCount() - 1) {
            // Follow the existing transport notifications, in written time
            // so that a change of speed preserves the ending.
            const double end = to * score.sequence()->speed();
            rangeEnd_ =
                connect(audio_.data(), &AudioController::positionChanged, this,
                        [this, end, source = QPointer(&score)] {
                            if (!source || audio_->document() != source) {
                                disconnect(rangeEnd_);
                            } else if (audio_->position() * audio_->positionSpeed() >= end) {
                                disconnect(rangeEnd_);
                                audio_->stopPlayback();
                            }
                        });
        }
    }
    score.setSpeed(static_cast<int>(std::lround(100.0 * ratio)));
    audio_->togglePlayback();
    return {std::format("{} {}-{} at {}%", loop.toBool() ? "Loop" : "Play", first, last,
                        score.speed())};
}

} // namespace ghostnote::app
