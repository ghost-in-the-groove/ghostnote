// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_sample.hpp"

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/score_style.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/symbol_colours.hpp>
#include <ghostnote/steps/edit_steps.hpp>

#include "score_document.hpp"
#include <QPainter>

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr std::string_view kPage = "page";
// A line with no end, its measures as wide as they are at `measureWidth`.
constexpr std::string_view kWidth = "width";

struct Written {
    std::string_view name;
    std::size_t measures; // but in the page, with an empty one first that takes the tempo
    int fifths;
    bool minor;
    std::string_view steps; // a line each, as `ghostnote-cli edit` takes them
};

constexpr std::array kWritten{
    Written{"face", 2, 0, false, "write 0 1 4 3:4 r 2 r"},
    Written{"style", 3, 2, false,
            "write 0 1 8 4:4/ac[chord=\"Bm7\"] 3:4/st 2:3 3:4 4 2:3+3:4+4:4 r\n"
            "write 0 2 8 2:5[chord=\"G\"] 2:3 16 3:4 2:3 3:4 4:5 2 4:4"},
    Written{"symbols", 3, 0, false,
            "write 0 1 8 6:0/pm 6:0/pm 5:2 5:4/h 4 4:4/ss 8 4:6 4:4\n"
            "write 0 2 4 3:2/b=bend:200 2:3/v 8 3:0/lr 2:1/lr 1:0/lr 2:1/lr"},
    Written{"voices", 2, 2, false, "write 0 1 8 1:3 1:5 1:7 1:5 4 1:3 1:2 | 4 4:0 4:2 2 4:4"},
    Written{"gaps", 3, 0, false, "write 0 1 4 3:2 3:4 8 2:3 2:5\nwrite 0 2 4 2:3 r 2 3:4"},
    Written{kPage, 12, 1, true,
            "section 0 Riff\n"
            "write 0 0 8 6:0/pm 6:0/pm 5:7/ac+4:9/ac 6:0/pm 6:0/pm 5:5+4:7 6:0/pm 6:0/pm\n"
            "write 0 1 8 6:0/pm 6:0/pm 5:7/ac+4:9/ac 6:0/pm 6:3/pm 6:5/pm 4 5:7/v\n"
            "write 0 2 8 6:0/pm 6:0/pm 5:7+4:9 6:0/pm 6:0/pm 5:5+4:7 6:0/pm 6:0/pm\n"
            "write 0 3 4 5:2/vw+4:2/vw 8 5:3/h 5:5 2 6:3/v\n"
            "section 4 Solo\n"
            "write 0 4 4 2:15/b=bend:200 8 2:12 1:12 4 2:12/v 8 3:14 3:12/h\n"
            "write 0 5 8 3:14/b=bend:100 3:12/h 3:14 4:14 2 4:12/vw\n"
            "write 0 6 8 5:0/lr 4:2/lr 3:2/lr 2:1/lr 1:0/lr 2:1/lr 3:2/lr 4:2/lr\n"
            "write 0 7 4 6:12/hm=natural:12 4 2:5/ss 2 2:8/v\n"
            "section 8 Final\n"
            "write 0 8 8 6:0/pm 6:0/pm 5:2/x 5:2/x 6:0/pm 6:3/pm 5:2+4:2 5:2+4:2\n"
            "write 0 9 8 3:9 3:7/h 4:9 4:7 4 5:7/v 4 4:9/v\n"
            "write 0 10 4 2:17/b=bend:200 8 2:15 2:12 2 3:14/vw\n"
            "write 0 11 1 6:0/lr+5:2/lr+4:2/lr+3:0/lr"},
    Written{kWidth, 5, 0, false,
            // Frets of one figure: two need more room than the narrow widths give.
            "write 0 1 16 2:5 2:6 2:8 2:6 2:5 2:6 2:8 2:9 2:8 2:6 2:5 2:3 2:5 2:6 2:8 2:5\n"
            "write 0 2 8 3:5 3:7 2:5 2:8 4 2:6 1:5\n"
            "write 0 3 16 1:8 1:5 2:8 2:5 1:8 1:5 2:8 2:5 8 3:7 3:5 4 4:7\n"
            "write 0 4 2 3:5 3:7"},
    Written{"vibrato", 2, 0, false, "write 0 1 4 3:7/v 3:5 2 2:8/vw"},
    Written{"bend", 2, 0, false, "write 0 1 4 3:7/b=bend:200 2:8/b=bend:100 2 3:7"},
    Written{"whammy", 2, 0, false, "write 0 1 2 3:7[whammy=dive:200] 2:8[bar=wide]"},
    Written{"legato", 2, 0, false, "write 0 1 2 3:5 3:7/h"},
    Written{"slide", 2, 0, false, "write 0 1 4 3:7/sib 3:5/sou 2:8/sod 2:5"},
    Written{"tie", 2, 0, false, "write 0 1 2 3:7 3:7/t"},
    Written{"ornament", 2, 0, false, "write 0 1 2 3:7/upper-mordent 2:5/turn"},
    Written{"palm-mute", 2, 0, false, "write 0 1 8 6:0/pm 6:0/pm 6:3/pm 6:0/pm 2 5:2"},
    Written{"let-ring", 2, 0, false, "write 0 1 8 5:0/lr 4:2/lr 3:2/lr 2:1/lr 2 1:0"},
    Written{"harmonic", 2, 0, false,
            "write 0 1 4 6:12/hm=natural:12 5:7/hm=natural:7 2 4:12/hm=natural:12"},
    Written{"articulation", 2, 0, false, "write 0 1 4 3:7/ac 3:5/st 2:8/ten 2:5/mc"},
    Written{"stroke", 2, 0, false,
            "write 0 1 8 6:0[pick=down] 6:3[pick=up] 6:0[pick=down] 6:3[pick=up] 4 "
            "5:2+4:2[strum=down] 5:2+4:2[strum=up]"},
};

core::Song songOf(const Written& written) {
    core::Song song;
    song.info().title = "Marea baja";
    song.appendMeasures(written.measures);
    for (std::size_t m = 0; m < written.measures; ++m) {
        song.measureHeader(m).keySignature = core::KeySignature(
            written.fifths, written.minor ? core::KeyMode::Minor : core::KeyMode::Major);
    }
    if (written.name != kPage) {
        // Another metre before the first measure shown, so that it writes its own.
        song.measureHeader(0).timeSignature = core::TimeSignature(2, 4);
    }
    song.addTrack(core::Track(
        "Guitar", core::Instrument{.name = "Guitar", .midiProgram = 27, .writtenOffset = 12},
        {core::Staff(core::Clef::Treble8vb, core::Tuning::standardGuitar())}));
    core::Document document(std::move(song));
    steps::StepState state;
    for (std::string_view rest = written.steps; !rest.empty();) {
        const std::size_t end = std::min(rest.find('\n'), rest.size());
        steps::runStep(document, rest.substr(0, end), state);
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return document.song();
}

std::shared_ptr<const ScoreSample> layOut(const Written& written, std::string_view view,
                                          std::string_view drawings, bool metre, int measureWidth,
                                          const notation::EngravingFont& font) {
    constexpr double kAir = 1.0; // around a system, in staff spaces
    const core::Song song = songOf(written);
    const auto drawn =
        notation::SymbolDrawings::parse(drawings).value_or(notation::SymbolDrawings{});
    const std::size_t track = 0;
    std::vector<notation::StaffSelection> staves =
        notation::selectTracks(song, std::span(&track, 1),
                               view == "standard" ? notation::TrackView::Standard
                                                  : (view == "tab" ? notation::TrackView::Tablature
                                                                   : notation::TrackView::Both));
    for (notation::StaffSelection& staff : staves) {
        staff.drawings = drawn;
    }
    auto sample = std::make_shared<ScoreSample>();
    if (written.name == kPage) {
        const core::LayoutSettings settings{.density = static_cast<std::uint8_t>(measureWidth)};
        sample->list = std::move(
            notation::layoutPages(song, staves, font, notation::pageOptions(settings)).front());
        sample->area = QRectF(0.0, 0.0, sample->list.width, sample->list.bottom);
        return sample;
    }
    if (written.name == kWidth) {
        notation::PageLayoutOptions line = notation::pageOptions(
            core::LayoutSettings{.density = static_cast<std::uint8_t>(measureWidth)});
        line.firstMeasure = 1;
        line.width = 1'000.0; // room for them all, unstretched
        line.height = 0.0;
        line.lastSystemFill = 1.0;
        line.credits = false;
        sample->list = std::move(notation::layoutPages(song, staves, font, line).front());
        const notation::SystemBox& system = sample->list.systems.front();
        sample->area = QRectF(system.x - kAir, sample->list.top, system.width + 2 * kAir,
                              sample->list.bottom - sample->list.top);
        return sample;
    }
    sample->list = notation::layoutSystem(song, staves, font, {.firstMeasure = 1});
    if (!metre) {
        std::erase_if(sample->list.glyphs, [](const notation::GlyphItem& glyph) {
            return glyph.role == notation::Role::TimeSignature;
        });
    }
    sample->area = QRectF(-kAir, sample->list.top - kAir, sample->list.width + 2 * kAir,
                          sample->list.bottom - sample->list.top + 2 * kAir);
    const auto gaps = notation::gapMarks(sample->list, song,
                                         core::voiceLengthIssues(song, std::span(&track, 1)), font);
    if (!gaps.empty()) {
        sample->gap = QRectF(gaps.front().box.x, gaps.front().box.y, gaps.front().box.width,
                             gaps.front().box.height);
    }
    return sample;
}

} // namespace

std::shared_ptr<const ScoreSample> scoreSample(std::string_view name, std::string_view view,
                                               std::string_view drawings, bool metre,
                                               int measureWidth) {
    static std::map<std::string, std::weak_ptr<const ScoreSample>> shown;
    const auto written = std::ranges::find(kWritten, name, &Written::name);
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    if (written == kWritten.end() || font == nullptr) {
        return nullptr;
    }
    std::erase_if(shown, [](const auto& entry) { return entry.second.expired(); });
    std::string key(name);
    key.append(1, '\n').append(view).append(1, '\n').append(drawings).append(metre ? "" : "\n");
    key.append(std::to_string(measureWidth));
    if (const auto found = shown.find(key); found != shown.end()) {
        return found->second.lock();
    }
    auto sample = layOut(*written, view, drawings, metre, measureWidth, *font);
    shown.emplace(std::move(key), sample);
    return sample;
}

ScoreSampleItem::ScoreSampleItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    connect(this, &ScoreSampleItem::sampleChanged, this, [this] { update(); });
    connect(this, &ScoreSampleItem::coloursChanged, this, [this] { update(); });
}

const ScoreSample* ScoreSampleItem::laid() const {
    notation::SymbolDrawings drawn = notation::SymbolDrawings::parse(drawings_.toStdString())
                                         .value_or(notation::SymbolDrawings{});
    if (!drawing_.isEmpty()) {
        (void)drawn.choose(sample_.toStdString(), drawing_.toStdString());
    }
    laid_ = scoreSample(sample_.toStdString(), view_.toStdString(), drawn.toString(), metre_,
                        measureWidth_);
    return laid_.get();
}

QRectF ScoreSampleItem::area() const {
    const ScoreSample* shown = laid();
    return shown != nullptr ? shown->area : QRectF();
}

double ScoreSampleItem::ratio() const {
    const QRectF shown = area();
    return shown.width() > 0.0 ? shown.height() / shown.width() : 0.0;
}

QVariantList ScoreSampleItem::measures() const {
    QVariantList boxes;
    if (const ScoreSample* shown = laid(); shown != nullptr) {
        for (const notation::MeasureBox& measure : shown->list.measures) {
            boxes.append(QRectF(measure.x, measure.y, measure.width, measure.height));
        }
    }
    return boxes;
}

QVariantList ScoreSampleItem::systems() const {
    QVariantList boxes;
    if (const ScoreSample* shown = laid(); shown != nullptr) {
        for (const notation::SystemBox& system : shown->list.systems) {
            boxes.append(QRectF(system.x, system.top, system.width, system.bottom - system.top));
        }
    }
    return boxes;
}

QRectF ScoreSampleItem::gap() const {
    const ScoreSample* shown = laid();
    return shown != nullptr ? shown->gap : QRectF();
}

void ScoreSampleItem::paint(QPainter* painter) {
    const QRectF shown = area();
    const ScoreSample* sample = laid();
    if (sample == nullptr || shown.isEmpty() || width() <= 0.0) {
        return;
    }
    const double scale = width() / shown.width();
    painter->setClipRect(QRectF(0.0, 0.0, width(), height()));
    painter->translate(-shown.x() * scale, -shown.y() * scale);
    ScoreColours inks{.paper = paper_,
                      .ink = ink_,
                      .staff = staff_,
                      .activeVoice = activeVoice_,
                      .symbols = notation::SymbolColours::parse(colours_.toStdString())
                                     .value_or(notation::SymbolColours{}),
                      .measureNumbers = sample_.toStdString() == kPage};
    std::ranges::copy(voiceInks_ | std::views::take(inks.voiceInks.size()), inks.voiceInks.begin());
    ScoreDocument::painter().paint(
        *painter, sample->list, scale, inks,
        notation::ScoreStyle::named(engraving_.toStdString(), stroke_.toStdString())
            .value_or(notation::ScoreStyle{}));
}

} // namespace ghostnote::app
