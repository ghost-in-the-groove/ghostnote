// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/chord_browser.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/tuning.hpp>

#include "audio_controller.hpp"
#include "chord_positions_model.hpp"
#include "score_document.hpp"
#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace {

using ghostnote::app::ChordPositionsModel;
using ghostnote::app::ScoreDocument;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

class NullDevice final : public ghostnote::audio::OutputDevice {
public:
    std::expected<void, std::string>
    open(const ghostnote::audio::OutputDeviceChoice& /*device*/) override {
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override { return {}; }
    [[nodiscard]] double sampleRate() const override { return 48000.0; }
    void setSource(ghostnote::audio::AudioSource* /*source*/) override {}
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}
};

QVariant roleValue(const QAbstractItemModel& model, int row, int role) {
    return model.data(model.index(row, 0), role);
}

} // namespace

TEST_CASE(
    "Chord positions: browses pages, keyboard nav, no-matches, preview & track-sound audition",
    "[app]") {
    ScoreDocument document;
    AudioController audio([] { return std::make_unique<NullDevice>(); });
    document.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&document);
    REQUIRE(settle([&] { return !document.busy(); }));

    ChordPositionsModel model;
    model.setDocument(&document);
    model.setAudio(&audio);

    int auditionStartCount = 0;
    int auditionStopCount = 0;
    ChordPositionsModel::AuditionRequest lastAudition;
    model.setAuditionCallbacks(
        [&](const ChordPositionsModel::AuditionRequest& req) {
            ++auditionStartCount;
            lastAudition = req;
        },
        [&] { ++auditionStopCount; });

    // Closed explorer keeps no active search or audio preview.
    model.setChordSymbol(QStringLiteral("C"));
    CHECK_FALSE(model.searching());
    CHECK_FALSE(model.auditioning());
    CHECK(model.rowCount() == 0);
    CHECK(model.searchesAsked() == 0);
    model.auditionSelected();
    CHECK(auditionStartCount == 0);

    // Opening starts the search and delivers page 1 of ranked positions.
    model.setPageSize(4);
    model.open();
    REQUIRE(settle([&] { return !model.searching() && model.rowCount() > 0; }));
    REQUIRE(model.rowCount() == 4);
    CHECK(model.hasMore());
    CHECK_FALSE(model.hasPrevious());
    CHECK(model.selectedIndex() == 0);

    const QVariantMap firstPreview = model.preview();
    CHECK(firstPreview.value(QStringLiteral("hasSelection")).toBool());
    CHECK(firstPreview.value(QStringLiteral("fretted")).toBool());
    CHECK_FALSE(firstPreview.value(QStringLiteral("tablatureStrings")).toList().isEmpty());
    CHECK_FALSE(firstPreview.value(QStringLiteral("staffMidi")).toList().isEmpty());

    // Audition uses the active track's sound (MIDI program + tuning) and produces valid notes.
    model.auditionSelected();
    CHECK(model.auditioning());
    REQUIRE(auditionStartCount == 1);
    REQUIRE(lastAudition.song.has_value());
    CHECK(lastAudition.song->track(0).instrument().midiProgram ==
          document.editedSong()->track(0).instrument().midiProgram);
    const ghostnote::audio::Sequence seq(*lastAudition.song);
    CHECK(seq.notes().size() >= 3);

    // Keyboard navigation changes selection, updates synchronised preview, and stops audition.
    model.selectNext();
    CHECK(model.selectedIndex() == 1);
    CHECK_FALSE(model.auditioning());
    CHECK(auditionStopCount == 1);
    CHECK(model.preview().value(QStringLiteral("staffMidi")).toList() ==
          roleValue(model, 1, ChordPositionsModel::SoundingMidiRole).toList());

    model.selectLast();
    CHECK(model.selectedIndex() == 3);
    model.selectPrevious();
    CHECK(model.selectedIndex() == 2);
    model.selectFirst();
    CHECK(model.selectedIndex() == 0);

    // Another page yields disjoint shapes and returns cleanly to page 1.
    const QString page1First = roleValue(model, 0, ChordPositionsModel::ShapeTextRole).toString();
    model.nextPage();
    REQUIRE(settle([&] { return !model.searching() && model.pageOffset() == 4; }));
    REQUIRE(model.rowCount() > 0);
    CHECK(model.hasPrevious());
    CHECK(roleValue(model, 0, ChordPositionsModel::ShapeTextRole).toString() != page1First);

    model.previousPage();
    REQUIRE(settle([&] { return !model.searching() && model.pageOffset() == 0; }));
    CHECK(roleValue(model, 0, ChordPositionsModel::ShapeTextRole).toString() == page1First);

    // Impossible filter reports noMatches without stale shapes.
    model.setCustomFilters(18, 20, 0, false);
    REQUIRE(settle([&] { return !model.searching(); }));
    CHECK(model.rowCount() == 0);
    CHECK(model.noMatches());
    CHECK_FALSE(model.preview().value(QStringLiteral("hasSelection")).toBool());

    // Reset filter, start audition again, then close -> stops search & audition and drops idle
    // cost.
    model.setFilterPreset(1);
    REQUIRE(settle([&] { return !model.searching() && model.rowCount() > 0; }));
    model.auditionSelected();
    CHECK(model.auditioning());
    const quint64 askedBeforeClose = model.searchesAsked();
    model.close();
    CHECK_FALSE(model.active());
    CHECK_FALSE(model.auditioning());
    CHECK_FALSE(model.searching());
    CHECK(model.rowCount() == 0);
    CHECK(auditionStopCount == 2);

    // Closed explorer triggers zero searches on subsequent document changes.
    document.setTempo(135);
    REQUIRE(settle([&] { return !document.busy(); }));
    CHECK(model.searchesAsked() == askedBeforeClose);
}

TEST_CASE("Chord positions: cancels obsolete results and stays bounded under rapid changes",
          "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy(); }));

    // Add a keyboard second track so track switches also change instrument kind (fretted <->
    // piano).
    document.addTrack(QStringLiteral("piano"));
    REQUIRE(settle([&] { return !document.busy(); }));
    REQUIRE(document.editedSong() != nullptr);
    REQUIRE(document.editedSong()->trackCount() == 2);

    ChordPositionsModel model;
    model.setDocument(&document);
    model.open();

    const auto start = std::chrono::steady_clock::now();
    // Rapidly burst chord symbol, filter, caret, tuning/track changes.
    for (int i = 0; i < 40; ++i) {
        model.setChordSymbol(i % 2 == 0 ? QStringLiteral("Am7") : QStringLiteral("F#m7"));
        model.setFilterPreset(i % 3);
        model.setRankingPreference(i % 3);
        document.setCaretTrack(i % 2);
    }
    // Settle on final known state: track 0 (guitar), Intermediate, Easy ranking, chord "Em".
    document.setCaretTrack(0);
    model.setFilterPreset(1);
    model.setRankingPreference(0);
    model.setChordSymbol(QStringLiteral("Em"));

    REQUIRE(settle([&] { return !model.searching() && model.rowCount() > 0; }));
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - start)
                               .count();

    CHECK(model.searchesSkipped() + model.searchesStale() > 0);
    CHECK(model.preview().value(QStringLiteral("fretted")).toBool());
    CHECK(model.preview().value(QStringLiteral("chordSymbol")).toString() == QStringLiteral("Em"));
    CHECK(model.cacheBytes() <= 4ULL * 1024ULL * 1024ULL);
    INFO("Rapid burst settled in " << elapsedMs << " ms, skipped=" << model.searchesSkipped()
                                   << " stale=" << model.searchesStale()
                                   << " cacheBytes=" << model.cacheBytes());

    // Switch to piano track (track 1) -> preview switches to keyboard mode cleanly.
    document.setCaretTrack(1);
    REQUIRE(settle([&] { return !model.searching() && model.rowCount() > 0; }));
    CHECK(model.preview().value(QStringLiteral("keyboard")).toBool());
    CHECK_FALSE(model.preview().value(QStringLiteral("fretted")).toBool());
    CHECK_FALSE(model.preview().value(QStringLiteral("keyboardMidi")).toList().isEmpty());
}
